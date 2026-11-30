// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.annotation.SuppressLint;
import android.app.PendingIntent;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.ServiceConnection;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Bundle;
import android.os.IBinder;
import android.text.TextUtils;
import android.util.SparseBooleanArray;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;
import androidx.browser.customtabs.CustomTabsCallback;
import androidx.browser.customtabs.CustomTabsService;
import androidx.browser.customtabs.CustomTabsService.Relation;
import androidx.browser.customtabs.CustomTabsSessionTokenUtils;
import androidx.browser.customtabs.EngagementSignalsCallback;
import androidx.browser.customtabs.PostMessageServiceConnection;

import org.chromium.base.ContextUtils;
import org.chromium.base.TriState;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.BuildConfig;
import org.chromium.build.annotations.Contract;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.browserservices.PostMessageHandler;
import org.chromium.chrome.browser.browserservices.intents.BrowserCallbackWrapper;
import org.chromium.chrome.browser.browserservices.intents.SessionHolder;
import org.chromium.chrome.browser.browserservices.verification.ChromeOriginVerifier;
import org.chromium.chrome.browser.browserservices.verification.ChromeOriginVerifierFactory;
import org.chromium.chrome.browser.customtabs.content.EngagementSignalsHandler;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.init.ChromeBrowserInitializer;
import org.chromium.components.content_relationship_verification.OriginVerifier.OriginVerificationListener;
import org.chromium.components.embedder_support.util.Origin;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.installedapp.InstalledAppProviderImpl;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.common.Referrer;
import org.chromium.url.GURL;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Objects;
import java.util.Set;
import java.util.function.Supplier;

/** Manages the clients' state for Custom Tabs. This class is threadsafe. */
@NullMarked
class ClientManager {
    // Values for the "CustomTabs.MayLaunchUrlType" UMA histogram. Append-only.
    @IntDef({
        MayLaunchUrlType.NO_MAY_LAUNCH_URL,
        MayLaunchUrlType.LOW_CONFIDENCE,
        MayLaunchUrlType.HIGH_CONFIDENCE,
        MayLaunchUrlType.BOTH,
        MayLaunchUrlType.INVALID_SESSION,
        MayLaunchUrlType.NUM_ENTRIES
    })
    @Retention(RetentionPolicy.SOURCE)
    @interface MayLaunchUrlType {
        @VisibleForTesting int NO_MAY_LAUNCH_URL = 0;
        @VisibleForTesting int LOW_CONFIDENCE = 1;
        @VisibleForTesting int HIGH_CONFIDENCE = 2;
        @VisibleForTesting int BOTH = 3; // LOW + HIGH.
        int INVALID_SESSION = 4;
        int NUM_ENTRIES = 5;
    }

    // Values for the PredictionStatus. Append-only.
    @IntDef({PredictionStatus.NONE, PredictionStatus.GOOD, PredictionStatus.BAD})
    @Retention(RetentionPolicy.SOURCE)
    @interface PredictionStatus {
        @VisibleForTesting int NONE = 0;
        @VisibleForTesting int GOOD = 1;
        @VisibleForTesting int BAD = 2;
        int NUM_ENTRIES = 3;
    }

    // Values for the "CustomTabs.CalledWarmup" UMA histogram. Append-only.
    @IntDef({
        CalledWarmup.NO_SESSION_NO_WARMUP,
        CalledWarmup.NO_SESSION_WARMUP,
        CalledWarmup.SESSION_NO_WARMUP_ALREADY_CALLED,
        CalledWarmup.SESSION_NO_WARMUP_NOT_CALLED,
        CalledWarmup.SESSION_WARMUP
    })
    @Retention(RetentionPolicy.SOURCE)
    @interface CalledWarmup {
        @VisibleForTesting int NO_SESSION_NO_WARMUP = 0;
        @VisibleForTesting int NO_SESSION_WARMUP = 1;
        @VisibleForTesting int SESSION_NO_WARMUP_ALREADY_CALLED = 2;
        @VisibleForTesting int SESSION_NO_WARMUP_NOT_CALLED = 3;
        @VisibleForTesting int SESSION_WARMUP = 4;
        @VisibleForTesting int NUM_ENTRIES = 5;
    }

    /** To be called when a client gets disconnected. */
    public interface DisconnectCallback {
        void run(SessionHolder session);
    }

    private static class KeepAliveServiceConnection implements ServiceConnection {
        private final Context mContext;
        private final Intent mServiceIntent;
        private boolean mHasDied;
        private boolean mIsBound;

        public KeepAliveServiceConnection(Context context, Intent serviceIntent) {
            mContext = context;
            mServiceIntent = serviceIntent;
        }

        /**
         * Connects to the service identified by |serviceIntent|. Does not reconnect if the service
         * got disconnected at some point from the other end (remote process death).
         */
        public boolean connect() {
            if (mIsBound) return true;
            // If the remote process died at some point, it doesn't make sense to resurrect it.
            if (mHasDied) return false;

            boolean ok;
            try {
                ok = mContext.bindService(mServiceIntent, this, Context.BIND_AUTO_CREATE);
            } catch (SecurityException e) {
                return false;
            }
            mIsBound = ok;
            return ok;
        }

        /**
         * Disconnects from the remote process. Safe to call even if {@link #connect} returned
         * false, or if the remote service died.
         */
        public void disconnect() {
            if (mIsBound) {
                mContext.unbindService(this);
                mIsBound = false;
            }
        }

        @Override
        public void onServiceConnected(ComponentName name, IBinder service) {}

        @Override
        public void onServiceDisconnected(ComponentName name) {
            if (mIsBound) {
                // The remote process has died. This typically happens if the system is low enough
                // on memory to kill one of the last process on the "kill list". In this case, we
                // shouldn't resurrect the process (which happens with BIND_AUTO_CREATE) because
                // that could create a "restart/kill" loop.
                mHasDied = true;
                disconnect();
            }
        }
    }

