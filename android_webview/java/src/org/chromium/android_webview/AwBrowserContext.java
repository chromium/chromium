// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview;

import android.content.Context;
import android.content.SharedPreferences;
import android.util.LruCache;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.annotation.UiThread;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.NativeMethods;

import org.chromium.android_webview.common.Lifetime;
import org.chromium.android_webview.common.MediaIntegrityApiStatus;
import org.chromium.android_webview.common.MediaIntegrityProvider;
import org.chromium.android_webview.http_headers.AwHeaderInterceptorStore;
import org.chromium.base.ContextUtils;
import org.chromium.base.StrictModeContext;
import org.chromium.base.ThreadUtils;
import org.chromium.base.lifetime.LifetimeAssert;
import org.chromium.base.memory.MemoryPressureMonitor;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.blink.mojom.PermissionStatus;
import org.chromium.content_public.browser.BrowserContextHandle;
import org.chromium.content_public.browser.ContentViewStatics;
import org.chromium.url.GURL;
import org.chromium.url.Origin;

import java.util.Collections;
import java.util.List;
import java.util.Objects;
import java.util.Set;

/**
 * Java side of the Browser Context: contains all the java side objects needed to host one browsing
 * session (i.e. profile).
 *
 * <p>Note that historically WebView was running in single process mode, and limitations on renderer
 * process only being able to use a single browser context, currently there can only be one
 * AwBrowserContext instance, so at this point the class mostly exists for conceptual clarity.
 */
@JNINamespace("android_webview")
@Lifetime.Profile
public class AwBrowserContext implements BrowserContextHandle {

    private static final String BASE_PREFERENCES = "WebViewProfilePrefs";

    /**
     * Cache storing already-initialized Play providers for the Media Integrity Blink renderer
     * extension. This cache speeds up calls for new providers from a similar context.
     *
     * <p>Cached entries will remain cached across page loads. The cache is Profile-specific to
     * avoid sharing values between profiles.
     *
     * <p>The cache size is estimated from the {@code Android.WebView.OriginsVisited} histogram,
     * looking at the 1-day aggregation of a representative app where users browse multiple domains.
     * The P95 for the metric over 1 day is 15.
     *
     * @see MediaIntegrityProviderKey
     */
    private final LruCache<MediaIntegrityProviderKey, MediaIntegrityProvider>
            mMediaIntegrityProviderCache =
                    new LruCache<>(10) {

                        private int mEvictionCounter;

                        @Override
                        protected void entryRemoved(
                                boolean evicted,
                                MediaIntegrityProviderKey key,
                                MediaIntegrityProvider oldValue,
                                MediaIntegrityProvider newValue) {
                            // Log evictions due to lack of space.
                            if (evicted) {
                                RecordHistogram.recordCount100Histogram(
                                        "Android.WebView.MediaIntegrity"
                                                + ".TokenProviderCacheEvictionsCumulativeV2",
                                        ++mEvictionCounter);
                            }
                        }
                    };

    private AwGeolocationPermissions mGeolocationPermissions;
    private AwServiceWorkerController mServiceWorkerController;
    private AwQuotaManagerBridge mQuotaManagerBridge;

    @JniType("::android_webview::AwBrowserContext")
    public interface NativeAwBrowserContext extends JniTypeToken {}

    // Null after native destruction or in tests.
    private @Nullable JniRawPtr<NativeAwBrowserContext> mNativeAwBrowserContext;

    @NonNull private final String mName;
    @NonNull private final String mRelativePath;
    @NonNull private final AwCookieManager mCookieManager;
    @NonNull private final AwHttpCacheManager mHttpCacheManager;
    private final boolean mIsDefault;
    @NonNull private final SharedPreferences mSharedPreferences;

    private final AwPrefetchManager mPrefetchManager;
    private final AwPreconnector mPreconnector;
    @NonNull private final AwHeaderInterceptorStore mHeaderInterceptorStore;

    /**
     * Cache key for MediaIntegrityProviders. Ensures that values are keyed by
     *
     * <ul>
     *   <li>top frame origin
     *   <li>source frame origin
     *   <li>Api status
     *   <li>cloud project number
     * </ul>
     */
    public static final class MediaIntegrityProviderKey {

