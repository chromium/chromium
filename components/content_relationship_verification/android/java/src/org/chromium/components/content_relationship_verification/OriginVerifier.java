// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.content_relationship_verification;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.net.Uri;
import android.os.SystemClock;
import android.text.TextUtils;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.JniUniquePtr;
import org.jni_zero.NativeMethods;

import org.chromium.base.IntentUtils;
import org.chromium.base.Log;
import org.chromium.base.PackageUtils;
import org.chromium.base.StrictModeContext;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TriState;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.build.annotations.RequiresNonNull;
import org.chromium.components.embedder_support.util.Origin;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.content_public.browser.BrowserContextHandle;
import org.chromium.content_public.browser.WebContents;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;

/**
 * Use to check that an app has a Digital Asset Link relationship with the given origin.
 *
 * Multiple instances of this object share a static cache, and as such the static
 * {@link #wasPreviouslyVerified} can be used to check whether any verification has been carried
 * out.
 *
 * One instance of this object should be created per package, but {@link #start} may be called
 * multiple times to verify different origins. This object has a native counterpart that will be
 * kept alive as it is serving requests, but destroyed once all requests are finished.
 *
 */
@NullMarked
public abstract class OriginVerifier {
    private static final String TAG = "OriginVerifier";

    public static final String USE_AS_ORIGIN = "delegate_permission/common.use_as_origin";
    public static final String HANDLE_ALL_URLS = "delegate_permission/common.handle_all_urls";

    @JniType("::OriginVerifier")
    public interface NativeOriginVerifier extends JniTypeToken {}

    public final @Nullable String mPackageName;
    public final @Nullable List<String> mSignatureFingerprints;
    public final String mRelation;
    public final Map<Origin, Set<OriginVerificationListener>> mListeners = new HashMap<>();

    private @Nullable JniUniquePtr<NativeOriginVerifier> mNativeOriginVerifier;
    private long mVerificationStartTime;
    private final VerificationResultStore mVerificationResultStore;

    public @Nullable WebContents mWebContents;