    /** Per-session values. */
    private static class SessionParams {
        public final int uid;
        private int mPid;
        private @Nullable BrowserCallbackWrapper mCallback;
        private @Nullable IBinder mCallbackBinder;
        private @Nullable EngagementSignalsCallback mEngagementSignalsCallback;
        public final DisconnectCallback disconnectCallback;
        public final @Nullable PostMessageHandler postMessageHandler;
        private @Nullable PostMessageServiceConnection mServiceConnection;
        public final Set<Origin> mLinkedOrigins = new HashSet<>();
        public @Nullable ChromeOriginVerifier originVerifier;
        public boolean mIgnoreFragments;
        public boolean lowConfidencePrediction;
        public boolean highConfidencePrediction;
        private @Nullable String mPackageName;
        private boolean mShouldHideDomain;
        private boolean mShouldSpeculateLoadOnCellular;
        private boolean mShouldSendNavigationInfo;
        private boolean mShouldSendBottomBarScrollState;
        private @Nullable KeepAliveServiceConnection mKeepAliveConnection;
        private @Nullable String mPredictedUrl;
        private boolean mCanUseHiddenTab;
        private boolean mAllowParallelRequest;
        private boolean mAllowResourcePrefetch;
        private boolean mShouldGetPageLoadMetrics;
        private @Nullable Supplier<Boolean> mEngagementSignalsAvailableSupplier;
        private final @Nullable EngagementSignalsHandler mEngagementSignalsHandler;

        public SessionParams(
                Context context,
                int uid,
                int pid,
                BrowserCallbackWrapper callback,
                @Nullable IBinder callbackBinder,
                DisconnectCallback disconnectCallback,
                @Nullable PostMessageHandler postMessageHandler,
                @Nullable PostMessageServiceConnection serviceConnection,
                @Nullable EngagementSignalsHandler engagementSignalsHandler) {
            this.uid = uid;
            mPid = pid;
            mPackageName = getPackageName(context, uid);
            mCallback = callback;
            mCallbackBinder = callbackBinder;
            this.disconnectCallback = disconnectCallback;
            this.postMessageHandler = postMessageHandler;
            mServiceConnection = serviceConnection;
            if (postMessageHandler != null) {
                assert mPackageName != null;
                assumeNonNull(mServiceConnection);
                mServiceConnection.setPackageName(mPackageName);
            }
            mEngagementSignalsHandler = engagementSignalsHandler;
        }

        public int getPid() {
            return mPid;
        }

        public @Nullable PostMessageServiceConnection getServiceConnection() {
            return mServiceConnection;
        }

        public void cleanUpOriginVerifier() {
            ChromeOriginVerifier verifier = originVerifier;
            originVerifier = null;
            if (verifier != null) {
                PostTask.runOrPostTask(TaskTraits.UI_DEFAULT, verifier::cleanUp);
            }
        }

        public void updateClientOnReattach(
                Context context,
                int pid,
                @Nullable PostMessageServiceConnection newServiceConnection) {
            mPid = pid;
            cleanUpOriginVerifier();
            if (newServiceConnection != null && mServiceConnection != newServiceConnection) {
                if (mPackageName != null) {
                    newServiceConnection.setPackageName(mPackageName);
                }
                PostMessageServiceConnection previousServiceConnection = mServiceConnection;
                mServiceConnection = newServiceConnection;
                if (postMessageHandler != null) {
                    postMessageHandler.setPostMessageBackend(newServiceConnection);
                }
                if (previousServiceConnection != null) {
                    PostTask.runOrPostTask(
                            TaskTraits.UI_DEFAULT,
                            () -> previousServiceConnection.cleanup(context));
                }
            }
        }

        /** Overrides package name with given String. TO be used for testing only. */
        void overridePackageNameForTesting(String newPackageName) {
            mPackageName = newPackageName;
        }

        /**
         * @return The package name for this session.
         */
        public @Nullable String getPackageName() {
            return mPackageName;
        }

        private static @Nullable String getPackageName(Context context, int uid) {
            PackageManager packageManager = context.getPackageManager();
            String[] packageList = assumeNonNull(packageManager.getPackagesForUid(uid));
            if (packageList.length == 0 || TextUtils.isEmpty(packageList[0])) return null;
            // Return the first package name if more than 1 is found when sharedUserId is used
            return packageList[0];
        }

        public @Nullable KeepAliveServiceConnection getKeepAliveConnection() {
            return mKeepAliveConnection;
        }

        public void setKeepAliveConnection(KeepAliveServiceConnection serviceConnection) {
            mKeepAliveConnection = serviceConnection;
        }

        public void setPredictionMetrics(@Nullable String predictedUrl, boolean lowConfidence) {
            mPredictedUrl = predictedUrl;
            highConfidencePrediction |= !TextUtils.isEmpty(predictedUrl);
            lowConfidencePrediction |= lowConfidence;
        }

        /**
         * Resets the prediction metrics. This clears the predicted URL, last prediction time,
         * and whether a low and/or high confidence prediction has been done.
         */
        public void resetPredictionMetrics() {
            mPredictedUrl = null;
            highConfidencePrediction = false;
            lowConfidencePrediction = false;
        }

        public @Nullable String getPredictedUrl() {
            return mPredictedUrl;
        }

        public @Nullable BrowserCallbackWrapper getCallback() {
            return mCallback;
        }

        public @Nullable IBinder getCallbackBinder() {
            return mCallbackBinder;
        }

        public void setCallback(
                @Nullable BrowserCallbackWrapper callback, @Nullable IBinder callbackBinder) {
            mCallback = callback;
            mCallbackBinder = callbackBinder;
        }

        public @Nullable EngagementSignalsCallback getEngagementSignalsCallback() {
            return mEngagementSignalsCallback;
        }