        private final Origin mTopFrameOrigin;
        private final Origin mSourceOrigin;
        @MediaIntegrityApiStatus private final int mRequestMode;
        private final long mCloudProjectNumber;

        public MediaIntegrityProviderKey(
                Origin topFrameOrigin,
                Origin sourceOrigin,
                @MediaIntegrityApiStatus int requestMode,
                long cloudProjectNumber) {
            mTopFrameOrigin = topFrameOrigin;
            mSourceOrigin = sourceOrigin;
            mRequestMode = requestMode;
            mCloudProjectNumber = cloudProjectNumber;
        }

        @Override
        public int hashCode() {
            return Objects.hash(mTopFrameOrigin, mSourceOrigin, mRequestMode, mCloudProjectNumber);
        }

        @Override
        public boolean equals(@Nullable Object obj) {
            if (!(obj instanceof MediaIntegrityProviderKey other)) {
                return false;
            }
            return Objects.equals(this.mTopFrameOrigin, other.mTopFrameOrigin)
                    && Objects.equals(this.mSourceOrigin, other.mSourceOrigin)
                    && this.mRequestMode == other.mRequestMode
                    && this.mCloudProjectNumber == other.mCloudProjectNumber;
        }
    }

    public AwBrowserContext(@Nullable JniRawPtr<NativeAwBrowserContext> nativeAwBrowserContext) {
        this(
                nativeAwBrowserContext,
                AwBrowserContextJni.get().getDefaultContextName(),
                AwBrowserContextJni.get().getDefaultContextRelativePath(),
                AwCookieManager.getDefaultCookieManager(),
                new AwHttpCacheManager(0),
                new AwPrefetchManager(null),
                new AwPreconnector(0),
                true);
    }

    public AwBrowserContext(
            @Nullable JniRawPtr<NativeAwBrowserContext> nativeAwBrowserContext,
            @NonNull String name,
            @NonNull String relativePath,
            @NonNull AwCookieManager cookieManager,
            @NonNull AwHttpCacheManager httpCacheManager,
            @NonNull AwPrefetchManager prefetchManager,
            @NonNull AwPreconnector preconnector,
            boolean isDefault) {
        mNativeAwBrowserContext = nativeAwBrowserContext;
        mName = name;
        mRelativePath = relativePath;
        mCookieManager = cookieManager;
        mHttpCacheManager = httpCacheManager;
        mPrefetchManager = prefetchManager;
        mPreconnector = preconnector;
        mHeaderInterceptorStore =
                new AwHeaderInterceptorStore(this::supplyNativeHeaderInterceptorStore);
        mIsDefault = isDefault;

        try (StrictModeContext ignored = StrictModeContext.allowDiskWrites()) {
            // Prefs dir will be created if it doesn't exist, so must allow writes.
            mSharedPreferences = createSharedPrefs(relativePath);
        }

        // Register MemoryPressureMonitor callbacks and make sure it polls only if there is at
        // least one WebView around.
        MemoryPressureMonitor.INSTANCE.registerComponentCallbacks();
        AwContentsLifecycleNotifier.getInstance()
                .addObserver(
                        new AwContentsLifecycleNotifier.Observer() {
                            @Override
                            public void onFirstWebViewCreated() {
                                MemoryPressureMonitor.INSTANCE.enablePolling();
                            }

                            @Override
                            public void onLastWebViewDestroyed() {
                                MemoryPressureMonitor.INSTANCE.disablePolling();
                            }

                            @Override
                            public void onAppStateChanged(@AppState int appState) {}
                        });
    }

    @CalledByNative
    private void onNativeDestroyed() {
        if (mNativeAwBrowserContext != null) {
            mNativeAwBrowserContext.release();
            mNativeAwBrowserContext = null;
        }
    }

    @NonNull
    public String getName() {
        return mName;
    }

    @NonNull
    public String getRelativePathForTesting() {
        return mRelativePath;
    }

    @NonNull
    public String getSharedPrefsNameForTesting() {
        return getSharedPrefsFilename(mRelativePath);
    }

    @NonNull
    private static String getSharedPrefsFilename(@NonNull final String relativePath) {
        final String dataDirSuffix = AwBrowserProcess.getProcessDataDirSuffix();
        if (dataDirSuffix == null || dataDirSuffix.isEmpty()) {
            return BASE_PREFERENCES + relativePath;
        } else {
            return BASE_PREFERENCES + relativePath + "_" + dataDirSuffix;
        }
    }