    @IntDef({
        VerifierResult.ONLINE_SUCCESS,
        VerifierResult.ONLINE_FAILURE,
        VerifierResult.OFFLINE_SUCCESS,
        VerifierResult.OFFLINE_FAILURE,
        VerifierResult.HTTPS_FAILURE,
        VerifierResult.REQUEST_FAILURE
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface VerifierResult {
        int ONLINE_SUCCESS = 0;
        int ONLINE_FAILURE = 1;
        int OFFLINE_SUCCESS = 2;
        int OFFLINE_FAILURE = 3;
        int HTTPS_FAILURE = 4;
        int REQUEST_FAILURE = 5;
    }

    /** Small helper class to post a result of origin verification. */
    public class VerifiedCallback implements Runnable {
        private final Origin mOrigin;
        private final boolean mResult;
        private final @TriState int mOnline;

        public VerifiedCallback(Origin origin, boolean result, @TriState int online) {
            mOrigin = origin;
            mResult = result;
            mOnline = online;
        }

        @Override
        public void run() {
            originVerified(mOrigin, mResult, mOnline);
        }
    }

    public static Uri getPostMessageUriFromVerifiedOrigin(
            String packageName, Origin verifiedOrigin) {
        return Uri.parse(
                IntentUtils.ANDROID_APP_REFERRER_SCHEME
                        + "://"
                        + verifiedOrigin.uri().getHost()
                        + "/"
                        + packageName);
    }

    /** Callback interface for getting verification results. */
    public interface OriginVerificationListener {
        /**
         * To be posted on the handler thread after the verification finishes.
         *
         * @param packageName The package name for the origin verification query for this result.
         * @param origin The origin that was declared on the query for this result.
         * @param verified Whether the given origin was verified to correspond to the given package.
         * @param online Whether the device could connect to the internet to perform verification.
         *     Will be {@link TriState#NOT_SET} if internet was not required for check (eg
         *     verification had already been attempted this Chrome lifetime and the result was
         *     cached or the origin was not https).
         */
        void onOriginVerified(
                String packageName, Origin origin, boolean verified, @TriState int online);
    }

    /**
     * Main constructor. Use {@link OriginVerifier#start}
     *
     * @param packageName The package for the Android application for verification.
     * @param relation Digital Asset Links relation to use during verification, one of
     *     "delegate_permission/common.use_as_origin", "delegate_permission/common.handle_all_urls".
     * @param webContents The web contents of the tab used for reporting errors to DevTools. Can be
     *     null if unavailable.
     * @param browserContextHandle handle to retrieve the browser context for creating the url
     *     loader factory. If null, initialize the native side before calling {@code start}
     * @param verificationResultStore The {@link VerificationResultStore} for persisting results.
     */
    public OriginVerifier(
            @Nullable String packageName,
            String relation,
            @Nullable WebContents webContents,
            @Nullable BrowserContextHandle browserContextHandle,
            VerificationResultStore verificationResultStore) {
        mPackageName = packageName;

        mSignatureFingerprints = packageName == null ? null :
                PackageUtils.getCertificateSHA256FingerprintForPackage(packageName);

        mRelation = relation;
        mWebContents = webContents;

        mVerificationResultStore = verificationResultStore;

        if (browserContextHandle != null) {
            initNativeOriginVerifier(browserContextHandle);
        }
    }

    /**
     * Verify the claimed origin for the cached package name asynchronously. This will end up
     * making a network request for non-cached origins with a URLFetcher using the last used
     * profile as context.
     * @param listener The listener who will get the verification result.
     * @param origin The postMessage origin the application is claiming to have. Can't be null.
     */
    public void start(OriginVerificationListener listener, Origin origin) {
        ThreadUtils.assertOnUiThread();
        if (mListeners.containsKey(origin)) {
            // We already have an ongoing verification for that origin, just add the listener.
            mListeners.get(origin).add(listener);
            return;
        } else {
            mListeners.put(origin, new HashSet<>());
            mListeners.get(origin).add(listener);
        }
        validate(origin);
    }

    /**
     * Performs the DAL-validation, do not call directly, call #start to register listeners for
     * receiving the results of the validation.
     */
    public void validate(Origin origin) {
        assert mNativeOriginVerifier != null
                : "Either provide a browserContextHandle to "
                        + "OriginVerifier#ctor or call initNativeOriginVerifier.";

        String scheme = origin.uri().getScheme();
        String host = assumeNonNull(origin.uri().getHost());
        if (TextUtils.isEmpty(scheme)
                || (UrlConstants.HTTP_SCHEME.equals(scheme.toLowerCase(Locale.US))
                        && !UrlConstants.LOCALHOST.equals(host.toLowerCase(Locale.US)))) {
            Log.i(TAG, "Verification failed for %s as not https or localhost.", origin);
            recordResultMetrics(VerifierResult.HTTPS_FAILURE);
            PostTask.runOrPostTask(
                    TaskTraits.UI_DEFAULT, new VerifiedCallback(origin, false, TriState.NOT_SET));
            return;
        }

        if (mPackageName != null
                && mVerificationResultStore.shouldOverride(mPackageName, origin, mRelation)) {
            Log.i(TAG, "Verification succeeded for %s, it was overridden.", origin);
            PostTask.runOrPostTask(
                    TaskTraits.UI_DEFAULT, new VerifiedCallback(origin, true, TriState.NOT_SET));
            return;
        }

        if (mPackageName != null && isAllowlisted(mPackageName, origin, mRelation)) {
            Log.i(
                    TAG,
                    "Verification succeeded for %s, %s, it was allowlisted.",
                    mPackageName,
                    origin);
            PostTask.runOrPostTask(
                    TaskTraits.UI_DEFAULT, new VerifiedCallback(origin, true, TriState.NOT_SET));
            return;
        }

        if (mWebContents != null && mWebContents.isDestroyed()) mWebContents = null;

        mVerificationStartTime = SystemClock.uptimeMillis();
        String[] fingerprints =
                mSignatureFingerprints == null
                        ? null
                        : mSignatureFingerprints.toArray(new String[0]);

        JniUniquePtr<NativeOriginVerifier> nativeVerifier = mNativeOriginVerifier;
        boolean requestSent =
                mPackageName != null
                        && nativeVerifier != null
                        && OriginVerifierJni.get()
                                .verifyOrigin(
                                        nativeVerifier,
                                        mPackageName,
                                        fingerprints,
                                        origin.toString(),
                                        mRelation,
                                        mWebContents);
        if (!requestSent) {
            recordResultMetrics(VerifierResult.REQUEST_FAILURE);
            PostTask.runOrPostTask(
                    TaskTraits.UI_DEFAULT, new VerifiedCallback(origin, false, TriState.FALSE));
        }
    }

    /** Cleanup native dependencies on this object. */
    public void cleanUp() {
        // Only destroy native once we have no other pending verifications.
        if (!mListeners.isEmpty()) return;
        if (mNativeOriginVerifier == null) return;
        mNativeOriginVerifier.destroy();
        mNativeOriginVerifier = null;
    }

    /** Called asynchronously by OriginVerifierJni.get().verifyOrigin. */
    @VisibleForTesting
    @CalledByNative
    public void onOriginVerificationResult(
            @JniType("std::string") String originAsString, int result) {
        Origin origin = Origin.createOrThrow(originAsString);
        switch (result) {
            case RelationshipCheckResult.SUCCESS:
                recordResultMetrics(VerifierResult.ONLINE_SUCCESS);
                originVerified(origin, true, TriState.TRUE);
                break;
            case RelationshipCheckResult.FAILURE:
                recordResultMetrics(VerifierResult.ONLINE_FAILURE);
                originVerified(origin, false, TriState.TRUE);
                break;
            case RelationshipCheckResult.NO_CONNECTION:
                Log.i(TAG, "Device is offline, checking saved verification result.");
                boolean storedResult = checkForSavedResult(origin);
                recordResultMetrics(
                        storedResult
                                ? VerifierResult.OFFLINE_SUCCESS
                                : VerifierResult.OFFLINE_FAILURE);
                originVerified(origin, storedResult, TriState.FALSE);
                break;
            default:
                assert false;
        }
    }

    /** Deal with the result of an Origin check. Will be called on UI Thread. */
    private void originVerified(Origin origin, boolean originVerified, @TriState int online) {
        if (originVerified) {
            assert mPackageName != null;
            Log.d(TAG, "Adding: %s for %s", mPackageName, origin);
            mVerificationResultStore.addRelationship(
                    new Relationship(mPackageName, mSignatureFingerprints, origin, mRelation));
        } else {
            Log.d(
                    TAG,
                    "Digital Asset Link verification failed for package %s with "
                            + "fingerprint %s.",
                    mPackageName,
                    mSignatureFingerprints);
        }

        // We save the result even if there is a failure as a way of overwriting a previously
        // successfully verified result that fails on a subsequent check.
        if (mPackageName != null) {
            saveVerificationResult(origin, originVerified);
        }

        if (mListeners.containsKey(origin)) {
            assert mPackageName != null;
            Set<OriginVerificationListener> listeners = mListeners.get(origin);
            for (OriginVerificationListener listener : listeners) {
                listener.onOriginVerified(mPackageName, origin, originVerified, online);
            }
            mListeners.remove(origin);
        }

        if (online != TriState.NOT_SET) {
            long duration = SystemClock.uptimeMillis() - mVerificationStartTime;
            recordVerificationTimeMetrics(duration, online == TriState.TRUE);
        }

        cleanUp();
    }

    /** Saves the result of a verification to Preferences so we can reuse it when offline. */
    @RequiresNonNull("mPackageName")
    private void saveVerificationResult(Origin origin, boolean originVerified) {
        Relationship relationship =
                new Relationship(mPackageName, mSignatureFingerprints, origin, mRelation);
        if (originVerified) {
            mVerificationResultStore.addRelationship(relationship);
        } else {
            mVerificationResultStore.removeRelationship(relationship);
        }
    }

    /** Checks for a previously saved verification result. */
    public boolean checkForSavedResult(@Nullable Origin origin) {
        if (mPackageName == null) {
            return false;
        }
        try (StrictModeContext ignored = StrictModeContext.allowDiskReads()) {
            return mVerificationResultStore.isRelationshipSaved(
                    new Relationship(mPackageName, mSignatureFingerprints, origin, mRelation));
        }
    }

    public boolean checkForSavedResult(String url) {
        return checkForSavedResult(Origin.create(url));
    }

    /** Initialization of the native OriginVerifier. */
    protected void initNativeOriginVerifier(BrowserContextHandle browserContextHandle) {
        setNativeOriginVerifier(OriginVerifierJni.get().init(this, browserContextHandle));
    }

    @VisibleForTesting(otherwise = VisibleForTesting.PROTECTED)
    public boolean isNativeOriginVerifierInitialized() {
        return mNativeOriginVerifier != null;
    }

    protected void setNativeOriginVerifier(
            @Nullable JniUniquePtr<NativeOriginVerifier> nativeOriginVerifier) {
        assert mNativeOriginVerifier == null;
        mNativeOriginVerifier = nativeOriginVerifier;
    }

    @VisibleForTesting
    public int getNumListeners(Origin origin) {
        if (mListeners.containsKey(origin)) {
            return mListeners.get(origin).size();
        }
        return 0;
    }

    /** Implement exceptions that can bypass DAL-validation. */
    public abstract boolean isAllowlisted(String packageName, Origin origin, String relation);

    /**
     * Checks whether the origin was verified for that origin with a call to {@link #start}.
     * Abstract as this requires an instance of VerificationResultStore.
     */
    public abstract boolean wasPreviouslyVerified(Origin origin);

    /** Implement for logging of VerifierResult for different embedders. */
    public abstract void recordResultMetrics(@VerifierResult int result);

    /** Implement for logging of VerificationTimeMetrics for different embedders. */
    public abstract void recordVerificationTimeMetrics(long duration, boolean online);

    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    @NativeMethods
    public interface Natives {
        JniUniquePtr<NativeOriginVerifier> init(
                OriginVerifier self, BrowserContextHandle browserContextHandle);

        boolean verifyOrigin(
                JniPtr<NativeOriginVerifier> self,
                @JniType("std::string") String packageName,
                @JniType("std::optional<std::vector<std::string>>")
                        String @Nullable [] signatureFingerprint,
                @JniType("std::string") String origin,
                @JniType("std::string") String relationship,
                @JniType("content::WebContents*") @Nullable WebContents webContents);
    }
}