        public void setEngagementSignalsCallback(EngagementSignalsCallback callback) {
            mEngagementSignalsCallback = callback;
        }

        public void setEngagementSignalsAvailableSupplier(@Nullable Supplier<Boolean> supplier) {
            mEngagementSignalsAvailableSupplier = supplier;
        }

        public @Nullable Supplier<Boolean> getEngagementSignalsAvailableSupplier() {
            return mEngagementSignalsAvailableSupplier;
        }

        public @Nullable EngagementSignalsHandler getEngagementSignalsHandler() {
            return mEngagementSignalsHandler;
        }
    }

    /** A wrapper around {@link InstalledAppProviderImpl} to aid testing. */
    interface InstalledAppProviderWrapper {
        /**
         * Calls through to {@link InstalledAppProviderImpl#isAppInstalledAndAssociatedWithOrigin}.
         */
        boolean isAppInstalledAndAssociatedWithOrigin(String packageName, Origin origin);
    }

    private static class ProdInstalledAppProviderWrapper implements InstalledAppProviderWrapper {
        @Override
        public boolean isAppInstalledAndAssociatedWithOrigin(String packageName, Origin origin) {
            return InstalledAppProviderImpl.isAppInstalledAndAssociatedWithOrigin(
                    packageName, new GURL(origin.toString()));
        }
    }

    private final InstalledAppProviderWrapper mInstalledAppProviderWrapper;

    private final Map<SessionHolder, SessionParams> mSessionParams = new HashMap<>();

    private final SparseBooleanArray mUidHasCalledWarmup = new SparseBooleanArray();
    private boolean mWarmupHasBeenCalled;

    public ClientManager() {
        this(new ProdInstalledAppProviderWrapper());
    }

    public ClientManager(InstalledAppProviderWrapper installedAppProviderWrapper) {
        mInstalledAppProviderWrapper = installedAppProviderWrapper;
        RequestThrottler.loadInBackground();
    }

    /**
     * Returns whether {@code session} has a non-null callback and passes caller/creator UID
     * validation for registration under {@code uid}.
     */
    public synchronized boolean canRegisterSession(@Nullable SessionHolder session, int uid) {
        if (session == null) return false;
        return hasCallback(session) && isRegistrationUidAllowedLocked(session, uid);
    }

    private static boolean hasCallback(SessionHolder session) {
        return switch (session) {
            case SessionHolder.AuthTab authTab -> authTab.getToken().getCallback() != null;
            case SessionHolder.CustomTab customTab -> customTab.getToken().getCallback() != null;
        };
    }

    private static @Nullable BrowserCallbackWrapper createCallbackWrapper(SessionHolder session) {
        return switch (session) {
            case SessionHolder.AuthTab authTab -> {
                var callback = authTab.getToken().getCallback();
                yield callback == null ? null : new BrowserCallbackWrapper(callback);
            }
            case SessionHolder.CustomTab customTab -> {
                var callback = customTab.getToken().getCallback();
                yield callback == null ? null : new BrowserCallbackWrapper(callback);
            }
        };
    }

    private boolean isRegistrationUidAllowedLocked(SessionHolder session, int uid) {
        if (!ChromeFeatureList.sCctVerifySessionCallerUid.isEnabled()) return true;
        if (session.hasId()) {
            PendingIntent sessionId = getSessionId(session);
            if (sessionId != null) {
                int creatorUid = sessionId.getCreatorUid();
                // On Android, valid app UIDs are positive and cancelled PendingIntents return -1;
                // in Robolectric, unconfigured ShadowPendingIntent instances default to 0.
                boolean isUnconfiguredRobolectricIntent =
                        BuildConfig.IS_ROBOLECTRIC && creatorUid == 0;
                if (!isUnconfiguredRobolectricIntent && (creatorUid < 0 || creatorUid != uid)) {
                    return false;
                }
            }
        }
        SessionParams existingParams = mSessionParams.get(session);
        return existingParams == null || existingParams.uid == uid;
    }

    /**
     * Creates a new session.
     *
     * @param session Session provided by the client.
     * @param uid Client UID, as returned by Binder.getCallingUid(),
     * @param onDisconnect To be called on the UI thread when a client gets disconnected.
     * @param postMessageHandler The handler to be used for postMessage related operations.
     * @return true for success.
     */
    public synchronized boolean newSession(
            SessionHolder session,
            int uid,
            int pid,
            DisconnectCallback onDisconnect,
            @Nullable PostMessageHandler postMessageHandler,
            @Nullable PostMessageServiceConnection serviceConnection,
            @Nullable EngagementSignalsHandler engagementSignalsHandler) {
        assert !session.isCustomTab()
                || (postMessageHandler != null
                        && serviceConnection != null
                        && engagementSignalsHandler != null);

        @Nullable BrowserCallbackWrapper callbackWrapper = createCallbackWrapper(session);
        if (callbackWrapper == null) return false;
        if (!isRegistrationUidAllowedLocked(session, uid)) return false;

        @Nullable IBinder callbackBinder =
                ChromeFeatureList.sCctVerifySessionCallerUid.isEnabled()
                        ? getCallbackBinder(session)
                        : null;
        SessionParams existingParams = mSessionParams.get(session);
        if (existingParams != null) {
            IBinder previousBinder = existingParams.getCallbackBinder();
            existingParams.setCallback(callbackWrapper, callbackBinder);
            if (ChromeFeatureList.sCctVerifySessionCallerUid.isEnabled()
                    && !Objects.equals(previousBinder, callbackBinder)) {
                existingParams.updateClientOnReattach(
                        ContextUtils.getApplicationContext(), pid, serviceConnection);
                // HashMap#put preserves the existing key instance when equals() matches on the
                // PendingIntent session ID. Remove first so mSessionParams.keySet() (used by
                // cleanupAll() and uidToSessions()) stores the token with the latest callback
                // IBinder.
                mSessionParams.remove(session);
                mSessionParams.put(session, existingParams);
            }
        } else {
            SessionParams params =
                    new SessionParams(
                            ContextUtils.getApplicationContext(),
                            uid,
                            pid,
                            callbackWrapper,
                            callbackBinder,
                            onDisconnect,
                            postMessageHandler,
                            serviceConnection,
                            engagementSignalsHandler);
            mSessionParams.put(session, params);
        }

        return true;
    }

