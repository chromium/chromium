// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview;

import static java.lang.annotation.ElementType.TYPE_USE;

import android.annotation.SuppressLint;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Handler;
import android.os.Message;
import android.webkit.WebSettings;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.NativeMethods;

import org.chromium.android_webview.client_hints.AwUserAgentMetadata;
import org.chromium.android_webview.common.AwFeatureMap;
import org.chromium.android_webview.common.AwFeatures;
import org.chromium.android_webview.common.AwSwitches;
import org.chromium.android_webview.common.Lifetime;
import org.chromium.android_webview.common.MediaIntegrityApiStatus;
import org.chromium.android_webview.metrics.BackForwardCacheNotRestoredReason;
import org.chromium.android_webview.safe_browsing.AwSafeBrowsingConfigHelper;
import org.chromium.android_webview.settings.ForceDarkBehavior;
import org.chromium.android_webview.settings.ForceDarkMode;
import org.chromium.android_webview.settings.SpeculativeLoadingAllowedFlags;
import org.chromium.base.CommandLine;
import org.chromium.base.ContextUtils;
import org.chromium.base.Log;
import org.chromium.base.ThreadUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.embedder_support.util.PasswordEchoSettingState;
import org.chromium.components.webauthn.WebauthnMode;
import org.chromium.components.webauthn.WebauthnModeProvider;
import org.chromium.content_public.browser.WebContents;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.annotation.Target;
import java.util.Map;

/**
 * Stores Android WebView specific settings that does not need to be synced to WebKit.
 *
 * <p>Methods in this class can be called from any thread, including threads created by the client
 * of WebView.
 *
 * <p>Flushing the BFCache is required if a settings property is changed.
 */
@Lifetime.WebView
@JNINamespace("android_webview")
public class AwSettings {
    private static final String TAG = "AwSettings";
    private static final boolean TRACE = false;

    /** See {@link android.webkit.WebSettings}. */
    @Retention(RetentionPolicy.SOURCE)
    @IntDef({
        LAYOUT_ALGORITHM_NORMAL,
        /* See {@link android.webkit.WebSettings}. */
        LAYOUT_ALGORITHM_SINGLE_COLUMN,
        /* See {@link android.webkit.WebSettings}. */
        LAYOUT_ALGORITHM_NARROW_COLUMNS,
        LAYOUT_ALGORITHM_TEXT_AUTOSIZING
    })
    public @interface LayoutAlgorithm {}

    public static final int LAYOUT_ALGORITHM_NORMAL = 0;

    /** See {@link android.webkit.WebSettings}. */
    public static final int LAYOUT_ALGORITHM_SINGLE_COLUMN = 1;

    /** See {@link android.webkit.WebSettings}. */
    public static final int LAYOUT_ALGORITHM_NARROW_COLUMNS = 2;

    public static final int LAYOUT_ALGORITHM_TEXT_AUTOSIZING = 3;
    private static final int LAYOUT_ALGORITHM_COUNT = 4;

    public static final int FORCE_DARK_OFF = ForceDarkMode.FORCE_DARK_OFF;
    public static final int FORCE_DARK_AUTO = ForceDarkMode.FORCE_DARK_AUTO;
    public static final int FORCE_DARK_ON = ForceDarkMode.FORCE_DARK_ON;
    public static final int FORCE_DARK_MODES_COUNT = 3;

    @ForceDarkMode private int mForceDarkMode = ForceDarkMode.FORCE_DARK_AUTO;

    private boolean mAlgorithmicDarkeningAllowed;

    public static final int FORCE_DARK_ONLY = ForceDarkBehavior.FORCE_DARK_ONLY;
    public static final int MEDIA_QUERY_ONLY = ForceDarkBehavior.MEDIA_QUERY_ONLY;
    // This option requires RuntimeEnabledFeatures::MetaColorSchemeEnabled()
    public static final int PREFER_MEDIA_QUERY_OVER_FORCE_DARK =
            ForceDarkBehavior.PREFER_MEDIA_QUERY_OVER_FORCE_DARK;
    public static final int FORCE_DARK_STRATEGY_COUNT = 3;

    @ForceDarkBehavior
    private int mForceDarkBehavior = ForceDarkBehavior.PREFER_MEDIA_QUERY_OVER_FORCE_DARK;

    /**
     * Do not change these constants. Apps rely on them for compatibility across WebView versions.
     */

    // LINT.IfChange(AwSettingsHyperlinkContextMenuItems)
    @IntDef(
            flag = true,
            value = {
                HyperlinkContextMenuItems.DISABLED,
                HyperlinkContextMenuItems.COPY_LINK_ADDRESS,
                HyperlinkContextMenuItems.COPY_LINK_TEXT,
                HyperlinkContextMenuItems.OPEN_LINK
            })
    @Retention(RetentionPolicy.SOURCE)
    @Target(TYPE_USE)
    public @interface HyperlinkContextMenuItems {
        int DISABLED = 0;
        int COPY_LINK_ADDRESS = 1; // 2^0
        int COPY_LINK_TEXT = 1 << 1; // 2^1
        int OPEN_LINK = 1 << 2; // 2^2
    }

    // LINT.ThenChange(/android_webview/support_library/boundary_interfaces/src/org/chromium/support_lib_boundary/WebSettingsBoundaryInterface.java:BoundaryHyperlinkContextMenuItems)

    private @HyperlinkContextMenuItems int mHyperlinkContextMenuItems =
            HyperlinkContextMenuItems.DISABLED;

    private final AwContents mAwContents;
    private WebContents mWebContents;

    // This class must be created on the UI thread. Afterwards, it can be
    // used from any thread. Internally, the class uses a message queue
    // to call native code on the UI thread only.

    // Values passed in on construction.
    private final boolean mHasInternetPermission;

    private ZoomSupportChangeListener mZoomChangeListener;
    private double mDipScale = 1.0;

    // Lock to protect all settings.
    private final Object mAwSettingsLock = new Object();

    @LayoutAlgorithm private int mLayoutAlgorithm = LAYOUT_ALGORITHM_NARROW_COLUMNS;
    private int mTextSizePercent = 100;
    private boolean mTextZoomSetByEmbedder;
    private String mStandardFontFamily = "sans-serif";
    private String mFixedFontFamily = "monospace";
    private String mSansSerifFontFamily = "sans-serif";
    private String mSerifFontFamily = "serif";
    private String mCursiveFontFamily = "cursive";
    private String mFantasyFontFamily = "fantasy";
    private String mDefaultTextEncoding = "UTF-8";
    private String mUserAgent;
    private AwUserAgentMetadata mAwUserAgentMetadata;
    private boolean mHasUserAgentMetadataOverrides;
    private int mMinimumFontSize = 8;
    private int mMinimumLogicalFontSize = 8;
    private int mDefaultFontSize = 16;
    private int mDefaultFixedFontSize = 13;
    private boolean mLoadsImagesAutomatically = true;
    private boolean mImagesEnabled = true;
    private boolean mJavaScriptEnabled;
    private boolean mAllowUniversalAccessFromFileUrls;
    private boolean mAllowFileAccessFromFileUrls;
    private boolean mJavaScriptCanOpenWindowsAutomatically;
    private boolean mSupportMultipleWindows;
    private boolean mDomStorageEnabled;
    private boolean mUseWideViewport;
    private boolean mZeroLayoutHeightDisablesViewportQuirk;
    private boolean mForceZeroLayoutHeight;
    private boolean mLoadWithOverviewMode;
    private boolean mMediaPlaybackRequiresUserGesture = true;
    private String mDefaultVideoPosterUrl;
    private float mInitialPageScalePercent;
    private boolean mSpatialNavigationEnabled; // Default depends on device features.
    private boolean mDownloadFaviconsEnabled = true;
    private boolean mEnableSupportedHardwareAcceleratedFeatures;
    private boolean mClearBfCacheOnHardwareAcceleration = true;
    private boolean mWebGraphicsEnabled = true;
    private int mMixedContentMode = WebSettings.MIXED_CONTENT_NEVER_ALLOW;

    @SpeculativeLoadingAllowedFlags
    private int mSpeculativeLoadingAllowedFlags =
            SpeculativeLoadingAllowedFlags.SPECULATIVE_LOADING_DISABLED;

    private boolean mHasCalledSetSpeculativeLoadingAllowedBefore;

    // Enabling this setting or the kWebViewBackForwardCache feature will enable BFCache
    // in WebView.
    private boolean mBackForwardCacheEnabled;
    private boolean mHasCalledSetBackForwardCacheEnabledBefore;

    private long mBackForwardCacheTimeoutInSeconds;
    private int mBackForwardCacheMaxPagesInCache;
    private boolean mBackForwardCacheKeepForwardEntries = true;

    private boolean mCssHexAlphaColorEnabled;
    private boolean mScrollTopLeftInteropEnabled;
    private boolean mWillSuppressErrorPage;

    private boolean mOffscreenPreRaster;
    private int mDisabledMenuItems = WebSettings.MENU_ITEM_NONE;

    // Although this bit is stored on AwSettings it is actually controlled via the CookieManager.
    private boolean mAcceptThirdPartyCookies;

    // if null, default to AwSafeBrowsingConfigHelper.getSafeBrowsingEnabledByManifest()
    private Boolean mSafeBrowsingEnabled;

    private final boolean mSupportLegacyQuirks;
    private final boolean mAllowEmptyDocumentPersistence;
    private final boolean mAllowGeolocationOnInsecureOrigins;
    private final boolean mDoNotUpdateSelectionOnMutatingSelectionRange;

    private boolean mPasswordEchoEnabledPhysical;
    private boolean mPasswordEchoEnabledTouch;

    // Not accessed by the native side.
    private boolean mBlockSpecialFileUrls;
    private boolean mBlockNetworkLoads; // Default depends on permission of embedding APK.
    private boolean mAllowContentUrlAccess;
    private boolean mAllowFileUrlAccess;
    private int mCacheMode = WebSettings.LOAD_DEFAULT;
    private boolean mShouldFocusFirstNode = true;
    private boolean mGeolocationEnabled = true;
    private boolean mFullscreenSupported;
    // WebSurface does not yet support fullscreen so when it is bound, we will explicitly prevent
    // fullscreen from being entered.
    // Our logic assumes that if a developer has implemented the fullscreen methods in our
    // client, we should enable fullscreen mode.
    // We are implementing these methods in AndroidX to mark them as deprecated so we need
    // to force disable fullscreen here.
    private boolean mForceFullscreenUnsupported;
    private boolean mSupportZoom = true;
    private boolean mBuiltInZoomControls;
    private boolean mDisplayZoomControls = true;
    private boolean mPaymentRequestEnabled;
    private boolean mHasEnrolledInstrumentEnabled = true;
    private final AwMediaIntegrityApiStatusConfig mIntegrityApiStatusConfig;
    private boolean mIncludeCookiesOnIntercept;
    private boolean mWebSearchHandledByApp;

    private @WebauthnMode int mWebauthnMode = WebauthnMode.NONE;

    // Cache default user agent string obtained through JNI, since it will not change during the
    // process lifetime. This saves a JNI call when creating new AwSettings objects after the first
    // one in the process, and when client code asks for the default UA.
    static class LazyDefaultUserAgent {
        // Lazy Holder pattern
        private static final String sInstance = AwSettingsJni.get().getDefaultUserAgent();
    }

    // Cache default user agent metadata obtained through JNI.
    static class LazyDefaultUserAgentMetadata {
        // Lazy Holder pattern
        private static final AwUserAgentMetadata sInstance =
                AwSettingsJni.get().getDefaultUserAgentMetadata();
    }

    @JniType("::android_webview::AwSettings")
    interface NativeAwSettings extends JniTypeToken {}