    public static String getDefaultContextName() {
        return AwBrowserContextJni.get().getDefaultContextName();
    }

    public AwCookieManager getCookieManager() {
        return mCookieManager;
    }

    public AwGeolocationPermissions getGeolocationPermissions() {
        if (mGeolocationPermissions == null) {
            mGeolocationPermissions = new AwGeolocationPermissions(mSharedPreferences);
        }
        return mGeolocationPermissions;
    }

    public AwServiceWorkerController getServiceWorkerController() {
        if (mServiceWorkerController == null) {
            mServiceWorkerController =
                    new AwServiceWorkerController(ContextUtils.getApplicationContext(), this);
        }
        return mServiceWorkerController;
    }

    public AwQuotaManagerBridge getQuotaManagerBridge() {
        if (mQuotaManagerBridge == null) {
            mQuotaManagerBridge =
                    new AwQuotaManagerBridge(
                            AwBrowserContextJni.get()
                                    .getQuotaManagerBridge(mNativeAwBrowserContext));
        }
        return mQuotaManagerBridge;
    }

    @Nullable
    public MediaIntegrityProvider getCachedMediaIntegrityProvider(
            @NonNull MediaIntegrityProviderKey key) {
        return mMediaIntegrityProviderCache.get(key);
    }

    public void putMediaIntegrityProviderInCache(
            @NonNull MediaIntegrityProviderKey key, @NonNull MediaIntegrityProvider provider) {
        mMediaIntegrityProviderCache.put(key, provider);
    }

    /**
     * Remove an invalid AWMI token provider from the provider cache.
     *
     * @param key The key of the cache entry to invalidate.
     * @param provider The value of the cache entry to invalidate. The cache entry will only be
     *     removed if the current provider for the given key matches this provider.
     */
    public void invalidateCachedMediaIntegrityProvider(
            @NonNull MediaIntegrityProviderKey key, @NonNull MediaIntegrityProvider provider) {
        final MediaIntegrityProvider current = mMediaIntegrityProviderCache.get(key);
        if (current == provider) {
            mMediaIntegrityProviderCache.remove(key);
        }
    }

    @NonNull
    public AwPrefetchManager getPrefetchManager() {
        return mPrefetchManager;
    }

    @NonNull
    public AwHttpCacheManager getHttpCacheManager() {
        return mHttpCacheManager;
    }

    @NonNull
    public AwPreconnector getPreconnector() {
        return mPreconnector;
    }

    @NonNull
    public AwHeaderInterceptorStore getHeaderInterceptorStore() {
        return mHeaderInterceptorStore;
    }

    private @Nullable JniRawPtr<AwHeaderInterceptorStore.Native>
            supplyNativeHeaderInterceptorStore() {
        return mNativeAwBrowserContext == null
                ? null
                : AwBrowserContextJni.get()
                        .getHeaderInterceptorStoreFromJava(mNativeAwBrowserContext);
    }

    public void setOriginMatchedHeader(
            @NonNull String headerName, @NonNull String headerValue, @NonNull Set<String> rules) {
        ThreadUtils.assertOnUiThread();
        if (headerName.isBlank()) {
            throw new IllegalArgumentException("Blank HTTP header names are not allowed.");
        }
        if (!isValidHttpHeaderName(headerName)) {
            throw new IllegalArgumentException("Invalid HTTP header name: " + headerName);
        }
        if (!isValidHttpHeaderValue(headerValue)) {
            throw new IllegalArgumentException("Invalid HTTP header value: " + headerValue);
        }

        List<String> rejected =
                AwBrowserContextJni.get()
                        .setOriginMatchedHeader(
                                mNativeAwBrowserContext, headerName, headerValue, rules);

        if (!rejected.isEmpty()) {
            throw new IllegalArgumentException(
                    "Invalid origin patterns: " + String.join("; ", rejected));
        }
    }