    private static @Nullable PendingIntent getSessionId(SessionHolder session) {
        return switch (session) {
            case SessionHolder.AuthTab authTab -> authTab.getToken().getId();
            case SessionHolder.CustomTab customTab ->
                    CustomTabsSessionTokenUtils.getSessionId(customTab.getToken());
        };
    }

    @SuppressLint("RestrictedApi")
    private static @Nullable IBinder getCallbackBinder(SessionHolder session) {
        return switch (session) {
            case SessionHolder.AuthTab authTab -> authTab.getToken().getCallbackBinder();
            case SessionHolder.CustomTab customTab ->
                    CustomTabsSessionTokenUtils.getCallbackBinder(customTab.getToken());
        };
    }

    private static boolean isCallbackMatchingParams(SessionHolder session, SessionParams params) {
        if (!session.hasId()) return true;
        IBinder callbackBinder = getCallbackBinder(session);
        return callbackBinder != null && callbackBinder.equals(params.getCallbackBinder());
    }

    /**
     * Verifies that {@code session} may be used by {@code uid} when {@link
     * ChromeFeatureList#sCctVerifySessionCallerUid} is enabled. Checks both registered session UID
     * ownership and active callback {@link IBinder} matching. When the kill switch is disabled,
     * returns {@code session != null} so callers fall through to legacy checks.
     */
    public synchronized boolean verifySessionCaller(@Nullable SessionHolder session, int uid) {
        if (session == null) return false;
        if (!ChromeFeatureList.sCctVerifySessionCallerUid.isEnabled()) return true;
        SessionParams params = mSessionParams.get(session);
        return params != null && params.uid == uid && isCallbackMatchingParams(session, params);
    }

    /**
     * Verifies that {@code session} is registered in {@link ClientManager} and, when {@link
     * ChromeFeatureList#sCctVerifySessionCallerUid} is enabled, owned by {@code uid} with the
     * active callback {@link IBinder}.
     */
    public synchronized boolean verifyRegisteredSessionCaller(
            @Nullable SessionHolder session, int uid) {
        if (session == null) return false;
        SessionParams params = mSessionParams.get(session);
        if (params == null) return false;
        if (!ChromeFeatureList.sCctVerifySessionCallerUid.isEnabled()) return true;
        return params.uid == uid && isCallbackMatchingParams(session, params);
    }

    /**
     * Returns whether {@code uid} may access the active handler for {@code session}.
     *
     * <p>When {@link ChromeFeatureList#sCctVerifySessionCallerUid} is disabled, returns {@code
     * session != null}. Otherwise, when {@code session} is registered in {@link ClientManager}, the
     * caller UID and callback {@link IBinder} must match the registered session; when {@code
     * session} is not registered (e.g. a Binder-only session token), access is permitted only if
     * {@code session} does not rely on a {@link PendingIntent} session ID for equality.
     */
    public synchronized boolean canCallerAccessActiveSession(
            @Nullable SessionHolder session, int uid) {
        if (session == null) return false;
        if (!ChromeFeatureList.sCctVerifySessionCallerUid.isEnabled()) return true;
        SessionParams params = mSessionParams.get(session);
        if (params != null) {
            return params.uid == uid && isCallbackMatchingParams(session, params);
        }
        return !session.hasId();
    }

    /**
     * Returns whether {@code session}'s callback Binder matches the currently active callback for
     * that session. Returns {@code true} when {@code !session.hasId()} because Binder-only tokens
     * already enforce {@link IBinder} identity in {@link SessionHolder#equals}.
     */
    @VisibleForTesting
    synchronized boolean isActiveCallbackForSession(@Nullable SessionHolder session) {
        if (session == null) return false;
        if (!session.hasId()) return true;
        SessionParams params = mSessionParams.get(session);
        return params != null && isCallbackMatchingParams(session, params);
    }

    /**
     * Records that {@link CustomTabsConnection#warmup(long)} has been called from the given uid.
     */
    public synchronized void recordUidHasCalledWarmup(int uid) {
        mWarmupHasBeenCalled = true;
        mUidHasCalledWarmup.put(uid, true);
    }

    /**
     * @return all the sessions originating from a given {@code uid}.
     */
    public synchronized List<SessionHolder> uidToSessions(int uid) {
        List<SessionHolder> sessions = new ArrayList<>();
        for (Map.Entry<SessionHolder, SessionParams> entry : mSessionParams.entrySet()) {
            if (entry.getValue().uid == uid) sessions.add(entry.getKey());
        }
        return sessions;
    }

    /**
     * Updates the client behavior stats and returns whether speculation is allowed.
     *
     * <p>The first call to the "low priority" mode is not throttled. Subsequent ones are.
     *
     * @param session Client session.
     * @param uid As returned by Binder.getCallingUid().
     * @param url Predicted URL.
     * @param lowConfidence whether the request contains some "low confidence" URLs.
     * @return true if speculation is allowed.
     */
    public synchronized boolean updateStatsAndReturnWhetherAllowed(
            SessionHolder session, int uid, @Nullable String url, boolean lowConfidence) {
        SessionParams params = mSessionParams.get(session);
        if (params == null || params.uid != uid) return false;
        if (ChromeFeatureList.sCctVerifySessionCallerUid.isEnabled()
                && !isCallbackMatchingParams(session, params)) {
            return false;
        }
        boolean firstLowConfidencePrediction =
                TextUtils.isEmpty(url) && lowConfidence && !params.lowConfidencePrediction;
        params.setPredictionMetrics(url, lowConfidence);
        if (firstLowConfidencePrediction) return true;
        RequestThrottler throttler = RequestThrottler.getForUid(uid);
        return throttler.updateStatsAndReturnWhetherAllowed();
    }