    // The native side of this object. It's lifetime is bounded by the WebContent it is attached to.
    private @Nullable JniRawPtr<NativeAwSettings> mNativeAwSettings;

    // Custom handler that queues messages to call native code on the UI thread.
    private final EventHandler mEventHandler;

    private static final int MINIMUM_FONT_SIZE = 1;
    private static final int MAXIMUM_FONT_SIZE = 72;

    // Class to handle messages to be processed on the UI thread.
    private class EventHandler {
        // Message id for running a Runnable with mAwSettingsLock held.
        private static final int RUN_RUNNABLE_BLOCKING = 0;
        // Actual UI thread handler
        private Handler mHandler;
        // Synchronization flag.
        private boolean mSynchronizationPending;

        EventHandler() {}

        @SuppressLint("HandlerLeak")
        void bindUiThread() {
            if (mHandler != null) return;
            mHandler =
                    new Handler(ThreadUtils.getUiThreadLooper()) {
                        @Override
                        public void handleMessage(Message msg) {
                            switch (msg.what) {
                                case RUN_RUNNABLE_BLOCKING:
                                    synchronized (mAwSettingsLock) {
                                        if (mNativeAwSettings != null) {
                                            ((Runnable) msg.obj).run();
                                        }
                                        mSynchronizationPending = false;
                                        mAwSettingsLock.notifyAll();
                                    }
                                    break;
                            }
                        }
                    };
        }

        void runOnUiThreadBlockingAndLocked(Runnable r) {
            assert Thread.holdsLock(mAwSettingsLock);
            if (mHandler == null) return;
            if (ThreadUtils.runningOnUiThread()) {
                r.run();
            } else {
                assert !mSynchronizationPending;
                mSynchronizationPending = true;
                mHandler.sendMessage(Message.obtain(null, RUN_RUNNABLE_BLOCKING, r));
                try {
                    while (mSynchronizationPending) {
                        mAwSettingsLock.wait();
                    }
                } catch (InterruptedException e) {
                    Log.e(TAG, "Interrupted waiting a Runnable to complete", e);
                    mSynchronizationPending = false;
                }
            }
        }

        void maybePostOnUiThread(Runnable r) {
            if (mHandler != null) {
                mHandler.post(r);
            }
        }

        void updateWebkitPreferencesLocked() {
            runOnUiThreadBlockingAndLocked(
                    AwSettings.this::updateWebkitPreferencesOnUiThreadLocked);
        }

        void updateWebkitPreferencesLocked(boolean flushBackForwardCache) {
            runOnUiThreadBlockingAndLocked(
                    () -> updateWebkitPreferencesOnUiThreadLocked(flushBackForwardCache));
        }

        void updateCookiePolicyLocked() {
            runOnUiThreadBlockingAndLocked(AwSettings.this::updateCookiePolicyOnUiThreadLocked);
        }

        void updateAllowFileAccessLocked() {
            runOnUiThreadBlockingAndLocked(AwSettings.this::updateAllowFileAccessOnUiThreadLocked);
        }

        void updateSpeculativeLoadingAllowedLocked() {
            runOnUiThreadBlockingAndLocked(
                    AwSettings.this::updateSpeculativeLoadingAllowedOnUiThreadLocked);
        }

        void updateDownloadFaviconsEnabledLocked() {
            runOnUiThreadBlockingAndLocked(
                    AwSettings.this::updateDownloadFaviconsEnabledOnUiThreadLocked);
        }

        void updateBackForwardCacheEnabled() {
            runOnUiThreadBlockingAndLocked(
                    AwSettings.this::updateBackForwardCacheEnabledOnUiThreadLocked);
        }

        void updateBackForwardCacheSettingsTimeout() {
            runOnUiThreadBlockingAndLocked(
                    AwSettings.this::updateBackForwardCacheSettingsTimeoutOnUiThreadLocked);
        }

        void updateBackForwardCacheSettingsMaxPagesInCache() {
            runOnUiThreadBlockingAndLocked(
                    AwSettings.this::updateBackForwardCacheSettingsMaxPagesInCacheOnUiThreadLocked);
        }

        void updateBackForwardCacheSettingsKeepForwardEntries() {
            runOnUiThreadBlockingAndLocked(
                    AwSettings.this
                            ::updateBackForwardCacheSettingsKeepForwardEntriesOnUiThreadLocked);
        }

        void updateGeolocationEnabled() {
            runOnUiThreadBlockingAndLocked(
                    AwSettings.this::updateGeolocationEnabledOnUiThreadLocked);
        }
    }

    interface ZoomSupportChangeListener {
        void onGestureZoomSupportChanged(
                boolean supportsDoubleTapZoom, boolean supportsMultiTouchZoom);
    }

    public AwSettings(
            AwContents awContents,
            boolean isAccessFromFileUrlsGrantedByDefault,
            boolean supportsLegacyQuirks,
            boolean allowEmptyDocumentPersistence,
            boolean allowGeolocationOnInsecureOrigins,
            boolean doNotUpdateSelectionOnMutatingSelectionRange) {
        mAwContents = awContents;
        boolean hasInternetPermission =
                mAwContents
                                .getProvidedContext()
                                .checkSelfPermission(android.Manifest.permission.INTERNET)
                        == PackageManager.PERMISSION_GRANTED;
        synchronized (mAwSettingsLock) {
            mHasInternetPermission = hasInternetPermission;
            mBlockNetworkLoads = !hasInternetPermission;
            mEventHandler = new EventHandler();
            if (isAccessFromFileUrlsGrantedByDefault) {
                mAllowUniversalAccessFromFileUrls = true;
                mAllowFileAccessFromFileUrls = true;
            }

            mUserAgent = LazyDefaultUserAgent.sInstance;
            mAwUserAgentMetadata = LazyDefaultUserAgentMetadata.sInstance.shallowCopy();

            // Best-guess a sensible initial value based on the features supported on the device.
            mSpatialNavigationEnabled =
                    !mAwContents
                            .getProvidedContext()
                            .getPackageManager()
                            .hasSystemFeature(PackageManager.FEATURE_TOUCHSCREEN);

            // Respect the system setting for password echoing.
            final PasswordEchoSettingState state = PasswordEchoSettingState.getInstance();
            mPasswordEchoEnabledPhysical = state.getPasswordEchoEnabledPhysical();
            mPasswordEchoEnabledTouch = state.getPasswordEchoEnabledTouch();

            // By default, scale the text size by the system font scale factor. Embedders
            // may override this by invoking setTextZoom().
            updateFontScaleLocked();

            mSupportLegacyQuirks = supportsLegacyQuirks;
            mAllowEmptyDocumentPersistence = allowEmptyDocumentPersistence;
            mAllowGeolocationOnInsecureOrigins = allowGeolocationOnInsecureOrigins;
            mDoNotUpdateSelectionOnMutatingSelectionRange =
                    doNotUpdateSelectionOnMutatingSelectionRange;

            // The application context we receive in the sdk runtime is a separate
            // context from the context that actual SDKs receive (and contains asset
            // file links). This means file urls will not work in this environment.
            // Explicitly block this to cause confusion in the case of accidentally
            // hitting assets in the application context.
            mBlockSpecialFileUrls = ContextUtils.isSdkSandboxProcess();

            mAllowFileUrlAccess =
                    CompatQuirks.isEnabled(CompatQuirks.Quirk.ALLOW_FILE_URL_ACCESS_BY_DEFAULT);
            mAllowContentUrlAccess =
                    CompatQuirks.isEnabled(CompatQuirks.Quirk.ALLOW_CONTENT_URL_ACCESS_BY_DEFAULT);
            mIntegrityApiStatusConfig = new AwMediaIntegrityApiStatusConfig();
            mSpeculativeLoadingAllowedFlags =
                    SpeculativeLoadingAllowedFlags.SPECULATIVE_LOADING_DISABLED;
            mHasCalledSetSpeculativeLoadingAllowedBefore = false;
            mBackForwardCacheEnabled = false;
            mHasCalledSetBackForwardCacheEnabledBefore = false;

            if (AwFeatureMap.isEnabled(AwFeatures.WEBVIEW_HYPERLINK_CONTEXT_MENU)) {
                mHyperlinkContextMenuItems =
                        HyperlinkContextMenuItems.COPY_LINK_ADDRESS
                                | HyperlinkContextMenuItems.COPY_LINK_TEXT
                                | HyperlinkContextMenuItems.OPEN_LINK;
            }

            if (AwFeatureMap.isEnabled(AwFeatures.WEBVIEW_FORCE_WEB_AUTHN)) {
                mWebauthnMode = WebauthnMode.APP;
            }
        }
        // Defer initializing the native side until a native WebContents instance is set.
    }

    /** Get the AwSettings for the WebView with the given WebContents */
    @Nullable
    public static AwSettings fromWebContents(WebContents webContents) {
        return AwSettingsJni.get().fromWebContents(webContents);
    }

    public void runUnderLock(Runnable runnable) {
        synchronized (mAwSettingsLock) {
            runnable.run();
        }
    }

    @CalledByNative
    private void nativeAwSettingsGone() {
        synchronized (mAwSettingsLock) {
            assert mNativeAwSettings != null;
            mAwContents.unregisterSafePointer(mNativeAwSettings);
            mNativeAwSettings.release();
            mNativeAwSettings = null;
        }
    }