    public void addOriginMatchedHeader(
            @NonNull String headerName, @NonNull String headerValue, @NonNull Set<String> rules) {
        ThreadUtils.assertOnUiThread();
        if (headerName.isBlank()) {
            throw new IllegalArgumentException("Blank HTTP header names are not allowed.");
        }
        if (!isValidHttpHeaderName(headerName)) {
            throw new IllegalArgumentException("Invalid HTTP header name: " + headerName);
        }
        if (!isValidHttpHeaderValue(headerValue)) {
            throw new IllegalArgumentException("Invalid HTTP header value: " + headerValue);
        }

        List<String> rejected =
                AwBrowserContextJni.get()
                        .addOriginMatchedHeader(
                                mNativeAwBrowserContext, headerName, headerValue, rules);

        if (!rejected.isEmpty()) {
            throw new IllegalArgumentException(
                    "Invalid origin patterns: " + String.join("; ", rejected));
        }
    }

    public List<AwOriginMatchedHeader> findOriginMatchedHeaders(
            @Nullable String name, @Nullable String value) {
        if (value != null && name == null) {
            throw new IllegalArgumentException("Name must be provided if value is provided");
        }
        return AwBrowserContextJni.get()
                .findOriginMatchedHeaders(mNativeAwBrowserContext, name, value);
    }

    public boolean hasOriginMatchedHeader(@NonNull String headerName) {
        ThreadUtils.assertOnUiThread();
        return AwBrowserContextJni.get()
                .hasOriginMatchedHeader(mNativeAwBrowserContext, headerName);
    }

    public void clearOriginMatchedHeader(@NonNull String headerName, @Nullable String headerValue) {
        ThreadUtils.assertOnUiThread();
        AwBrowserContextJni.get()
                .clearOriginMatchedHeader(mNativeAwBrowserContext, headerName, headerValue);
    }

    public void clearAllOriginMatchedHeaders() {
        ThreadUtils.assertOnUiThread();
        AwBrowserContextJni.get().clearAllOriginMatchedHeaders(mNativeAwBrowserContext);
    }

    public void pauseTimers() {
        ContentViewStatics.setWebKitSharedTimersSuspended(true);
    }

    /**
     * @see android.webkit.WebView#resumeTimers()
     */
    public void resumeTimers() {
        ContentViewStatics.setWebKitSharedTimersSuspended(false);
    }

    @Override
    public long getNativeBrowserContextPointer() {
        if (mNativeAwBrowserContext == null) {
            return 0;
        }
        return AwBrowserContextJni.get().getNativeBrowserContextPointer(mNativeAwBrowserContext);
    }

    public boolean isDefaultAwBrowserContext() {
        return mIsDefault;
    }

    private static AwBrowserContext sInstance;

    public static AwBrowserContext getDefault() {
        if (sInstance == null) {
            try (var ignored =
                    LifetimeAssert.scopedDisable(
                            "AwBrowserContext lives until profile/process destruction, which does"
                                    + " not happen between batched tests.")) {
                sInstance = AwBrowserContextJni.get().getDefaultJava();
            }
        }
        return sInstance;
    }

    public void clearPersistentOriginTrialStorageForTesting() {
        AwBrowserContextJni.get()
                .clearPersistentOriginTrialStorageForTesting(mNativeAwBrowserContext);
    }

    public void setServiceWorkerIoThreadClient(AwContentsIoThreadClient ioThreadClient) {
        AwBrowserContextJni.get()
                .setServiceWorkerIoThreadClient(mNativeAwBrowserContext, ioThreadClient);
    }

    @UiThread
    public void setMaxPrerenders(int maxPrerenders) {
        AwBrowserContextJni.get()
                .setAllowedPrerenderingCount(mNativeAwBrowserContext, maxPrerenders);
    }

    @UiThread
    public void clearMaxPrerenders() {
        AwBrowserContextJni.get().clearAllowedPrerenderingCount(mNativeAwBrowserContext);
    }

    @UiThread
    public int getAllowedPrerenderingCount() {
        return AwBrowserContextJni.get().allowedPrerenderingCount(mNativeAwBrowserContext);
    }

    @UiThread
    public void warmUpSpareRenderer() {
        AwBrowserContextJni.get().warmUpSpareRenderer(mNativeAwBrowserContext);
    }

    private static SharedPreferences createSharedPrefs(String relativePath) {
        return ContextUtils.getApplicationContext()
                .getSharedPreferences(getSharedPrefsFilename(relativePath), Context.MODE_PRIVATE);
    }