    @VisibleForTesting
    synchronized @CalledWarmup int getWarmupState(@Nullable SessionHolder session) {
        SessionParams params = mSessionParams.get(session);
        boolean hasValidSession = params != null;
        boolean hasUidCalledWarmup =
                hasValidSession && mUidHasCalledWarmup.get(assumeNonNull(params).uid);
        int result =
                mWarmupHasBeenCalled
                        ? CalledWarmup.NO_SESSION_WARMUP
                        : CalledWarmup.NO_SESSION_NO_WARMUP;
        if (hasValidSession) {
            if (hasUidCalledWarmup) {
                result = CalledWarmup.SESSION_WARMUP;
            } else {
                result =
                        mWarmupHasBeenCalled
                                ? CalledWarmup.SESSION_NO_WARMUP_ALREADY_CALLED
                                : CalledWarmup.SESSION_NO_WARMUP_NOT_CALLED;
            }
        }
        return result;
    }

    /**
     * @return the prediction outcome. PredictionStatus.NONE if mSessionParams.get(session) returns
     *     null.
     */
    @VisibleForTesting
    synchronized @PredictionStatus int getPredictionOutcome(
            @Nullable SessionHolder session, String url) {
        SessionParams params = mSessionParams.get(session);
        if (params == null) return PredictionStatus.NONE;

        String predictedUrl = params.getPredictedUrl();
        if (predictedUrl == null) return PredictionStatus.NONE;

        boolean urlsMatch =
                TextUtils.equals(predictedUrl, url)
                        || (params.mIgnoreFragments
                                && UrlUtilities.urlsMatchIgnoringFragments(predictedUrl, url));
        return urlsMatch ? PredictionStatus.GOOD : PredictionStatus.BAD;
    }

    public synchronized boolean isSessionValid(SessionHolder session) {
        return mSessionParams.get(session) != null;
    }

    /** Registers that a client has launched a URL inside a Custom Tab. */
    public synchronized void registerLaunch(@Nullable SessionHolder session, String url) {
        @PredictionStatus int outcome = getPredictionOutcome(session, url);

        SessionParams params = mSessionParams.get(session);
        if (outcome == PredictionStatus.GOOD) {
            RequestThrottler.getForUid(assumeNonNull(params).uid)
                    .registerSuccess(params.mPredictedUrl);
        }
        RecordHistogram.recordEnumeratedHistogram(
                "CustomTabs.WarmupStateOnLaunch",
                getWarmupState(session),
                CalledWarmup.NUM_ENTRIES);

        if (params == null) {
            RecordHistogram.recordEnumeratedHistogram(
                    "CustomTabs.MayLaunchUrlType",
                    MayLaunchUrlType.INVALID_SESSION,
                    MayLaunchUrlType.NUM_ENTRIES);
            return;
        }

        @MayLaunchUrlType
        int value =
                (params.lowConfidencePrediction ? MayLaunchUrlType.LOW_CONFIDENCE : 0)
                        + (params.highConfidencePrediction ? MayLaunchUrlType.HIGH_CONFIDENCE : 0);
        RecordHistogram.recordEnumeratedHistogram(
                "CustomTabs.MayLaunchUrlType", value, MayLaunchUrlType.NUM_ENTRIES);
        params.resetPredictionMetrics();
    }

    public synchronized int postMessage(SessionHolder session, int uid, String message) {
        SessionParams params = mSessionParams.get(session);
        if (params == null) {
            return ChromeFeatureList.sCctVerifySessionCallerUid.isEnabled() && session.hasId()
                    ? CustomTabsService.RESULT_FAILURE_DISALLOWED
                    : CustomTabsService.RESULT_FAILURE_MESSAGING_ERROR;
        }
        if (ChromeFeatureList.sCctVerifySessionCallerUid.isEnabled()
                && (params.uid != uid || !isCallbackMatchingParams(session, params))) {
            return CustomTabsService.RESULT_FAILURE_DISALLOWED;
        }
        return assumeNonNull(params.postMessageHandler).postMessageFromClientApp(message);
    }

    /**
     * See {@link PostMessageServiceConnection#bindSessionToPostMessageService(Context, String)}.
     */
    public boolean bindToPostMessageServiceForSession(SessionHolder session) {
        return callOnSession(
                session,
                false,
                params ->
                        assumeNonNull(params.getServiceConnection())
                                .bindSessionToPostMessageService(
                                        ContextUtils.getApplicationContext()));
    }

    /** See {@link PostMessageHandler#initializeWithPostMessageUri(Uri, Uri)}. */
    public void initializeWithPostMessageOriginForSession(
            SessionHolder session, Uri origin, @Nullable Uri targetOrigin) {
        callOnSession(
                session,
                params ->
                        assumeNonNull(params.postMessageHandler)
                                .initializeWithPostMessageUri(origin, targetOrigin));
    }

    public synchronized boolean validateRelationship(
            SessionHolder session, int relation, Origin origin, @Nullable Bundle extras) {
        return validateRelationshipInternal(session, relation, origin, null, false, null);
    }

    /** Validates the link between the client and the origin. */
    public synchronized void verifyAndInitializeWithPostMessageOriginForSession(
            SessionHolder session,
            Origin origin,
            @Nullable Origin targetOrigin,
            @Relation int relation) {
        validateRelationshipInternal(session, relation, origin, targetOrigin, true, null);
    }