    @CalledByNative
    private double getDipScaleLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mDipScale;
    }

    void setDipScale(double dipScale) {
        synchronized (mAwSettingsLock) {
            mDipScale = dipScale;
            // TODO(joth): This should also be synced over to native side, but right now
            // the setDipScale call is always followed by a setWebContents() which covers this.
        }
    }

    void setZoomListener(ZoomSupportChangeListener zoomChangeListener) {
        synchronized (mAwSettingsLock) {
            mZoomChangeListener = zoomChangeListener;
        }
    }

    private void flushBackForwardCacheOnUiThreadLocked() {
        synchronized (mAwSettingsLock) {
            WebContents contents = mWebContents;
            Boolean backForwardCacheEnabled = mBackForwardCacheEnabled;
            mEventHandler.maybePostOnUiThread(
                    () -> flushBackForwardCache(contents, backForwardCacheEnabled));
        }
    }

    private void flushBackForwardCache() {
        assert Thread.holdsLock(mAwSettingsLock);
        flushBackForwardCache(mWebContents, mBackForwardCacheEnabled);
    }

    private void flushBackForwardCache(WebContents contents, boolean backForwardCacheEnabled) {
        ThreadUtils.assertOnUiThread();
        backForwardCacheEnabled =
                AwFeatureMap.isEnabled(AwFeatures.WEBVIEW_BACK_FORWARD_CACHE)
                        || backForwardCacheEnabled;
        if (contents != null && backForwardCacheEnabled) {
            AwContents awContents = AwContents.fromWebContents(contents);
            if (awContents != null) {
                awContents.flushBackForwardCache(
                        BackForwardCacheNotRestoredReason.WEBVIEW_SETTINGS_CHANGED);
            }
        }
    }

    void setWebContents(WebContents webContents) {
        synchronized (mAwSettingsLock) {
            if (mNativeAwSettings != null) {
                AwSettingsJni.get().destroy(mNativeAwSettings, AwSettings.this);
                assert mNativeAwSettings == null; // nativeAwSettingsGone should have been called.
            }
            if (webContents != null) {
                mEventHandler.bindUiThread();
                mNativeAwSettings = AwSettingsJni.get().init(AwSettings.this, webContents);
                mAwContents.registerSafePointer(mNativeAwSettings);
                updateEverythingLocked();
                WebauthnModeProvider.getInstance()
                        .setWebauthnModeForWebContents(webContents, mWebauthnMode);
                flushBackForwardCacheOnUiThreadLocked();
            }
            mWebContents = webContents;
        }
    }

    private void updateEverythingLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        assert mNativeAwSettings != null;
        AwSettingsJni.get().updateEverythingLocked(mNativeAwSettings, AwSettings.this);
        onGestureZoomSupportChanged(supportsDoubleTapZoomLocked(), supportsMultiTouchZoomLocked());
    }

    /** See {@link android.webkit.WebSettings#setBlockNetworkLoads}. */
    public void setBlockNetworkLoads(boolean flag) {
        if (TRACE) Log.i(TAG, "setBlockNetworkLoads=" + flag);
        synchronized (mAwSettingsLock) {
            if (!flag && !mHasInternetPermission) {
                throw new SecurityException(
                        "Permission denied - " + "application missing INTERNET permission");
            }
            if (mBlockNetworkLoads != flag) {
                flushBackForwardCacheOnUiThreadLocked();
            }
            mBlockNetworkLoads = flag;
        }
    }

    /** See {@link android.webkit.WebSettings#getBlockNetworkLoads}. */
    @CalledByNative
    public boolean getBlockNetworkLoads() {
        synchronized (mAwSettingsLock) {
            return mBlockNetworkLoads;
        }
    }

    /**
     * Enable/disable third party cookies for an AwContents
     *
     * @param accept true if we should accept third party cookies
     */
    public void setAcceptThirdPartyCookies(boolean accept) {
        if (CommandLine.getInstance().hasSwitch(AwSwitches.WEBVIEW_FORCE_DISABLE3PCS)) {
            if (TRACE) Log.i(TAG, "setAcceptThirdPartyCookies force disabled");
            return;
        }
        if (TRACE) Log.i(TAG, "setAcceptThirdPartyCookies=" + accept);
        RecordHistogram.recordBooleanHistogram(
                "Android.WebView.SetAcceptThirdPartyCookies", accept);
        synchronized (mAwSettingsLock) {
            mAcceptThirdPartyCookies = accept;
            mEventHandler.updateCookiePolicyLocked();
        }
    }

    /**
     * Enable/Disable SafeBrowsing per WebView
     *
     * @param enabled true if this WebView should have SafeBrowsing
     */
    public void setSafeBrowsingEnabled(boolean enabled) {
        synchronized (mAwSettingsLock) {
            if (mSafeBrowsingEnabled == null || mSafeBrowsingEnabled != enabled) {
                flushBackForwardCacheOnUiThreadLocked();
            }
            mSafeBrowsingEnabled = enabled;
        }
    }

    /**
     * Return whether third party cookies are enabled for an AwContents
     *
     * @return true if accept third party cookies
     */
    public boolean getAcceptThirdPartyCookies() {
        synchronized (mAwSettingsLock) {
            return mAcceptThirdPartyCookies;
        }
    }

    @CalledByNative
    private boolean getAcceptThirdPartyCookiesLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mAcceptThirdPartyCookies;
    }

    /**
     * Return whether Safe Browsing has been enabled for the current WebView
     *
     * @return true if SafeBrowsing is enabled
     */
    public boolean getSafeBrowsingEnabled() {
        synchronized (mAwSettingsLock) {
            if (mSafeBrowsingEnabled == null) {
                return AwSafeBrowsingConfigHelper.getSafeBrowsingEnabledByManifest();
            }
            return mSafeBrowsingEnabled;
        }
    }

    /** See {@link android.webkit.WebSettings#setAllowFileAccess}. */
    public void setAllowFileAccess(boolean allow) {
        if (TRACE) Log.i(TAG, "setAllowFileAccess=" + allow);
        RecordHistogram.recordBooleanHistogram("Android.WebView.SetAllowFileAccess", allow);
        synchronized (mAwSettingsLock) {
            boolean changed = mAllowFileUrlAccess != allow;
            mAllowFileUrlAccess = allow;
            mEventHandler.updateAllowFileAccessLocked();
            if (changed) {
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    /** See {@link android.webkit.WebSettings#getAllowFileAccess}. */
    @CalledByNative
    public boolean getAllowFileAccess() {
        synchronized (mAwSettingsLock) {
            return mAllowFileUrlAccess;
        }
    }

    /** Sets whether a navigation will attempt to download a Favicon */
    public void setDownloadFaviconsEnabled(boolean enabled) {
        if (TRACE) Log.i(TAG, "setDownloadFaviconsEnabled=" + enabled);
        synchronized (mAwSettingsLock) {
            if (!AwFeatureMap.isEnabled(AwFeatures.WEBVIEW_SET_DOWNLOAD_FAVICONS_ENABLED)) {
                // no-op kill switch for setDownloadFaviconsEnabled
                return;
            }
            mDownloadFaviconsEnabled = enabled;
            mEventHandler.updateDownloadFaviconsEnabledLocked();
        }
    }

    /** Returns whether a navigation will download a Favicon or not */
    public boolean getDownloadFaviconsEnabled() {
        synchronized (mAwSettingsLock) {
            assert mNativeAwSettings != null;
            return AwSettingsJni.get().getShouldDownloadFaviconsOnNavigation(mNativeAwSettings);
        }
    }

    @CalledByNative
    private boolean getDownloadFaviconsEnabledLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mDownloadFaviconsEnabled;
    }

    /** See {@link android.webkit.WebSettings#setAllowContentAccess}. */
    public void setAllowContentAccess(boolean allow) {
        if (TRACE) Log.i(TAG, "setAllowContentAccess=" + allow);
        RecordHistogram.recordBooleanHistogram("Android.WebView.SetAllowContentAccess", allow);
        synchronized (mAwSettingsLock) {
            if (mAllowContentUrlAccess != allow) {
                flushBackForwardCacheOnUiThreadLocked();
            }
            mAllowContentUrlAccess = allow;
        }
    }

    /** See {@link android.webkit.WebSettings#getAllowContentAccess}. */
    public boolean getAllowContentAccess() {
        synchronized (mAwSettingsLock) {
            return mAllowContentUrlAccess;
        }
    }

    /** See {@link android.webkit.WebSettings#setCacheMode}. */
    public void setCacheMode(int mode) {
        if (TRACE) Log.i(TAG, "setCacheMode=" + mode);
        synchronized (mAwSettingsLock) {
            if (mCacheMode != mode) {
                flushBackForwardCacheOnUiThreadLocked();
            }
            mCacheMode = mode;
        }
    }

    /** See {@link android.webkit.WebSettings#getCacheMode}. */
    public int getCacheMode() {
        synchronized (mAwSettingsLock) {
            return mCacheMode;
        }
    }

    /** See {@link android.webkit.WebSettings#setNeedInitialFocus}. */
    public void setShouldFocusFirstNode(boolean flag) {
        if (TRACE) Log.i(TAG, "setNeedInitialFocus=" + flag);
        synchronized (mAwSettingsLock) {
            if (mShouldFocusFirstNode != flag) {
                flushBackForwardCacheOnUiThreadLocked();
            }
            mShouldFocusFirstNode = flag;
        }
    }

    /** See {@link android.webkit.WebView#setInitialScale}. */
    public void setInitialPageScale(final float scaleInPercent) {
        if (TRACE) Log.i(TAG, "setInitialScale=" + scaleInPercent);
        synchronized (mAwSettingsLock) {
            if (mInitialPageScalePercent != scaleInPercent) {
                mInitialPageScalePercent = scaleInPercent;
                mEventHandler.runOnUiThreadBlockingAndLocked(
                        () -> updateInitialPageScaleOnUiThreadLocked());
            }
        }
    }

    @CalledByNative
    private float getInitialPageScalePercentLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mInitialPageScalePercent;
    }

    @VisibleForTesting
    public void setSpatialNavigationEnabled(boolean enable) {
        synchronized (mAwSettingsLock) {
            if (mSpatialNavigationEnabled != enable) {
                mSpatialNavigationEnabled = enable;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    @CalledByNative
    private boolean getSpatialNavigationLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mSpatialNavigationEnabled;
    }

    /**
     * Whether turning the supported hardware accelerated features on or off flushes the
     * back/forward cache. They follow the WebView's window, so they change on every attach and
     * detach.
     */
    public void setClearBfCacheOnHardwareAcceleration(boolean clear) {
        synchronized (mAwSettingsLock) {
            mClearBfCacheOnHardwareAcceleration = clear;
        }
    }

    @VisibleForTesting
    public void setEnableSupportedHardwareAcceleratedFeatures(boolean enable) {
        synchronized (mAwSettingsLock) {
            if (mEnableSupportedHardwareAcceleratedFeatures != enable) {
                mEnableSupportedHardwareAcceleratedFeatures = enable;
                mEventHandler.updateWebkitPreferencesLocked(
                        /* flushBackForwardCache= */ mClearBfCacheOnHardwareAcceleration
                                && !AwFeatureMap.isEnabled(
                                        AwFeatures.WEBVIEW_PRESERVE_BACK_FORWARD_CACHE_ON_DETACH));
            }
        }
    }

    @CalledByNative
    private boolean getEnableSupportedHardwareAcceleratedFeaturesLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mEnableSupportedHardwareAcceleratedFeatures;
    }

    public void setFullscreenSupported(boolean supported) {
        synchronized (mAwSettingsLock) {
            if (mFullscreenSupported != supported) {
                mFullscreenSupported = supported;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    @VisibleForTesting
    public void setForceFullscreenUnsupported(boolean forceUnsupported) {
        synchronized (mAwSettingsLock) {
            if (mForceFullscreenUnsupported != forceUnsupported) {
                mForceFullscreenUnsupported = forceUnsupported;
                mEventHandler.updateWebkitPreferencesLocked(/* flushBackForwardCache= */ false);
            }
        }
    }

    @CalledByNative
    private boolean getFullscreenSupportedLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mFullscreenSupported && !mForceFullscreenUnsupported;
    }

    /** See {@link android.webkit.WebSettings#setNeedInitialFocus}. */
    public boolean shouldFocusFirstNode() {
        synchronized (mAwSettingsLock) {
            return mShouldFocusFirstNode;
        }
    }

    /** See {@link android.webkit.WebSettings#setGeolocationEnabled}. */
    public void setGeolocationEnabled(boolean flag) {
        if (TRACE) Log.i(TAG, "setGeolocationEnabled=" + flag);
        synchronized (mAwSettingsLock) {
            if (mGeolocationEnabled != flag) {
                flushBackForwardCacheOnUiThreadLocked();
            }
            mGeolocationEnabled = flag;
            mEventHandler.updateGeolocationEnabled();
        }
    }

    /** Returns whether geolocation is currently enabled. */
    @CalledByNative
    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public boolean getGeolocationEnabled() {
        synchronized (mAwSettingsLock) {
            return mGeolocationEnabled;
        }
    }

    public void setUserAgent(int ua) {
        // Minimal implementation for backwards compatibility: just supports resetting to default.
        if (ua == 0) {
            setUserAgentString(null);
        } else {
            Log.w(TAG, "setUserAgent not supported, ua=" + ua);
        }
    }

    /**
     * Returns the default User-Agent used by each WebContents instance, i.e. unless overridden by
     * {@link #setUserAgentString()}.
     */
    public static String getDefaultUserAgent() {
        return LazyDefaultUserAgent.sInstance;
    }

    /**
     * Returns the default metadata for user-agent client hints used by each WebContents instance,
     * i.e. unless overridden by {@link #setUserAgentMetadata()}.
     */
    public static AwUserAgentMetadata getDefaultUserAgentMetadata() {
        return LazyDefaultUserAgentMetadata.sInstance;
    }

    @CalledByNative
    private static boolean getAllowSniffingFileUrls() {
        // Don't allow sniffing file:// URLs for MIME type if the application targets P or later.
        return CompatQuirks.isEnabled(CompatQuirks.Quirk.ALLOW_SNIFFING_FILE_URLS);
    }

    /** See {@link android.webkit.WebSettings#setUserAgentString}. */
    public void setUserAgentString(String ua) {
        if (TRACE) Log.i(TAG, "setUserAgentString=" + ua);
        synchronized (mAwSettingsLock) {
            final String oldUserAgent = mUserAgent;
            if (ua == null || ua.isEmpty()) {
                mUserAgent = LazyDefaultUserAgent.sInstance;
            } else if (!AwBrowserContext.isValidHttpHeaderValue(ua)) {
                throw new IllegalArgumentException("Invalid HTTP header value: '" + ua + "'");
            } else {
                mUserAgent = ua;
            }
            if (!oldUserAgent.equals(mUserAgent)) {
                mEventHandler.runOnUiThreadBlockingAndLocked(this::updateUserAgentOnUiThreadLocked);
            }
        }
    }

    /** See {@link android.webkit.WebSettings#getUserAgentString}. */
    public String getUserAgentString() {
        synchronized (mAwSettingsLock) {
            return getUserAgentLocked();
        }
    }

    @CalledByNative
    private @JniType("std::optional<std::string>") @Nullable String getUserAgentLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mUserAgent;
    }

    /**
     * See {@link androidx.webkit.WebSettingsCompat#setUserAgentMetadata}. Map<String, Object>
     * represents the priorities name its value for AwUserAgentMetadata.
     */
    public void setUserAgentMetadataFromMap(Map<String, Object> uaMetadataMap) {
        if (TRACE) Log.i(TAG, "setUserAgentMetadata=" + uaMetadataMap);
        synchronized (mAwSettingsLock) {
            final AwUserAgentMetadata overrideUaMetadata =
                    AwUserAgentMetadata.fromMap(
                            uaMetadataMap, LazyDefaultUserAgentMetadata.sInstance);
            final boolean hasOverrides = (uaMetadataMap != null && !uaMetadataMap.isEmpty());
            // Also check mHasUserAgentMetadataOverrides != hasOverrides so that passing non-empty
            // metadata matching the system defaults still enables high-entropy client hints when a
            // custom user-agent string is set (and passing null/empty clears it).
            if (!mAwUserAgentMetadata.equals(overrideUaMetadata)
                    || mHasUserAgentMetadataOverrides != hasOverrides) {
                mAwUserAgentMetadata = overrideUaMetadata;
                mHasUserAgentMetadataOverrides = hasOverrides;
                mEventHandler.runOnUiThreadBlockingAndLocked(
                        () -> updateUserAgentOnUiThreadLocked());
            }
        }
    }

    /** See {@link androidx.webkit.WebSettingsCompat#getUserAgentMetadata}. */
    public Map<String, Object> getUserAgentMetadataMap() {
        synchronized (mAwSettingsLock) {
            return getUserAgentMetadataLocked().toMapObject();
        }
    }

    @CalledByNative
    private AwUserAgentMetadata getUserAgentMetadataLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mAwUserAgentMetadata;
    }

    @CalledByNative
    private boolean getHasUserAgentMetadataOverridesLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mHasUserAgentMetadataOverrides;
    }

    /** See {@link android.webkit.WebSettings#setLoadWithOverviewMode}. */
    public void setLoadWithOverviewMode(boolean overview) {
        if (TRACE) Log.i(TAG, "setLoadWithOverviewMode=" + overview);
        synchronized (mAwSettingsLock) {
            if (mLoadWithOverviewMode != overview) {
                mLoadWithOverviewMode = overview;
                mEventHandler.runOnUiThreadBlockingAndLocked(
                        () -> {
                            if (mNativeAwSettings != null) {
                                updateWebkitPreferencesOnUiThreadLocked();
                                AwSettingsJni.get()
                                        .resetScrollAndScaleState(
                                                mNativeAwSettings, AwSettings.this);
                            }
                        });
            }
        }
    }

    /** See {@link android.webkit.WebSettings#getLoadWithOverviewMode}. */
    public boolean getLoadWithOverviewMode() {
        synchronized (mAwSettingsLock) {
            return getLoadWithOverviewModeLocked();
        }
    }

    @CalledByNative
    private boolean getLoadWithOverviewModeLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mLoadWithOverviewMode;
    }

    /** See {@link android.webkit.WebSettings#setTextZoom}. */
    public void setTextZoom(final int textZoom) {
        if (TRACE) Log.i(TAG, "setTextZoom=" + textZoom);
        synchronized (mAwSettingsLock) {
            mTextZoomSetByEmbedder = true;
            if (mTextSizePercent != textZoom) {
                mTextSizePercent = textZoom;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    /** See {@link android.webkit.WebSettings#getTextZoom}. */
    public int getTextZoom() {
        synchronized (mAwSettingsLock) {
            return getTextSizePercentLocked();
        }
    }

    @CalledByNative
    private int getTextSizePercentLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mTextSizePercent;
    }

    /** See {@link android.webkit.WebSettings#setStandardFontFamily}. */
    public void setStandardFontFamily(String font) {
        if (TRACE) Log.i(TAG, "setStandardFontFamily=" + font);
        synchronized (mAwSettingsLock) {
            if (font != null && !mStandardFontFamily.equals(font)) {
                mStandardFontFamily = font;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    /** See {@link android.webkit.WebSettings#getStandardFontFamily}. */
    public String getStandardFontFamily() {
        synchronized (mAwSettingsLock) {
            return getStandardFontFamilyLocked();
        }
    }

    @CalledByNative
    private @JniType("std::u16string") String getStandardFontFamilyLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mStandardFontFamily;
    }

    /** See {@link android.webkit.WebSettings#setFixedFontFamily}. */
    public void setFixedFontFamily(String font) {
        if (TRACE) Log.i(TAG, "setFixedFontFamily=" + font);
        synchronized (mAwSettingsLock) {
            if (font != null && !mFixedFontFamily.equals(font)) {
                mFixedFontFamily = font;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    /** See {@link android.webkit.WebSettings#getFixedFontFamily}. */
    public String getFixedFontFamily() {
        synchronized (mAwSettingsLock) {
            return getFixedFontFamilyLocked();
        }
    }

    @CalledByNative
    private @JniType("std::u16string") String getFixedFontFamilyLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mFixedFontFamily;
    }

    /** See {@link android.webkit.WebSettings#setSansSerifFontFamily}. */
    public void setSansSerifFontFamily(String font) {
        if (TRACE) Log.i(TAG, "setSansSerifFontFamily=" + font);
        synchronized (mAwSettingsLock) {
            if (font != null && !mSansSerifFontFamily.equals(font)) {
                mSansSerifFontFamily = font;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    /** See {@link android.webkit.WebSettings#getSansSerifFontFamily}. */
    public String getSansSerifFontFamily() {
        synchronized (mAwSettingsLock) {
            return getSansSerifFontFamilyLocked();
        }
    }

    @CalledByNative
    private @JniType("std::u16string") String getSansSerifFontFamilyLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mSansSerifFontFamily;
    }

    /** See {@link android.webkit.WebSettings#setSerifFontFamily}. */
    public void setSerifFontFamily(String font) {
        if (TRACE) Log.i(TAG, "setSerifFontFamily=" + font);
        synchronized (mAwSettingsLock) {
            if (font != null && !mSerifFontFamily.equals(font)) {
                mSerifFontFamily = font;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    /** See {@link android.webkit.WebSettings#getSerifFontFamily}. */
    public String getSerifFontFamily() {
        synchronized (mAwSettingsLock) {
            return getSerifFontFamilyLocked();
        }
    }

    @CalledByNative
    private @JniType("std::u16string") String getSerifFontFamilyLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mSerifFontFamily;
    }

    /** See {@link android.webkit.WebSettings#setCursiveFontFamily}. */
    public void setCursiveFontFamily(String font) {
        if (TRACE) Log.i(TAG, "setCursiveFontFamily=" + font);
        synchronized (mAwSettingsLock) {
            if (font != null && !mCursiveFontFamily.equals(font)) {
                mCursiveFontFamily = font;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    /** See {@link android.webkit.WebSettings#getCursiveFontFamily}. */
    public String getCursiveFontFamily() {
        synchronized (mAwSettingsLock) {
            return getCursiveFontFamilyLocked();
        }
    }

    @CalledByNative
    private @JniType("std::u16string") String getCursiveFontFamilyLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mCursiveFontFamily;
    }

    /** See {@link android.webkit.WebSettings#setFantasyFontFamily}. */
    public void setFantasyFontFamily(String font) {
        if (TRACE) Log.i(TAG, "setFantasyFontFamily=" + font);
        synchronized (mAwSettingsLock) {
            if (font != null && !mFantasyFontFamily.equals(font)) {
                mFantasyFontFamily = font;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    /** See {@link android.webkit.WebSettings#getFantasyFontFamily}. */
    public String getFantasyFontFamily() {
        synchronized (mAwSettingsLock) {
            return getFantasyFontFamilyLocked();
        }
    }

    @CalledByNative
    private @JniType("std::u16string") String getFantasyFontFamilyLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mFantasyFontFamily;
    }

    /** See {@link android.webkit.WebSettings#setMinimumFontSize}. */
    public void setMinimumFontSize(int size) {
        if (TRACE) Log.i(TAG, "setMinimumFontSize=" + size);
        synchronized (mAwSettingsLock) {
            size = clipFontSize(size);
            if (mMinimumFontSize != size) {
                mMinimumFontSize = size;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    /** See {@link android.webkit.WebSettings#getMinimumFontSize}. */
    public int getMinimumFontSize() {
        synchronized (mAwSettingsLock) {
            return getMinimumFontSizeLocked();
        }
    }

    @CalledByNative
    private int getMinimumFontSizeLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mMinimumFontSize;
    }

    /** See {@link android.webkit.WebSettings#setMinimumLogicalFontSize}. */
    public void setMinimumLogicalFontSize(int size) {
        if (TRACE) Log.i(TAG, "setMinimumLogicalFontSize=" + size);
        synchronized (mAwSettingsLock) {
            size = clipFontSize(size);
            if (mMinimumLogicalFontSize != size) {
                mMinimumLogicalFontSize = size;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    /** See {@link android.webkit.WebSettings#getMinimumLogicalFontSize}. */
    public int getMinimumLogicalFontSize() {
        synchronized (mAwSettingsLock) {
            return getMinimumLogicalFontSizeLocked();
        }
    }

    @CalledByNative
    private int getMinimumLogicalFontSizeLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mMinimumLogicalFontSize;
    }

    /** See {@link android.webkit.WebSettings#setDefaultFontSize}. */
    public void setDefaultFontSize(int size) {
        if (TRACE) Log.i(TAG, "setDefaultFontSize=" + size);
        synchronized (mAwSettingsLock) {
            size = clipFontSize(size);
            if (mDefaultFontSize != size) {
                mDefaultFontSize = size;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    /** See {@link android.webkit.WebSettings#getDefaultFontSize}. */
    public int getDefaultFontSize() {
        synchronized (mAwSettingsLock) {
            return getDefaultFontSizeLocked();
        }
    }

    @CalledByNative
    private int getDefaultFontSizeLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mDefaultFontSize;
    }

    /** See {@link android.webkit.WebSettings#setDefaultFixedFontSize}. */
    public void setDefaultFixedFontSize(int size) {
        if (TRACE) Log.i(TAG, "setDefaultFixedFontSize=" + size);
        synchronized (mAwSettingsLock) {
            size = clipFontSize(size);
            if (mDefaultFixedFontSize != size) {
                mDefaultFixedFontSize = size;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    /** See {@link android.webkit.WebSettings#getDefaultFixedFontSize}. */
    public int getDefaultFixedFontSize() {
        synchronized (mAwSettingsLock) {
            return getDefaultFixedFontSizeLocked();
        }
    }

    @CalledByNative
    private int getDefaultFixedFontSizeLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mDefaultFixedFontSize;
    }

    /** See {@link android.webkit.WebSettings#setJavaScriptEnabled}. */
    public void setJavaScriptEnabled(boolean flag) {
        if (TRACE) Log.i(TAG, "setJavaScriptEnabled=" + flag);
        synchronized (mAwSettingsLock) {
            if (mJavaScriptEnabled != flag) {
                mJavaScriptEnabled = flag;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    /** See {@link android.webkit.WebSettings#setAllowUniversalAccessFromFileURLs}. */
    public void setAllowUniversalAccessFromFileUrls(boolean flag) {
        if (TRACE) Log.i(TAG, "setAllowUniversalAccessFromFileURLs=" + flag);
        RecordHistogram.recordBooleanHistogram(
                "Android.WebView.SetAllowUniversalAccessFromFileURLs", flag);
        synchronized (mAwSettingsLock) {
            if (mAllowUniversalAccessFromFileUrls != flag) {
                mAllowUniversalAccessFromFileUrls = flag;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    /** See {@link android.webkit.WebSettings#setAllowFileAccessFromFileURLs}. */
    public void setAllowFileAccessFromFileUrls(boolean flag) {
        if (TRACE) Log.i(TAG, "setAllowFileAccessFromFileURLs=" + flag);
        RecordHistogram.recordBooleanHistogram(
                "Android.WebView.SetAllowFileAccessFromFileURLs", flag);
        synchronized (mAwSettingsLock) {
            if (mAllowFileAccessFromFileUrls != flag) {
                mAllowFileAccessFromFileUrls = flag;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    /** See {@link android.webkit.WebSettings#setLoadsImagesAutomatically}. */
    public void setLoadsImagesAutomatically(boolean flag) {
        if (TRACE) Log.i(TAG, "setLoadsImagesAutomatically=" + flag);
        synchronized (mAwSettingsLock) {
            if (mLoadsImagesAutomatically != flag) {
                mLoadsImagesAutomatically = flag;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    /** See {@link android.webkit.WebSettings#getLoadsImagesAutomatically}. */
    public boolean getLoadsImagesAutomatically() {
        synchronized (mAwSettingsLock) {
            return getLoadsImagesAutomaticallyLocked();
        }
    }

    @CalledByNative
    private boolean getLoadsImagesAutomaticallyLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mLoadsImagesAutomatically;
    }

    /** See {@link android.webkit.WebSettings#setBlockNetworkImage}. */
    public void setImagesEnabled(boolean flag) {
        if (TRACE) Log.i(TAG, "setBlockNetworkImage=" + !flag);
        synchronized (mAwSettingsLock) {
            if (mImagesEnabled != flag) {
                mImagesEnabled = flag;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    /** See {@link android.webkit.WebSettings#getBlockNetworkImage}. */
    public boolean getImagesEnabled() {
        synchronized (mAwSettingsLock) {
            return mImagesEnabled;
        }
    }

    @CalledByNative
    private boolean getImagesEnabledLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mImagesEnabled;
    }

    /** See {@link android.webkit.WebSettings#getJavaScriptEnabled}. */
    public boolean getJavaScriptEnabled() {
        synchronized (mAwSettingsLock) {
            return mJavaScriptEnabled;
        }
    }

    @CalledByNative
    private boolean getJavaScriptEnabledLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mJavaScriptEnabled;
    }

    /** See {@link android.webkit.WebSettings#getAllowUniversalAccessFromFileURLs}. */
    public boolean getAllowUniversalAccessFromFileUrls() {
        synchronized (mAwSettingsLock) {
            return getAllowUniversalAccessFromFileUrlsLocked();
        }
    }

    @CalledByNative
    private boolean getAllowUniversalAccessFromFileUrlsLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mAllowUniversalAccessFromFileUrls;
    }

    /** See {@link android.webkit.WebSettings#getAllowFileAccessFromFileURLs}. */
    public boolean getAllowFileAccessFromFileUrls() {
        synchronized (mAwSettingsLock) {
            return getAllowFileAccessFromFileUrlsLocked();
        }
    }

    @CalledByNative
    private boolean getAllowFileAccessFromFileUrlsLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mAllowFileAccessFromFileUrls;
    }

    /** See {@link android.webkit.WebSettings#setJavaScriptCanOpenWindowsAutomatically}. */
    public void setJavaScriptCanOpenWindowsAutomatically(boolean flag) {
        if (TRACE) Log.i(TAG, "setJavaScriptCanOpenWindowsAutomatically=" + flag);
        synchronized (mAwSettingsLock) {
            if (mJavaScriptCanOpenWindowsAutomatically != flag) {
                mJavaScriptCanOpenWindowsAutomatically = flag;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    /** See {@link android.webkit.WebSettings#getJavaScriptCanOpenWindowsAutomatically}. */
    public boolean getJavaScriptCanOpenWindowsAutomatically() {
        synchronized (mAwSettingsLock) {
            return getJavaScriptCanOpenWindowsAutomaticallyLocked();
        }
    }

    @CalledByNative
    private boolean getJavaScriptCanOpenWindowsAutomaticallyLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mJavaScriptCanOpenWindowsAutomatically;
    }

    /** See {@link android.webkit.WebSettings#setLayoutAlgorithm}. */
    public void setLayoutAlgorithm(@LayoutAlgorithm int l) {
        if (TRACE) Log.i(TAG, "setLayoutAlgorithm=" + l);
        RecordHistogram.recordEnumeratedHistogram(
                "Android.WebView.SetLayoutAlgorithm", l, LAYOUT_ALGORITHM_COUNT);
        synchronized (mAwSettingsLock) {
            if (mLayoutAlgorithm != l) {
                mLayoutAlgorithm = l;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    /** See {@link android.webkit.WebSettings#getLayoutAlgorithm}. */
    @LayoutAlgorithm
    public int getLayoutAlgorithm() {
        synchronized (mAwSettingsLock) {
            return mLayoutAlgorithm;
        }
    }

    /**
     * Gets whether Text Auto-sizing layout algorithm is enabled.
     *
     * @return true if Text Auto-sizing layout algorithm is enabled
     */
    @CalledByNative
    private boolean getTextAutosizingEnabledLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mLayoutAlgorithm == LAYOUT_ALGORITHM_TEXT_AUTOSIZING;
    }

    /** See {@link android.webkit.WebSettings#setSupportMultipleWindows}. */
    public void setSupportMultipleWindows(boolean support) {
        if (TRACE) Log.i(TAG, "setSupportMultipleWindows=" + support);
        synchronized (mAwSettingsLock) {
            if (mSupportMultipleWindows != support) {
                mSupportMultipleWindows = support;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    /** See {@link android.webkit.WebSettings#supportMultipleWindows}. */
    public boolean supportMultipleWindows() {
        synchronized (mAwSettingsLock) {
            return mSupportMultipleWindows;
        }
    }

    public void setBlockSpecialFileUrls(boolean block) {
        if (TRACE) Log.i(TAG, "setBlockSpecialFileUrls=" + block);
        synchronized (mAwSettingsLock) {
            if (mBlockSpecialFileUrls != block) {
                flushBackForwardCacheOnUiThreadLocked();
            }
            mBlockSpecialFileUrls = block;
        }
    }

    public boolean getBlockSpecialFileUrls() {
        synchronized (mAwSettingsLock) {
            return mBlockSpecialFileUrls;
        }
    }

    @CalledByNative
    private boolean getSupportMultipleWindowsLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mSupportMultipleWindows;
    }

    @CalledByNative
    private boolean getCssHexAlphaColorEnabledLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mCssHexAlphaColorEnabled;
    }

    public void setCssHexAlphaColorEnabled(boolean enabled) {
        synchronized (mAwSettingsLock) {
            if (mCssHexAlphaColorEnabled != enabled) {
                mCssHexAlphaColorEnabled = enabled;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    @CalledByNative
    private boolean getScrollTopLeftInteropEnabledLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mScrollTopLeftInteropEnabled;
    }

    public void setScrollTopLeftInteropEnabled(boolean enabled) {
        synchronized (mAwSettingsLock) {
            if (mScrollTopLeftInteropEnabled != enabled) {
                mScrollTopLeftInteropEnabled = enabled;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    @CalledByNative
    private boolean getWillSuppressErrorPageLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mWillSuppressErrorPage;
    }

    public boolean getWillSuppressErrorPage() {
        synchronized (mAwSettingsLock) {
            return getWillSuppressErrorPageLocked();
        }
    }

    public void setWillSuppressErrorPage(boolean suppressed) {
        synchronized (mAwSettingsLock) {
            if (mWillSuppressErrorPage == suppressed) return;

            mWillSuppressErrorPage = suppressed;
            updateWillSuppressErrorStateLocked();
        }
    }

    private void updateWillSuppressErrorStateLocked() {
        mEventHandler.runOnUiThreadBlockingAndLocked(
                () -> updateWillSuppressErrorStateOnUiThreadLocked());
    }

    @CalledByNative
    private boolean getSupportLegacyQuirksLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mSupportLegacyQuirks;
    }

    @CalledByNative
    private boolean getAllowEmptyDocumentPersistenceLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mAllowEmptyDocumentPersistence;
    }

    @CalledByNative
    private boolean getAllowGeolocationOnInsecureOrigins() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mAllowGeolocationOnInsecureOrigins;
    }

    @CalledByNative
    private boolean getDoNotUpdateSelectionOnMutatingSelectionRange() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mDoNotUpdateSelectionOnMutatingSelectionRange;
    }

    /** See {@link android.webkit.WebSettings#setUseWideViewPort}. */
    public void setUseWideViewPort(boolean use) {
        if (TRACE) Log.i(TAG, "setUseWideViewPort=" + use);
        synchronized (mAwSettingsLock) {
            if (mUseWideViewport != use) {
                mUseWideViewport = use;
                onGestureZoomSupportChanged(
                        supportsDoubleTapZoomLocked(), supportsMultiTouchZoomLocked());
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    /** See {@link android.webkit.WebSettings#getUseWideViewPort}. */
    public boolean getUseWideViewPort() {
        synchronized (mAwSettingsLock) {
            return getUseWideViewportLocked();
        }
    }

    @CalledByNative
    private boolean getUseWideViewportLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mUseWideViewport;
    }

    public void setZeroLayoutHeightDisablesViewportQuirk(boolean enabled) {
        synchronized (mAwSettingsLock) {
            if (mZeroLayoutHeightDisablesViewportQuirk != enabled) {
                mZeroLayoutHeightDisablesViewportQuirk = enabled;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    public boolean getZeroLayoutHeightDisablesViewportQuirk() {
        synchronized (mAwSettingsLock) {
            return getZeroLayoutHeightDisablesViewportQuirkLocked();
        }
    }

    @CalledByNative
    private boolean getZeroLayoutHeightDisablesViewportQuirkLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mZeroLayoutHeightDisablesViewportQuirk;
    }

    public void setForceZeroLayoutHeight(boolean enabled) {
        synchronized (mAwSettingsLock) {
            if (mForceZeroLayoutHeight != enabled) {
                mForceZeroLayoutHeight = enabled;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    public boolean getForceZeroLayoutHeight() {
        synchronized (mAwSettingsLock) {
            return getForceZeroLayoutHeightLocked();
        }
    }

    @CalledByNative
    private boolean getForceZeroLayoutHeightLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mForceZeroLayoutHeight;
    }

    @CalledByNative
    private boolean getPasswordEchoEnabledPhysicalLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mPasswordEchoEnabledPhysical;
    }

    @CalledByNative
    private boolean getPasswordEchoEnabledTouchLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mPasswordEchoEnabledTouch;
    }

    public void setPasswordEchoEnabled(
            boolean physicalSettingEnabled, boolean touchSettingEnabled) {
        synchronized (mAwSettingsLock) {
            if (mPasswordEchoEnabledPhysical != physicalSettingEnabled
                    || mPasswordEchoEnabledTouch != touchSettingEnabled) {
                mPasswordEchoEnabledPhysical = physicalSettingEnabled;
                mPasswordEchoEnabledTouch = touchSettingEnabled;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    /** See {@link android.webkit.WebSettings#setDomStorageEnabled}. */
    public void setDomStorageEnabled(boolean flag) {
        if (TRACE) Log.i(TAG, "setDomStorageEnabled=" + flag);
        synchronized (mAwSettingsLock) {
            if (mDomStorageEnabled != flag) {
                mDomStorageEnabled = flag;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    /** See {@link android.webkit.WebSettings#getDomStorageEnabled}. */
    public boolean getDomStorageEnabled() {
        synchronized (mAwSettingsLock) {
            return mDomStorageEnabled;
        }
    }

    @CalledByNative
    private boolean getDomStorageEnabledLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mDomStorageEnabled;
    }

    /** See {@link android.webkit.WebSettings#setDefaultTextEncodingName}. */
    public void setDefaultTextEncodingName(String encoding) {
        if (TRACE) Log.i(TAG, "setDefaultTextEncodingName=" + encoding);
        synchronized (mAwSettingsLock) {
            if (encoding != null && !mDefaultTextEncoding.equals(encoding)) {
                mDefaultTextEncoding = encoding;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    /** See {@link android.webkit.WebSettings#getDefaultTextEncodingName}. */
    public String getDefaultTextEncodingName() {
        synchronized (mAwSettingsLock) {
            return getDefaultTextEncodingLocked();
        }
    }

    @CalledByNative
    private @JniType("std::string") String getDefaultTextEncodingLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mDefaultTextEncoding;
    }

    /** See {@link android.webkit.WebSettings#setMediaPlaybackRequiresUserGesture}. */
    public void setMediaPlaybackRequiresUserGesture(boolean require) {
        if (TRACE) Log.i(TAG, "setMediaPlaybackRequiresUserGesture=" + require);
        synchronized (mAwSettingsLock) {
            if (mMediaPlaybackRequiresUserGesture != require) {
                mMediaPlaybackRequiresUserGesture = require;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    /** See {@link android.webkit.WebSettings#getMediaPlaybackRequiresUserGesture}. */
    public boolean getMediaPlaybackRequiresUserGesture() {
        synchronized (mAwSettingsLock) {
            return getMediaPlaybackRequiresUserGestureLocked();
        }
    }

    @CalledByNative
    private boolean getMediaPlaybackRequiresUserGestureLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mMediaPlaybackRequiresUserGesture;
    }

    /** See {@link android.webkit.WebSettings#setDefaultVideoPosterURL}. */
    public void setDefaultVideoPosterUrl(String url) {
        synchronized (mAwSettingsLock) {
            if ((mDefaultVideoPosterUrl != null && !mDefaultVideoPosterUrl.equals(url))
                    || (mDefaultVideoPosterUrl == null && url != null)) {
                mDefaultVideoPosterUrl = url;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    /** See {@link android.webkit.WebSettings#getDefaultVideoPosterURL}. */
    public String getDefaultVideoPosterUrl() {
        synchronized (mAwSettingsLock) {
            return getDefaultVideoPosterUrlLocked();
        }
    }

    @CalledByNative
    private @JniType("std::optional<std::string>") @Nullable String
            getDefaultVideoPosterUrlLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mDefaultVideoPosterUrl;
    }

    private void onGestureZoomSupportChanged(
            final boolean supportsDoubleTapZoom, final boolean supportsMultiTouchZoom) {
        // Always post asynchronously here, to avoid doubling back onto the caller.
        mEventHandler.maybePostOnUiThread(
                () -> {
                    synchronized (mAwSettingsLock) {
                        if (mZoomChangeListener != null) {
                            mZoomChangeListener.onGestureZoomSupportChanged(
                                    supportsDoubleTapZoom, supportsMultiTouchZoom);
                        }
                    }
                });
    }

    /** See {@link android.webkit.WebSettings#setSupportZoom}. */
    public void setSupportZoom(boolean support) {
        if (TRACE) Log.i(TAG, "setSupportZoom=" + support);
        synchronized (mAwSettingsLock) {
            if (mSupportZoom != support) {
                flushBackForwardCacheOnUiThreadLocked();
                mSupportZoom = support;
                onGestureZoomSupportChanged(
                        supportsDoubleTapZoomLocked(), supportsMultiTouchZoomLocked());
            }
        }
    }

    /** See {@link android.webkit.WebSettings#supportZoom}. */
    public boolean supportZoom() {
        synchronized (mAwSettingsLock) {
            return mSupportZoom;
        }
    }

    /** See {@link android.webkit.WebSettings#setBuiltInZoomControls}. */
    public void setBuiltInZoomControls(boolean enabled) {
        if (TRACE) Log.i(TAG, "setBuiltInZoomControls=" + enabled);
        synchronized (mAwSettingsLock) {
            if (mBuiltInZoomControls != enabled) {
                flushBackForwardCacheOnUiThreadLocked();
                mBuiltInZoomControls = enabled;
                onGestureZoomSupportChanged(
                        supportsDoubleTapZoomLocked(), supportsMultiTouchZoomLocked());
            }
        }
    }

    /** See {@link android.webkit.WebSettings#getBuiltInZoomControls}. */
    public boolean getBuiltInZoomControls() {
        synchronized (mAwSettingsLock) {
            return mBuiltInZoomControls;
        }
    }

    /** See {@link android.webkit.WebSettings#setDisplayZoomControls}. */
    public void setDisplayZoomControls(boolean enabled) {
        if (TRACE) Log.i(TAG, "setDisplayZoomControls=" + enabled);
        synchronized (mAwSettingsLock) {
            if (mDisplayZoomControls != enabled) {
                flushBackForwardCacheOnUiThreadLocked();
            }
            mDisplayZoomControls = enabled;
        }
    }

    /** See {@link android.webkit.WebSettings#getDisplayZoomControls}. */
    public boolean getDisplayZoomControls() {
        synchronized (mAwSettingsLock) {
            return mDisplayZoomControls;
        }
    }

    public void setPaymentRequestEnabled(boolean enabled) {
        if (TRACE) Log.i(TAG, "setPaymentRequestEnabled=" + enabled);
        synchronized (mAwSettingsLock) {
            if (mPaymentRequestEnabled != enabled) {
                mPaymentRequestEnabled = enabled;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    @CalledByNative
    public boolean getPaymentRequestEnabled() {
        synchronized (mAwSettingsLock) {
            return mPaymentRequestEnabled;
        }
    }

    public void setHasEnrolledInstrumentEnabled(boolean enabled) {
        if (TRACE) Log.i(TAG, "setHasEnrolledInstrumentEnabled=" + enabled);
        synchronized (mAwSettingsLock) {
            if (mHasEnrolledInstrumentEnabled != enabled) {
                flushBackForwardCacheOnUiThreadLocked();
            }
            mHasEnrolledInstrumentEnabled = enabled;
        }
    }

    public boolean getHasEnrolledInstrumentEnabled() {
        synchronized (mAwSettingsLock) {
            return mHasEnrolledInstrumentEnabled;
        }
    }

    public void setMixedContentMode(int mode) {
        synchronized (mAwSettingsLock) {
            if (mMixedContentMode != mode) {
                mMixedContentMode = mode;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    @CalledByNative
    public int getMixedContentMode() {
        synchronized (mAwSettingsLock) {
            return mMixedContentMode;
        }
    }

    public void setSpeculativeLoadingAllowed(@SpeculativeLoadingAllowedFlags int flags) {
        synchronized (mAwSettingsLock) {
            // Only trigger an update if the value changed, or this is the first time we call this
            // function. The latter is important to make sure every embedder that calls this
            // function explicitly will be assigned a synthetic field trial group.
            if (mSpeculativeLoadingAllowedFlags != flags
                    || !mHasCalledSetSpeculativeLoadingAllowedBefore) {
                mSpeculativeLoadingAllowedFlags = flags;
                mHasCalledSetSpeculativeLoadingAllowedBefore = true;
                mEventHandler.updateSpeculativeLoadingAllowedLocked();
            }
        }
    }

    @CalledByNative
    @SpeculativeLoadingAllowedFlags
    public int getSpeculativeLoadingAllowed() {
        synchronized (mAwSettingsLock) {
            return mSpeculativeLoadingAllowedFlags;
        }
    }

    public void setBackForwardCacheEnabled(boolean enabled) {
        if (TRACE) Log.i(TAG, "setBackForwardCacheEnabled = " + enabled);
        synchronized (mAwSettingsLock) {
            // Only trigger an update if the value changed, or this is the first time we call this
            // function. The latter is important to make sure every embedder that calls this
            // function explicitly will be assigned a synthetic field trial group.
            if (mBackForwardCacheEnabled != enabled
                    || !mHasCalledSetBackForwardCacheEnabledBefore) {
                mBackForwardCacheEnabled = enabled;
                mHasCalledSetBackForwardCacheEnabledBefore = true;
                mEventHandler.updateBackForwardCacheEnabled();
            }
        }
    }

    @CalledByNative
    public boolean getBackForwardCacheEnabled() {
        synchronized (mAwSettingsLock) {
            return mBackForwardCacheEnabled;
        }
    }

    public void setBackForwardCacheTimeoutInSeconds(long timeoutInSeconds) {
        if (TRACE) Log.i(TAG, "setBackForwardCacheTimeoutInSeconds=" + timeoutInSeconds);
        // Setting BackForwardCacheSettings implicitly enables BFCache as well.
        setBackForwardCacheEnabled(true);
        synchronized (mAwSettingsLock) {
            if (mBackForwardCacheTimeoutInSeconds == timeoutInSeconds) {
                return;
            }
            mBackForwardCacheTimeoutInSeconds = timeoutInSeconds;
            mEventHandler.updateBackForwardCacheSettingsTimeout();
        }
    }

    public void setBackForwardCacheMaxPagesInCache(int maxPagesInCache) {
        if (TRACE) Log.i(TAG, "setBackForwardCacheMaxPagesInCache=" + maxPagesInCache);
        // Setting BackForwardCacheSettings implicitly enables BFCache as well.
        setBackForwardCacheEnabled(true);
        synchronized (mAwSettingsLock) {
            if (mBackForwardCacheMaxPagesInCache == maxPagesInCache) {
                return;
            }
            mBackForwardCacheMaxPagesInCache = maxPagesInCache;
            mEventHandler.updateBackForwardCacheSettingsMaxPagesInCache();
        }
    }

    /**
     * Sets whether to keep forward entries when the user navigates back. Disabling this saves
     * memory by discarding unreachable pages.
     */
    public void setBackForwardCacheKeepForwardEntries(boolean keepForwardEntries) {
        if (TRACE) {
            Log.i(TAG, "setBackForwardCacheKeepForwardEntries=" + keepForwardEntries);
        }
        // Setting BackForwardCacheSettings implicitly enables BFCache as well.
        setBackForwardCacheEnabled(true);
        synchronized (mAwSettingsLock) {
            if (mBackForwardCacheKeepForwardEntries == keepForwardEntries) {
                return;
            }
            mBackForwardCacheKeepForwardEntries = keepForwardEntries;
            mEventHandler.updateBackForwardCacheSettingsKeepForwardEntries();
        }
    }

    public static void setShouldDownloadFaviconsGlobal() {
        AwSettingsJni.get().setShouldDownloadFaviconsGlobal();
    }

    @CalledByNative
    public long getBackForwardCacheSettingsTimeout() {
        synchronized (mAwSettingsLock) {
            assert Thread.holdsLock(mAwSettingsLock);
            return mBackForwardCacheTimeoutInSeconds;
        }
    }

    @CalledByNative
    public int getBackForwardCacheSettingsMaxPagesInCache() {
        synchronized (mAwSettingsLock) {
            assert Thread.holdsLock(mAwSettingsLock);
            return mBackForwardCacheMaxPagesInCache;
        }
    }

    @CalledByNative
    public boolean getBackForwardCacheSettingsKeepForwardEntries() {
        synchronized (mAwSettingsLock) {
            assert Thread.holdsLock(mAwSettingsLock);
            return mBackForwardCacheKeepForwardEntries;
        }
    }

    @ForceDarkMode
    public int getForceDarkMode() {
        synchronized (mAwSettingsLock) {
            return getForceDarkModeLocked();
        }
    }

    @CalledByNative
    @ForceDarkMode
    private int getForceDarkModeLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mForceDarkMode;
    }

    public void setForceDarkMode(@ForceDarkMode int forceDarkMode) {
        synchronized (mAwSettingsLock) {
            if (mForceDarkMode != forceDarkMode) {
                mForceDarkMode = forceDarkMode;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    public boolean isAlgorithmicDarkeningAllowed() {
        synchronized (mAwSettingsLock) {
            return isAlgorithmicDarkeningAllowedLocked();
        }
    }

    @CalledByNative
    private boolean isAlgorithmicDarkeningAllowedLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mAlgorithmicDarkeningAllowed;
    }

    public void setAlgorithmicDarkeningAllowed(boolean allow) {
        synchronized (mAwSettingsLock) {
            if (mAlgorithmicDarkeningAllowed != allow) {
                mAlgorithmicDarkeningAllowed = allow;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    public boolean isForceDarkApplied() {
        synchronized (mAwSettingsLock) {
            assert mNativeAwSettings != null;
            return AwSettingsJni.get().isForceDarkApplied(mNativeAwSettings, AwSettings.this);
        }
    }

    public boolean prefersDarkFromTheme() {
        synchronized (mAwSettingsLock) {
            assert mNativeAwSettings != null;
            return AwSettingsJni.get().prefersDarkFromTheme(mNativeAwSettings, AwSettings.this);
        }
    }

    @ForceDarkBehavior
    public int getForceDarkBehavior() {
        synchronized (mAwSettingsLock) {
            return getForceDarkBehaviorLocked();
        }
    }

    @CalledByNative
    @ForceDarkBehavior
    public int getForceDarkBehaviorLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mForceDarkBehavior;
    }

    public void setForceDarkBehavior(@ForceDarkBehavior int forceDarkBehavior) {
        synchronized (mAwSettingsLock) {
            if (mForceDarkBehavior != forceDarkBehavior) {
                mForceDarkBehavior = forceDarkBehavior;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    @CalledByNative
    private boolean getAllowRunningInsecureContentLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mMixedContentMode == WebSettings.MIXED_CONTENT_ALWAYS_ALLOW;
    }

    @CalledByNative
    private boolean getUseStricMixedContentCheckingLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mMixedContentMode == WebSettings.MIXED_CONTENT_NEVER_ALLOW;
    }

    @CalledByNative
    private boolean getAllowMixedContentAutoupgradesLocked() {
        if (AwFeatureMap.isEnabled(AwFeatures.WEBVIEW_MIXED_CONTENT_AUTOUPGRADES)) {
            // We only allow mixed content autoupgrades (upgrading HTTP subresources to HTTPS in
            // HTTPS sites) when the mixed content mode is set to MIXED_CONTENT_COMPATIBILITY,
            // which keeps it in line with the behavior in Chrome. With
            // MIXED_CONTENT_ALWAYS_ALLOW, we disable autoupgrades since the developer is
            // explicitly allowing mixed content, whereas with MIXED_CONTENT_NEVER_ALLOW, there
            // is no need to autoupgrade since the content will be blocked.
            assert Thread.holdsLock(mAwSettingsLock);
            return mMixedContentMode == WebSettings.MIXED_CONTENT_COMPATIBILITY_MODE;
        }
        return false;
    }

    public boolean getOffscreenPreRaster() {
        synchronized (mAwSettingsLock) {
            return getOffscreenPreRasterLocked();
        }
    }

    @CalledByNative
    private boolean getOffscreenPreRasterLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mOffscreenPreRaster;
    }

    /**
     * Sets whether this WebView should raster tiles when it is offscreen but attached to window.
     *
     * <p>Turning this on can avoid rendering artifacts when animating an offscreen WebView
     * on-screen. In particular, insertVisualStateCallback requires this mode to function. Offscreen
     * WebViews in this mode uses more memory. Please follow these guidelines to limit memory usage:
     *
     * <ul>
     *   <li>Webview size should be not be larger than the device screen size.
     *   <li>Limit simple mode to a small number of webviews. Use it for visible webviews and
     *       webviews about to be animated to visible.
     * </ul>
     */
    public void setOffscreenPreRaster(boolean enabled) {
        synchronized (mAwSettingsLock) {
            if (enabled != mOffscreenPreRaster) {
                mOffscreenPreRaster = enabled;
                mEventHandler.runOnUiThreadBlockingAndLocked(
                        () -> updateOffscreenPreRasterOnUiThreadLocked());
            }
        }
    }

    public int getDisabledActionModeMenuItems() {
        synchronized (mAwSettingsLock) {
            return mDisabledMenuItems;
        }
    }

    public void setDisabledActionModeMenuItems(int menuItems) {
        synchronized (mAwSettingsLock) {
            if (mDisabledMenuItems != menuItems) {
                flushBackForwardCacheOnUiThreadLocked();
            }
            mDisabledMenuItems = menuItems;
        }
    }

    public boolean isWebSearchHandledByApp() {
        synchronized (mAwSettingsLock) {
            return mWebSearchHandledByApp;
        }
    }

    public void setWebSearchHandledByApp(boolean handledByApp) {
        synchronized (mAwSettingsLock) {
            mWebSearchHandledByApp = handledByApp;
        }
    }

    public void updateAcceptLanguages() {
        synchronized (mAwSettingsLock) {
            mEventHandler.runOnUiThreadBlockingAndLocked(
                    () -> updateRendererPreferencesOnUiThreadLocked());
        }
    }

    @CalledByNative
    private boolean supportsDoubleTapZoomLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mSupportZoom && mBuiltInZoomControls && mUseWideViewport;
    }

    private boolean supportsMultiTouchZoomLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mSupportZoom && mBuiltInZoomControls;
    }

    boolean supportsMultiTouchZoom() {
        synchronized (mAwSettingsLock) {
            return supportsMultiTouchZoomLocked();
        }
    }

    boolean shouldDisplayZoomControls() {
        synchronized (mAwSettingsLock) {
            return supportsMultiTouchZoomLocked() && mDisplayZoomControls;
        }
    }

    private int clipFontSize(int size) {
        if (size < MINIMUM_FONT_SIZE) {
            return MINIMUM_FONT_SIZE;
        } else if (size > MAXIMUM_FONT_SIZE) {
            return MAXIMUM_FONT_SIZE;
        }
        return size;
    }

    @CalledByNative
    private boolean getRecordFullDocument() {
        assert Thread.holdsLock(mAwSettingsLock);
        return AwContentsStatics.getRecordFullDocument();
    }

    @CalledByNative
    private void updateEverything() {
        synchronized (mAwSettingsLock) {
            updateEverythingLocked();
        }
    }

    @CalledByNative
    private void populateWebPreferences(long webPrefsPtr) {
        synchronized (mAwSettingsLock) {
            assert mNativeAwSettings != null;
            AwSettingsJni.get()
                    .populateWebPreferencesLocked(mNativeAwSettings, AwSettings.this, webPrefsPtr);
        }
    }

    private void updateInitialPageScaleOnUiThreadLocked() {
        assert mEventHandler.mHandler != null;
        ThreadUtils.assertOnUiThread();
        flushBackForwardCache();
        if (mNativeAwSettings != null) {
            AwSettingsJni.get().updateInitialPageScaleLocked(mNativeAwSettings, AwSettings.this);
        }
    }

    private void updateUserAgentOnUiThreadLocked() {
        assert mEventHandler.mHandler != null;
        ThreadUtils.assertOnUiThread();
        flushBackForwardCache();
        if (mNativeAwSettings != null) {
            AwSettingsJni.get().updateUserAgentLocked(mNativeAwSettings, AwSettings.this);
        }
    }

    private void updateWebkitPreferencesOnUiThreadLocked() {
        updateWebkitPreferencesOnUiThreadLocked(/* flushBackForwardCache= */ true);
    }

    private void updateWebkitPreferencesOnUiThreadLocked(boolean flushBackForwardCache) {
        assert mEventHandler.mHandler != null;
        ThreadUtils.assertOnUiThread();
        if (flushBackForwardCache) flushBackForwardCache();
        if (mNativeAwSettings != null) {
            AwSettingsJni.get().updateWebkitPreferencesLocked(mNativeAwSettings, AwSettings.this);
        }
    }

    private void updateRendererPreferencesOnUiThreadLocked() {
        assert mEventHandler.mHandler != null;
        ThreadUtils.assertOnUiThread();
        flushBackForwardCache();
        if (mNativeAwSettings != null) {
            AwSettingsJni.get().updateRendererPreferencesLocked(mNativeAwSettings, AwSettings.this);
        }
    }

    private void updateOffscreenPreRasterOnUiThreadLocked() {
        assert mEventHandler.mHandler != null;
        ThreadUtils.assertOnUiThread();
        flushBackForwardCache();
        if (mNativeAwSettings != null) {
            AwSettingsJni.get().updateOffscreenPreRasterLocked(mNativeAwSettings, AwSettings.this);
        }
    }

    private void updateWillSuppressErrorStateOnUiThreadLocked() {
        assert mEventHandler.mHandler != null;
        ThreadUtils.assertOnUiThread();
        flushBackForwardCache();
        if (mNativeAwSettings != null) {
            AwSettingsJni.get()
                    .updateWillSuppressErrorStateLocked(mNativeAwSettings, AwSettings.this);
        }
    }

    private void updateCookiePolicyOnUiThreadLocked() {
        assert mEventHandler.mHandler != null;
        ThreadUtils.assertOnUiThread();
        flushBackForwardCache();
        if (mNativeAwSettings != null) {
            AwSettingsJni.get().updateCookiePolicyLocked(mNativeAwSettings, AwSettings.this);
        }
    }

    private void updateAllowFileAccessOnUiThreadLocked() {
        assert mEventHandler.mHandler != null;
        ThreadUtils.assertOnUiThread();
        flushBackForwardCache();
        if (mNativeAwSettings != null) {
            AwSettingsJni.get().updateAllowFileAccessLocked(mNativeAwSettings, AwSettings.this);
        }
    }

    private void updateSpeculativeLoadingAllowedOnUiThreadLocked() {
        assert mEventHandler.mHandler != null;
        ThreadUtils.assertOnUiThread();
        if (mNativeAwSettings != null) {
            AwSettingsJni.get()
                    .updateSpeculativeLoadingAllowedLocked(mNativeAwSettings, AwSettings.this);
        }
    }

    private void updateDownloadFaviconsEnabledOnUiThreadLocked() {
        assert mEventHandler.mHandler != null;
        ThreadUtils.assertOnUiThread();
        if (mNativeAwSettings != null) {
            AwSettingsJni.get()
                    .updateDownloadFaviconsEnabledLocked(mNativeAwSettings, AwSettings.this);
        }
    }

    private void updateBackForwardCacheEnabledOnUiThreadLocked() {
        assert mEventHandler.mHandler != null;
        ThreadUtils.assertOnUiThread();
        if (mNativeAwSettings == null) return;
        AwSettingsJni.get().updateBackForwardCacheEnabledLocked(mNativeAwSettings, AwSettings.this);
    }

    private void updateBackForwardCacheSettingsTimeoutOnUiThreadLocked() {
        assert mEventHandler.mHandler != null;
        ThreadUtils.assertOnUiThread();
        if (mNativeAwSettings == null) return;
        AwSettingsJni.get()
                .updateBackForwardCacheSettingsTimeoutLocked(mNativeAwSettings, AwSettings.this);
    }

    private void updateBackForwardCacheSettingsMaxPagesInCacheOnUiThreadLocked() {
        assert mEventHandler.mHandler != null;
        ThreadUtils.assertOnUiThread();
        if (mNativeAwSettings == null) return;
        AwSettingsJni.get()
                .updateBackForwardCacheSettingsMaxPagesInCacheLocked(
                        mNativeAwSettings, AwSettings.this);
    }

    private void updateBackForwardCacheSettingsKeepForwardEntriesOnUiThreadLocked() {
        assert mEventHandler.mHandler != null;
        ThreadUtils.assertOnUiThread();
        if (mNativeAwSettings == null) return;
        AwSettingsJni.get()
                .updateBackForwardCacheSettingsKeepForwardEntriesLocked(
                        mNativeAwSettings, AwSettings.this);
    }

    private void updateGeolocationEnabledOnUiThreadLocked() {
        assert mEventHandler.mHandler != null;
        ThreadUtils.assertOnUiThread();
        if (mNativeAwSettings != null) {
            AwSettingsJni.get().updateGeolocationEnabledLocked(mNativeAwSettings, AwSettings.this);
        }
    }

    public void setEnterpriseAuthenticationAppLinkPolicyEnabled(boolean enabled) {
        synchronized (mAwSettingsLock) {
            mEventHandler.runOnUiThreadBlockingAndLocked(
                    () -> {
                        flushBackForwardCache();
                        if (mNativeAwSettings != null) {
                            AwSettingsJni.get()
                                    .setEnterpriseAuthenticationAppLinkPolicyEnabled(
                                            mNativeAwSettings, AwSettings.this, enabled);
                        }
                    });
        }
    }

    public boolean getEnterpriseAuthenticationAppLinkPolicyEnabled() {
        synchronized (mAwSettingsLock) {
            assert mNativeAwSettings != null;
            return AwSettingsJni.get()
                    .getEnterpriseAuthenticationAppLinkPolicyEnabled(
                            mNativeAwSettings, AwSettings.this);
        }
    }

    public void setWebViewIntegrityApiStatus(
            @MediaIntegrityApiStatus int defaultStatus,
            Map<String, @MediaIntegrityApiStatus Integer> permissionConfig) {
        synchronized (mAwSettingsLock) {
            mIntegrityApiStatusConfig.setApiAvailabilityRules(defaultStatus, permissionConfig);
        }
    }

    public @MediaIntegrityApiStatus int getWebViewIntegrityApiDefaultStatus() {
        synchronized (mAwSettingsLock) {
            return mIntegrityApiStatusConfig.getDefaultStatus();
        }
    }

    public Map<String, @MediaIntegrityApiStatus Integer> getWebViewIntegrityApiOverrideRules() {
        synchronized (mAwSettingsLock) {
            return mIntegrityApiStatusConfig.getOverrideRules();
        }
    }

    public @MediaIntegrityApiStatus int getWebViewIntegrityApiStatusForUri(Uri uri) {
        synchronized (mAwSettingsLock) {
            return mIntegrityApiStatusConfig.getStatusForUri(uri);
        }
    }

    public void setWebauthnSupport(@WebauthnMode int support) {
        synchronized (mAwSettingsLock) {
            if (support == WebauthnMode.BROWSER) {
                boolean hasPermission =
                        ContextUtils.getApplicationContext()
                                        .checkSelfPermission(
                                                android.Manifest.permission
                                                        .CREDENTIAL_MANAGER_SET_ORIGIN)
                                == android.content.pm.PackageManager.PERMISSION_GRANTED;
                RecordHistogram.recordBooleanHistogram(
                        "Android.WebView.Webauthn.BrowserModePermissionGranted", hasPermission);
            }
            if (mWebauthnMode != support) {
                mWebauthnMode = support;
                mEventHandler.updateWebkitPreferencesLocked();
                mEventHandler.runOnUiThreadBlockingAndLocked(
                        () -> {
                            if (mWebContents != null) {
                                WebauthnModeProvider.getInstance()
                                        .setWebauthnModeForWebContents(mWebContents, support);
                            }
                        });
            }
        }
    }

    @CalledByNative
    public @WebauthnMode int getWebauthnSupportLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        // TODO(crbug.com/40210253): Consider supporting a NOT_SUPPORTED case.
        return mWebauthnMode;
    }

    public int getWebauthnSupport() {
        synchronized (mAwSettingsLock) {
            return getWebauthnSupportLocked();
        }
    }

    /**
     * Set whether the shouldInterceptRequest API should include request cookies and accept response
     * cookies.
     */
    public void setIncludeCookiesOnIntercept(boolean includeCookiesOnIntercept) {
        synchronized (mAwSettingsLock) {
            this.mIncludeCookiesOnIntercept = includeCookiesOnIntercept;
        }
    }

    public boolean getIncludeCookiesOnIntercept() {
        synchronized (mAwSettingsLock) {
            return mIncludeCookiesOnIntercept;
        }
    }

    /**
     * Sets the hyperlink context menu item flags set on this AwSettings. By default, all items are
     * disabled.
     *
     * @param hyperlinkMenuItems A bitwise combination of flags from {@link
     *     HyperlinkContextMenuItems}.
     */
    public void setHyperlinkContextMenuItems(@HyperlinkContextMenuItems int hyperlinkMenuItems) {
        synchronized (mAwSettingsLock) {
            mHyperlinkContextMenuItems = hyperlinkMenuItems;
        }
    }

    /** Gets the hyperlink context menu item flags set on this AwSettings. */
    public @HyperlinkContextMenuItems int getHyperlinkContextMenuItems() {
        synchronized (mAwSettingsLock) {
            return mHyperlinkContextMenuItems;
        }
    }

    /**
     * Sets whether web graphics APIs (WebGL 1, WebGL 2 and WebGPU) are available to content in this
     * WebView. Defaults to true. Has no effect unless the WebViewWebGraphicsSwitchEnabled feature
     * is enabled.
     */
    public void setWebGraphicsEnabled(boolean enabled) {
        if (TRACE) Log.i(TAG, "setWebGraphicsEnabled=" + enabled);
        synchronized (mAwSettingsLock) {
            if (!AwFeatureMap.isEnabled(AwFeatures.WEBVIEW_WEB_GRAPHICS_SWITCH_ENABLED)) {
                return;
            }
            if (mWebGraphicsEnabled != enabled) {
                mWebGraphicsEnabled = enabled;
                mEventHandler.updateWebkitPreferencesLocked();
            }
        }
    }

    public boolean isWebGraphicsEnabled() {
        synchronized (mAwSettingsLock) {
            return isWebGraphicsEnabledLocked();
        }
    }

    @CalledByNative
    private boolean isWebGraphicsEnabledLocked() {
        assert Thread.holdsLock(mAwSettingsLock);
        return mWebGraphicsEnabled;
    }

    private void updateFontScaleLocked() {
        if (mTextZoomSetByEmbedder) {
            return;
        }

        float newFontScale =
                mAwContents.getProvidedContext().getResources().getConfiguration().fontScale;
        int newTextSizePercent = (int) (newFontScale * 100);
        if (mTextSizePercent != newTextSizePercent) {
            mTextSizePercent = newTextSizePercent;
            mEventHandler.updateWebkitPreferencesLocked();
        }
    }

    public void updateContext() {
        synchronized (mAwSettingsLock) {
            updateFontScaleLocked();
        }
    }

    @NativeMethods
    interface Natives {
        JniRawPtr<NativeAwSettings> init(AwSettings caller, WebContents webContents);

        void destroy(JniPtr<NativeAwSettings> self, AwSettings caller);

        AwSettings fromWebContents(WebContents webContents);

        void populateWebPreferencesLocked(
                JniPtr<NativeAwSettings> self, AwSettings caller, long webPrefsPtr);

        void resetScrollAndScaleState(JniPtr<NativeAwSettings> self, AwSettings caller);

        void updateEverythingLocked(JniPtr<NativeAwSettings> self, AwSettings caller);

        void updateInitialPageScaleLocked(JniPtr<NativeAwSettings> self, AwSettings caller);

        void updateUserAgentLocked(JniPtr<NativeAwSettings> self, AwSettings caller);

        void updateWebkitPreferencesLocked(JniPtr<NativeAwSettings> self, AwSettings caller);

        @JniType("std::string")
        String getDefaultUserAgent();

        AwUserAgentMetadata getDefaultUserAgentMetadata();

        void updateRendererPreferencesLocked(JniPtr<NativeAwSettings> self, AwSettings caller);

        void updateOffscreenPreRasterLocked(JniPtr<NativeAwSettings> self, AwSettings caller);

        void updateWillSuppressErrorStateLocked(JniPtr<NativeAwSettings> self, AwSettings caller);

        void updateCookiePolicyLocked(JniPtr<NativeAwSettings> self, AwSettings caller);

        void updateAllowFileAccessLocked(JniPtr<NativeAwSettings> self, AwSettings caller);

        void updateSpeculativeLoadingAllowedLocked(
                JniPtr<NativeAwSettings> self, AwSettings caller);

        void updateBackForwardCacheEnabledLocked(JniPtr<NativeAwSettings> self, AwSettings caller);

        void updateBackForwardCacheSettingsTimeoutLocked(
                JniPtr<NativeAwSettings> self, AwSettings caller);

        void updateBackForwardCacheSettingsMaxPagesInCacheLocked(
                JniPtr<NativeAwSettings> self, AwSettings caller);

        void updateBackForwardCacheSettingsKeepForwardEntriesLocked(
                JniPtr<NativeAwSettings> self, AwSettings caller);

        boolean isForceDarkApplied(JniPtr<NativeAwSettings> self, AwSettings caller);

        boolean prefersDarkFromTheme(JniPtr<NativeAwSettings> self, AwSettings caller);

        void setEnterpriseAuthenticationAppLinkPolicyEnabled(
                JniPtr<NativeAwSettings> self, AwSettings caller, boolean enabled);

        boolean getEnterpriseAuthenticationAppLinkPolicyEnabled(
                JniPtr<NativeAwSettings> self, AwSettings caller);

        void updateGeolocationEnabledLocked(JniPtr<NativeAwSettings> self, AwSettings caller);

        void updateDownloadFaviconsEnabledLocked(JniPtr<NativeAwSettings> self, AwSettings caller);

        void setShouldDownloadFaviconsGlobal();

        boolean getShouldDownloadFaviconsOnNavigation(JniPtr<NativeAwSettings> self);
    }
}