    @CalledByNative
    public static AwBrowserContext create(
            JniRawPtr<NativeAwBrowserContext> nativeAwBrowserContext,
            @JniType("std::string") String name,
            @JniType("std::string") String relativePath,
            AwCookieManager cookieManager,
            AwHttpCacheManager httpCacheManager,
            AwPrefetchManager prefetchManager,
            AwPreconnector preconnector,
            boolean isDefault) {
        return new AwBrowserContext(
                nativeAwBrowserContext,
                name,
                relativePath,
                cookieManager,
                httpCacheManager,
                prefetchManager,
                preconnector,
                isDefault);
    }

    @CalledByNative
    public static void deleteSharedPreferences(@JniType("std::string") String relativePath) {
        try (StrictModeContext ignored = StrictModeContext.allowDiskWrites()) {
            final String sharedPrefsFilename = getSharedPrefsFilename(relativePath);
            SharedPreferences.Editor prefsEditor = createSharedPrefs(sharedPrefsFilename).edit();
            prefsEditor.clear().apply();
        }
    }

    @CalledByNative
    private boolean shouldBlockServiceWorkerNetworkLoads() {
        // Without a controller, no ServiceWorkerWebSettings apply, as for other loads.
        return mServiceWorkerController != null
                && mServiceWorkerController.getAwServiceWorkerSettings().getBlockNetworkLoads();
    }

    @CalledByNative
    private int getGeolocationPermission(@JniType("std::string") String origin) {
        // This will trigger a disk read if the geolocation permissions have not been read before.
        // See https://crbug.com/450091066.
        try (StrictModeContext ignored = StrictModeContext.allowDiskReads()) {
            AwGeolocationPermissions permissions = getGeolocationPermissions();
            if (!permissions.hasOrigin(origin)) {
                return PermissionStatus.ASK;
            }
            return permissions.isOriginAllowed(origin)
                    ? PermissionStatus.GRANTED
                    : PermissionStatus.DENIED;
        }
    }

    /*package*/ static boolean isValidHttpHeaderValue(@NonNull String headerValue) {
        return org.chromium.android_webview.AwBrowserContextJni.get()
                .isValidHttpHeaderValue(headerValue);
    }

    /*package*/ static boolean isValidHttpHeaderName(@NonNull String headerName) {
        return org.chromium.android_webview.AwBrowserContextJni.get()
                .isValidHttpHeaderName(headerName);
    }

    public void addQuicHints(ParsedQuicHints parsedHints) {
        AwBrowserContextJni.get()
                .addQuicHints(
                        mNativeAwBrowserContext,
                        parsedHints.exactOrigins,
                        parsedHints.wildcardSuffixes,
                        parsedHints.tryQuicByDefault);
    }

    public void setCrossOriginIsolatedAllowList(@NonNull Set<String> originPatterns) {
        List<String> mismatched =
                AwBrowserContextJni.get()
                        .setCrossOriginIsolatedAllowList(mNativeAwBrowserContext, originPatterns);
        if (!mismatched.isEmpty()) {
            throw new IllegalArgumentException(
                    "Invalid origin(s): " + String.join(" ", mismatched));
        }
    }

    public @NonNull Set<String> getCrossOriginIsolatedAllowList() {
        return Set.copyOf(
                AwBrowserContextJni.get().getCrossOriginIsolatedAllowList(mNativeAwBrowserContext));
    }

    @UiThread
    public void configureSiteIsolationPolicy(
            boolean enablePartialSiteIsolation, @NonNull Set<String> isolatedSites) {
        ThreadUtils.assertOnUiThread();
        Objects.requireNonNull(isolatedSites);
        if (enablePartialSiteIsolation) {
            // TODO(crbug.com/580955938): Plumb enablePartialSiteIsolation to
            // BrowserContext::EnableSiteIsolation once //content changes land.
            throw new UnsupportedOperationException(
                    "Partial site isolation is not yet implemented.");
        }
        if (!canConfigureSiteIsolationPolicy()) {
            throw new IllegalStateException(
                    "Cannot configure site isolation policy for this profile anymore.");
        }
        List<String> invalidSites =
                AwBrowserContextJni.get()
                        .configureSiteIsolationPolicy(
                                mNativeAwBrowserContext, enablePartialSiteIsolation, isolatedSites);
        if (!invalidSites.isEmpty()) {
            Collections.sort(invalidSites);
            throw new IllegalArgumentException(
                    "Invalid site(s): " + String.join(", ", invalidSites));
        }
    }