    /**
     * Call validateRelationship to verify and store whether given origin is valid as a source
     * origin of prefetch.
     *
     * @param session client session.
     * @param sourceOrigin origin to be verified.
     * @param callback callback to be called after verification is finished.
     */
    public synchronized void validateSourceOriginOfPrefetch(
            SessionHolder session, Origin sourceOrigin, Runnable callback) {
        validateRelationshipInternal(
                session,
                CustomTabsService.RELATION_USE_AS_ORIGIN,
                sourceOrigin,
                null,
                false,
                callback);
    }

    private synchronized boolean isSessionCallbackStillActive(
            SessionHolder session, SessionParams expectedParams) {
        return mSessionParams.get(session) == expectedParams
                && isCallbackMatchingParams(session, expectedParams);
    }

    /** Can't be called on UI Thread. */
    private synchronized boolean validateRelationshipInternal(
            SessionHolder session,
            int relation,
            Origin origin,
            @Nullable Origin targetOrigin,
            boolean initializePostMessageChannel,
            @Nullable Runnable internalCallback) {
        SessionParams params = mSessionParams.get(session);
        if (params == null || TextUtils.isEmpty(params.getPackageName())) return false;
        if (ChromeFeatureList.sCctVerifySessionCallerUid.isEnabled()
                && !isCallbackMatchingParams(session, params)) {
            return false;
        }

        OriginVerificationListener listener =
                (packageName, verifiedOrigin, verified, online) -> {
                    assert origin.equals(verifiedOrigin);
                    if (ChromeFeatureList.sCctVerifySessionCallerUid.isEnabled()
                            && !isSessionCallbackStillActive(session, params)) {
                        return;
                    }

                    BrowserCallbackWrapper callback = getCallbackForSession(session);
                    if (callback != null) {
                        Bundle extras = null;
                        if (verified && online != TriState.NOT_SET) {
                            extras = new Bundle();
                            extras.putBoolean(
                                    CustomTabsCallback.ONLINE_EXTRAS_KEY, online == TriState.TRUE);
                        }
                        callback.onRelationshipValidationResult(
                                relation, origin.uri(), verified, extras);
                    }
                    if (initializePostMessageChannel) {
                        assumeNonNull(params.postMessageHandler);
                        if (targetOrigin != null) {
                            params.postMessageHandler.setPostMessageTargetUri(targetOrigin.uri());
                        }
                        params.postMessageHandler.onOriginVerified(
                                packageName, verifiedOrigin, verified, online);
                    }

                    if (internalCallback != null) {
                        internalCallback.run();
                    }
                };

        ChromeOriginVerifier verifier =
                ChromeOriginVerifierFactory.create(
                        params.getPackageName(), relation, /* webContents= */ null);
        params.originVerifier = verifier;

        ChromeBrowserInitializer.getInstance()
                .runNowOrAfterFullBrowserStarted(
                        () ->
                                PostTask.runOrPostTask(
                                        TaskTraits.UI_DEFAULT,
                                        () -> {
                                            if (ChromeFeatureList.sCctVerifySessionCallerUid
                                                            .isEnabled()
                                                    && !isSessionCallbackStillActive(
                                                            session, params)) {
                                                verifier.cleanUp();
                                                return;
                                            }
                                            verifier.start(listener, origin);
                                        }));
        if (relation == CustomTabsService.RELATION_HANDLE_ALL_URLS
                && mInstalledAppProviderWrapper.isAppInstalledAndAssociatedWithOrigin(
                        params.getPackageName(), origin)) {
            params.mLinkedOrigins.add(origin);
        }
        return true;
    }

    /**
     * @return The postMessage origin for the given session.
     */
    @Nullable Uri getPostMessageOriginForSessionForTesting(SessionHolder session) {
        return callOnSession(
                session,
                null,
                params ->
                        assumeNonNull(params.postMessageHandler)
                                .getPostMessageUriForTesting() // IN-TEST
                );
    }

    /**
     * @return The postMessage target origin for the given session.
     */
    @Nullable Uri getPostMessageTargetOriginForSessionForTesting(SessionHolder session) {
        return callOnSession(
                session,
                null,
                params ->
                        assumeNonNull(params.postMessageHandler)
                                .getPostMessageTargetUriForTesting() // IN-TEST
                );
    }

    /** See {@link PostMessageHandler#reset(WebContents)}. */
    public void resetPostMessageHandlerForSession(
            @Nullable SessionHolder session, @Nullable WebContents webContents) {
        callOnSession(
                session,
                params -> {
                    if (params.postMessageHandler != null) {
                        params.postMessageHandler.reset(webContents);
                    }
                });
    }

    /**
     * @return The referrer that is associated with the client owning given session.
     */
    public synchronized @Nullable Referrer getDefaultReferrerForSession(
            SessionHolder sessionHolder) {
        return IntentHandler.constructValidReferrerForAuthority(
                getClientPackageNameForSession(sessionHolder));
    }

    /**
     * @return The package name associated with the client owning the given session.
     */
    public @Nullable String getClientPackageNameForSession(@Nullable SessionHolder session) {
        return callOnSession(session, null, SessionParams::getPackageName);
    }

    /**
     * @return The UID associated with the client owning the given session.
     */
    public int getClientUidForSession(@Nullable SessionHolder session) {
        return callOnSession(session, -1, params -> params.uid);
    }

    /**
     * @return The PID associated with the client owning the given session.
     */
    public int getClientPidForSession(@Nullable SessionHolder session) {
        return callOnSession(session, -1, SessionParams::getPid);
    }

    @Nullable PostMessageServiceConnection getServiceConnectionForTesting(
            @Nullable SessionHolder session) {
        return callOnSession(session, null, SessionParams::getServiceConnection);
    }

    /**
     * Overrides the package name for the given session to be the given package name. To be used for
     * testing only.
     */
    public void overridePackageNameForSessionForTesting(SessionHolder session, String packageName) {
        callOnSession(
                session, params -> params.overridePackageNameForTesting(packageName) // IN-TEST
                );
    }

    /**
     * @return The callback {@link SessionHolder} for the given session.
     */
    public @Nullable BrowserCallbackWrapper getCallbackForSession(@Nullable SessionHolder session) {
        return callOnSession(session, null, SessionParams::getCallback);
    }

    /**
     * @return Whether the urlbar should be hidden for the session on first page load. Urls are
     *     foced to show up after the user navigates away.
     */
    public boolean shouldHideDomainForSession(SessionHolder session) {
        return callOnSession(session, false, params -> params.mShouldHideDomain);
    }

    /** Sets whether the urlbar should be hidden for a given session. */
    public void setHideDomainForSession(SessionHolder session, boolean hide) {
        callOnSession(session, params -> params.mShouldHideDomain = hide);
    }

    /**
     * @return Whether bottom bar scrolling state should be recorded and shared for the session.
     */
    public boolean shouldSendBottomBarScrollStateForSession(SessionHolder session) {
        return callOnSession(session, false, params -> params.mShouldSendBottomBarScrollState);
    }

    /** Sets whether bottom bar scrolling state should be recorded and shared for the session. */
    public void setSendBottomBarScrollingStateForSessionn(SessionHolder session, boolean send) {
        callOnSession(session, params -> params.mShouldSendBottomBarScrollState = send);
    }

    /**
     * @return Whether navigation info should be recorded and shared for the session.
     */
    public boolean shouldSendNavigationInfoForSession(@Nullable SessionHolder session) {
        return callOnSession(session, false, params -> params.mShouldSendNavigationInfo);
    }

    /**
     * Sets whether navigation info should be recorded and shared for the current navigation in this
     * session.
     */
    public void setSendNavigationInfoForSession(@Nullable SessionHolder session, boolean send) {
        callOnSession(session, params -> params.mShouldSendNavigationInfo = send);
    }

    /**
     * @return Whether the fragment should be ignored for speculation matching.
     */
    public boolean getIgnoreFragmentsForSession(@Nullable SessionHolder session) {
        return callOnSession(session, false, params -> params.mIgnoreFragments);
    }

    /** Sets whether the fragment should be ignored for speculation matching. */
    public void setIgnoreFragmentsForSession(SessionHolder session, boolean value) {
        callOnSession(session, params -> params.mIgnoreFragments = value);
    }

    /**
     * @return Whether load speculation should be turned on for cellular networks for given session.
     */
    public boolean shouldSpeculateLoadOnCellularForSession(SessionHolder session) {
        return callOnSession(session, false, params -> params.mShouldSpeculateLoadOnCellular);
    }

    /**
     * Sets whether speculation should be turned on for mobile networks for given session. If it is
     * turned on, hidden tab speculation is turned on as well.
     */
    public void setSpeculateLoadOnCellularForSession(
            SessionHolder session, boolean shouldSpeculate) {
        callOnSession(
                session,
                params -> {
                    params.mShouldSpeculateLoadOnCellular = shouldSpeculate;
                    params.mCanUseHiddenTab = shouldSpeculate;
                });
    }

    /** Sets whether hidden tab speculation can be used. */
    public void setCanUseHiddenTab(SessionHolder session, boolean canUseHiddenTab) {
        callOnSession(session, params -> params.mCanUseHiddenTab = canUseHiddenTab);
    }

    /** Get whether hidden tab speculation can be used. The default is false. */
    public boolean getCanUseHiddenTab(SessionHolder session) {
        return callOnSession(session, false, params -> params.mCanUseHiddenTab);
    }

    public void setAllowParallelRequestForSession(SessionHolder session, boolean allowed) {
        callOnSession(session, params -> params.mAllowParallelRequest = allowed);
    }

    public boolean getAllowParallelRequestForSession(@Nullable SessionHolder session) {
        return callOnSession(session, false, params -> params.mAllowParallelRequest);
    }

    public void setAllowResourcePrefetchForSession(SessionHolder session, boolean allowed) {
        callOnSession(session, params -> params.mAllowResourcePrefetch = allowed);
    }

    public boolean getAllowResourcePrefetchForSession(@Nullable SessionHolder session) {
        return callOnSession(session, false, params -> params.mAllowResourcePrefetch);
    }

    public void setShouldGetPageLoadMetricsForSession(SessionHolder session, boolean allowed) {
        callOnSession(session, params -> params.mShouldGetPageLoadMetrics = allowed);
    }

    public boolean shouldGetPageLoadMetrics(SessionHolder session) {
        return ChromeFeatureList.isEnabled(ChromeFeatureList.CCT_NAVIGATION_METRICS)
                || callOnSession(session, false, params -> params.mShouldGetPageLoadMetrics);
    }

    /**
     * Returns whether an origin is first-party with respect to a session, that is if the
     * application linked to the session has a relation with the provided origin. This does not
     * calls OriginVerifier, but only checks the cached relations.
     *
     * @param session The session.
     * @param origin Origin to verify
     */
    public synchronized boolean isFirstPartyOriginForSession(
            @Nullable SessionHolder session, Origin origin) {
        return ChromeOriginVerifier.wasPreviouslyVerified(
                getClientPackageNameForSession(session),
                origin,
                CustomTabsService.RELATION_USE_AS_ORIGIN);
    }

    /** Tries to bind to a client to keep it alive, and returns true for success. */
    public synchronized boolean keepAliveForSession(
            @Nullable SessionHolder session, @Nullable Intent intent) {
        // When an application is bound to a service, its priority is raised to
        // be at least equal to the application's one. This binds to a placeholder
        // service (no calls to this service are made).
        if (intent == null || intent.getComponent() == null) return false;
        SessionParams params = mSessionParams.get(session);
        if (params == null) return false;

        KeepAliveServiceConnection connection = params.getKeepAliveConnection();

        if (connection == null) {
            String packageName = intent.getComponent().getPackageName();
            PackageManager pm = ContextUtils.getApplicationContext().getPackageManager();
            // Only binds to the application associated to this session.
            if (!Arrays.asList(pm.getPackagesForUid(params.uid)).contains(packageName)) {
                return false;
            }
            Intent serviceIntent = new Intent().setComponent(intent.getComponent());
            connection =
                    new KeepAliveServiceConnection(
                            ContextUtils.getApplicationContext(), serviceIntent);
        }

        boolean ok = connection.connect();
        if (ok) params.setKeepAliveConnection(connection);
        return ok;
    }