    @UiThread
    public boolean canConfigureSiteIsolationPolicy() {
        ThreadUtils.assertOnUiThread();
        return AwBrowserContextJni.get().canConfigureSiteIsolationPolicy(mNativeAwBrowserContext);
    }

    @NativeMethods
    interface Natives {
        AwBrowserContext getDefaultJava();

        @JniType("std::string")
        String getDefaultContextName();

        @JniType("std::string")
        String getDefaultContextRelativePath();

        long getNativeBrowserContextPointer(JniPtr<NativeAwBrowserContext> self);

        long getQuotaManagerBridge(JniPtr<NativeAwBrowserContext> self);

        void clearPersistentOriginTrialStorageForTesting(JniPtr<NativeAwBrowserContext> self);

        void setServiceWorkerIoThreadClient(
                JniPtr<NativeAwBrowserContext> self, AwContentsIoThreadClient ioThreadClient);

        void setAllowedPrerenderingCount(JniPtr<NativeAwBrowserContext> self, int maxPrerenders);

        void clearAllowedPrerenderingCount(JniPtr<NativeAwBrowserContext> self);

        int allowedPrerenderingCount(JniPtr<NativeAwBrowserContext> self);

        @JniType("std::vector<std::string>")
        List<String> setOriginMatchedHeader(
                JniPtr<NativeAwBrowserContext> self,
                @JniType("std::string") @NonNull String headerName,
                @JniType("std::string") @NonNull String headerValue,
                @JniType("std::vector<std::string>") @NonNull Set<String> rules);

        @JniType("std::vector<std::string>")
        List<String> addOriginMatchedHeader(
                JniPtr<NativeAwBrowserContext> self,
                @JniType("std::string") @NonNull String headerName,
                @JniType("std::string") @NonNull String headerValue,
                @JniType("std::vector<std::string>") @NonNull Set<String> rules);

        boolean hasOriginMatchedHeader(
                JniPtr<NativeAwBrowserContext> self,
                @JniType("std::string") @NonNull String headerName);

        @JniType("std::vector<scoped_refptr<android_webview::AwOriginMatchedHeader>>")
        List<AwOriginMatchedHeader> findOriginMatchedHeaders(
                JniPtr<NativeAwBrowserContext> self,
                @Nullable @JniType("std::optional<std::string>") String name,
                @Nullable @JniType("std::optional<std::string>") String value);

        void clearOriginMatchedHeader(
                JniPtr<NativeAwBrowserContext> self,
                @JniType("std::string") String headerName,
                @Nullable @JniType("std::optional<std::string>") String headerValue);

        void clearAllOriginMatchedHeaders(JniPtr<NativeAwBrowserContext> self);

        void warmUpSpareRenderer(JniPtr<NativeAwBrowserContext> self);

        boolean isValidHttpHeaderName(@JniType("std::string") String headerName);

        boolean isValidHttpHeaderValue(@JniType("std::string") String headerValue);

        void addQuicHints(
                JniPtr<NativeAwBrowserContext> self,
                @JniType("std::vector<GURL>") GURL[] origins,
                @JniType("std::vector<std::string>") String[] wildcardSuffixes,
                boolean tryQuicByDefault);

        @JniType("std::vector<std::string>")
        List<String> setCrossOriginIsolatedAllowList(
                JniPtr<NativeAwBrowserContext> self,
                @JniType("std::vector<std::string>") @NonNull Set<String> originPatterns);

        @JniType("std::vector<std::string>")
        List<String> getCrossOriginIsolatedAllowList(JniPtr<NativeAwBrowserContext> self);

        @JniType("std::vector<std::string>")
        List<String> configureSiteIsolationPolicy(
                JniPtr<NativeAwBrowserContext> self,
                boolean enablePartialSiteIsolation,
                @JniType("std::vector<std::string>") @NonNull Set<String> isolatedSites);

        boolean canConfigureSiteIsolationPolicy(JniPtr<NativeAwBrowserContext> self);

        JniRawPtr<AwHeaderInterceptorStore.Native> getHeaderInterceptorStoreFromJava(
                JniPtr<NativeAwBrowserContext> self);
    }
}