    /** Unbind from the KeepAlive service for a client. */
    public void dontKeepAliveForSession(@Nullable SessionHolder session) {
        callOnSession(
                session,
                params -> {
                    KeepAliveServiceConnection connection = params.getKeepAliveConnection();
                    if (connection == null) return;

                    connection.disconnect();
                });
    }

    /** See {@link RequestThrottler#isPrerenderingAllowed()} */
    public synchronized boolean isPrerenderingAllowed(int uid) {
        return RequestThrottler.getForUid(uid).isPrerenderingAllowed();
    }

    /** See {@link RequestThrottler#registerPrerenderRequest(String)} */
    public synchronized void registerPrerenderRequest(int uid, String url) {
        RequestThrottler.getForUid(uid).registerPrerenderRequest(url);
    }

    /** See {@link RequestThrottler#reset()} */
    public synchronized void resetThrottling(int uid) {
        RequestThrottler.getForUid(uid).reset();
    }

    /** See {@link RequestThrottler#ban()} */
    public synchronized void ban(int uid) {
        RequestThrottler.getForUid(uid).ban();
    }

    /** Cleans up all data associated with all sessions. */
    public synchronized void cleanupAll() {
        // cleanupSessionInternal modifies mSessionParams therefore we need a copy
        List<SessionHolder> sessions = new ArrayList<>(mSessionParams.keySet());
        for (SessionHolder session : sessions) cleanupSession(session);
    }

    /**
     * Handle any clean up left after a session is destroyed.
     *
     * @param session The session that has been destroyed.
     */
    private void cleanupSessionInternal(SessionHolder session) {
        callOnSession(
                session,
                params -> {
                    mSessionParams.remove(session);
                    PostMessageServiceConnection serviceConnection = params.getServiceConnection();
                    if (serviceConnection != null) {
                        serviceConnection.cleanup(ContextUtils.getApplicationContext());
                    }
                    params.cleanUpOriginVerifier();
                    if (params.disconnectCallback != null) params.disconnectCallback.run(session);
                    mUidHasCalledWarmup.delete(params.uid);
                });
    }

    /**
     * Destroys session when its callback become invalid if the callback is used as identifier.
     *
     * @param session The session with invalid callback.
     * @return Whether cleanup was accepted for {@code session} (false if ignored due to a
     *     non-matching callback {@link IBinder}).
     */
    public synchronized boolean cleanupSession(@Nullable SessionHolder session) {
        if (session == null) return false;
        if (ChromeFeatureList.sCctVerifySessionCallerUid.isEnabled()
                && !isActiveCallbackForSession(session)) {
            return false;
        }
        if (session.hasId() && mSessionParams.containsKey(session)) {
            SessionParams params = assumeNonNull(mSessionParams.get(session));
            // Leave session parameters, so client might update callback later.
            // The session will be completely removed when system runs low on memory.
            // {@see #cleanupUnusedSessions}
            params.setCallback(null, null);
            if (ChromeFeatureList.sCctVerifySessionCallerUid.isEnabled()) {
                params.cleanUpOriginVerifier();
            }
        } else {
            cleanupSessionInternal(session);
        }
        return true;
    }

    /** Clean up all sessions which are not currently used. */
    public synchronized void cleanupUnusedSessions() {
        // cleanupSessionInternal modifies mSessionParams therefore we need a copy
        List<SessionHolder> sessions = new ArrayList<>(mSessionParams.keySet());
        for (SessionHolder session : sessions) {
            var params = assumeNonNull(mSessionParams.get(session));
            if (params.getCallback() == null) {
                cleanupSessionInternal(session);
            }
        }
    }

    public void setEngagementSignalsCallbackForSession(
            SessionHolder session, EngagementSignalsCallback callback) {
        callOnSession(session, params -> params.setEngagementSignalsCallback(callback));
    }

    public @Nullable EngagementSignalsCallback getEngagementSignalsCallbackForSession(
            SessionHolder session) {
        return callOnSession(session, null, SessionParams::getEngagementSignalsCallback);
    }

    public void setEngagementSignalsAvailableSupplierForSession(
            SessionHolder session, @Nullable Supplier<Boolean> supplier) {
        callOnSession(session, params -> params.setEngagementSignalsAvailableSupplier(supplier));
    }

    public @Nullable Supplier<Boolean> getEngagementSignalsAvailableSupplierForSession(
            SessionHolder session) {
        return callOnSession(session, null, SessionParams::getEngagementSignalsAvailableSupplier);
    }

    public @Nullable EngagementSignalsHandler getEngagementSignalsHandlerForSession(
            @Nullable SessionHolder session) {
        return callOnSession(session, null, SessionParams::getEngagementSignalsHandler);
    }

    private interface SessionParamsCallback<T> {
        @Nullable T run(SessionParams params);
    }

    @Contract("_, !null, _ -> !null")
    private synchronized <T> @Nullable T callOnSession(
            @Nullable SessionHolder session,
            @Nullable T fallback,
            SessionParamsCallback<T> callback) {
        SessionParams params = mSessionParams.get(session);
        if (params == null) return fallback;
        return callback.run(params);
    }

    private interface SessionParamsRunnable {
        void run(SessionParams params);
    }

    private synchronized void callOnSession(
            @Nullable SessionHolder session, SessionParamsRunnable runnable) {
        SessionParams params = mSessionParams.get(session);
        if (params == null) return;
        runnable.run(params);
    }
}
