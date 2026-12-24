// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview;

import static org.chromium.build.NullUtil.assertNonNull;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.ComponentCallbacks2;
import android.content.Context;
import android.content.Intent;
import android.content.res.Configuration;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Picture;
import android.graphics.Rect;
import android.net.Uri;
import android.net.http.SslCertificate;
import android.os.Build;
import android.os.Bundle;
import android.os.CancellationSignal;
import android.os.Handler;
import android.os.Message;
import android.os.SystemClock;
import android.text.TextUtils;
import android.util.Base64;
import android.util.DisplayMetrics;
import android.util.SparseArray;
import android.view.DragAndDropPermissions;
import android.view.DragEvent;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.PointerIcon;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewParent;
import android.view.ViewStructure;
import android.view.WindowInsets;
import android.view.WindowManager;
import android.view.accessibility.AccessibilityNodeProvider;
import android.view.animation.AnimationUtils;
import android.view.autofill.AutofillValue;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.textclassifier.TextClassifier;
import android.webkit.JavascriptInterface;
import android.webkit.WebViewClient;

import androidx.annotation.AnyThread;
import androidx.annotation.IntDef;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.annotation.VisibleForTesting;
import androidx.core.graphics.Insets;

import org.jni_zero.CalledByNative;
import org.jni_zero.CalledByNativeUnchecked;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.JniUniquePtr;
import org.jni_zero.NativeMethods;

import org.chromium.android_webview.AwDisplayCutoutController.Delegate;
import org.chromium.android_webview.common.AwFeatureMap;
import org.chromium.android_webview.common.AwFeatures;
import org.chromium.android_webview.common.AwSwitches;
import org.chromium.android_webview.common.Lifetime;
import org.chromium.android_webview.common.SafeModeActionIds;
import org.chromium.android_webview.common.SafeModeController;
import org.chromium.android_webview.gfx.AwDrawFnImpl;
import org.chromium.android_webview.gfx.AwPicture;
import org.chromium.android_webview.http_headers.AwHeaderInterceptorStore;
import org.chromium.android_webview.metrics.AwAutofillProviderSyntheticTrial;
import org.chromium.android_webview.metrics.AwOriginVisitLogger;
import org.chromium.android_webview.metrics.BackForwardCacheNotRestoredReason;
import org.chromium.android_webview.permission.AwGeolocationCallback;
import org.chromium.android_webview.permission.AwPermissionRequest;
import org.chromium.android_webview.renderer_priority.RendererPriority;
import org.chromium.android_webview.selection.SelectionActionMenuDelegateProvider;
import org.chromium.base.Callback;
import org.chromium.base.CommandLine;
import org.chromium.base.ContextUtils;
import org.chromium.base.LocaleUtils;
import org.chromium.base.Log;
import org.chromium.base.ObserverList;
import org.chromium.base.RequiredCallback;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TimeUtils;
import org.chromium.base.TraceEvent;
import org.chromium.base.lifetime.LifetimeAssert;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.task.AsyncTask;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.components.autofill.AutofillProvider;
import org.chromium.components.autofill.AutofillSelectionActionMenuDelegate;
import org.chromium.components.autofill.AutofillSelectionMenuItemHelper;
import org.chromium.components.content_capture.OnscreenContentProvider;
import org.chromium.components.embedder_support.application.ClassLoaderContextWrapperFactory;
import org.chromium.components.embedder_support.util.TouchEventFilter;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.embedder_support.util.WebResourceResponseInfo;
import org.chromium.components.navigation_interception.InterceptNavigationDelegate;
import org.chromium.components.origin_matcher.OriginMatcher;
import org.chromium.components.sensitive_content.SensitiveContentFeatures;
import org.chromium.components.stylus_handwriting.StylusWritingController;
import org.chromium.components.stylus_handwriting.StylusWritingSettingsState;
import org.chromium.components.url_formatter.UrlFormatter;
import org.chromium.components.zoom.ZoomConstants;
import org.chromium.content_public.browser.ChildProcessImportance;
import org.chromium.content_public.browser.ContentFeatureList;
import org.chromium.content_public.browser.ContentViewStatics;
import org.chromium.content_public.browser.GestureListenerManager;
import org.chromium.content_public.browser.GestureStateListener;
import org.chromium.content_public.browser.ImeAdapter;
import org.chromium.content_public.browser.ImeEventObserver;
import org.chromium.content_public.browser.JavaScriptCallback;
import org.chromium.content_public.browser.JavascriptInjector;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.MessagePayload;
import org.chromium.content_public.browser.MessagePayloadType;
import org.chromium.content_public.browser.MessagePort;
import org.chromium.content_public.browser.NavigationController;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.NavigationHistory;
import org.chromium.content_public.browser.NavigationResult;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.SmartClipProvider;
import org.chromium.content_public.browser.ViewEventSink;
import org.chromium.content_public.browser.Visibility;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.WebContentsAccessibility;
import org.chromium.content_public.browser.WebContentsInternals;
import org.chromium.content_public.browser.navigation_controller.LoadURLType;
import org.chromium.content_public.browser.navigation_controller.NavigationNotStartedReason;
import org.chromium.content_public.browser.navigation_controller.UserAgentOverrideOption;
import org.chromium.content_public.browser.selection.SelectionClient;
import org.chromium.content_public.browser.selection.SelectionPopupController;
import org.chromium.content_public.common.ContentUrlConstants;
import org.chromium.content_public.common.Referrer;
import org.chromium.device.gamepad.GamepadList;
import org.chromium.js_injection.mojom.DocumentInjectionTime;
import org.chromium.net.NetworkChangeNotifier;
import org.chromium.network.mojom.ReferrerPolicy;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.base.Clipboard;
import org.chromium.ui.base.IntentRequestTracker;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.base.ViewAndroidDelegate;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.display.DisplayAndroid;
import org.chromium.ui.display.DisplayAndroid.DisplayAndroidObserver;
import org.chromium.ui.dragdrop.DragAndDropPermissionsUtils;
import org.chromium.url.GURL;

import java.io.File;
import java.lang.annotation.Annotation;
import java.lang.ref.WeakReference;
import java.net.MalformedURLException;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Map.Entry;
import java.util.WeakHashMap;
import java.util.concurrent.Callable;
import java.util.concurrent.Executor;
import java.util.function.BiFunction;
import java.util.function.Consumer;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * Exposes the native AwContents class, and together these classes wrap the WebContents and Browser
 * components that are required to implement Android WebView API. This is the primary entry point
 * for the WebViewProvider implementation; it holds a 1:1 object relationship with application
 * WebView instances. (We define this class independent of the hidden WebViewProvider interfaces, to
 * allow continuous build &amp; test in the open source SDK-based tree).
 */
@Lifetime.WebView
@JNINamespace("android_webview")
public class AwContents implements SmartClipProvider {

    private static final String TAG = "AwContents";
    private static final boolean TRACE = false;
    private static final int NO_WARN = 0;
    private static final int WARN = 1;
    private static final String PRODUCT_VERSION = AwContentsStatics.getProductVersion();

    private static final String WEB_ARCHIVE_EXTENSION = ".mht";

    private static final int REQUEST_CODE_START = 1000;

    // Used to avoid enabling zooming in / out if resulting zooming will
    // produce little visible difference.
    private static final float ZOOM_CONTROLS_EPSILON = 0.007f;

    private static final double MIN_SCREEN_HEIGHT_PERCENTAGE_FOR_INTERSTITIAL = 0.7;

    private static final String SAMSUNG_WORKAROUND_BASE_URL = "email://";
    private static final int SAMSUNG_WORKAROUND_DELAY = 200;

    private static final Pattern BAD_HEADER_CHAR = Pattern.compile("[\u0000\r\n]");
    private static final String BAD_HEADER_MSG =
            "HTTP headers must not contain null, CR, or NL characters. ";
    public static final String PAGE_WORLD_NAME = "";
    private static final int MAX_JS_WORLDS = 1 << 29;

    private static int sLastId;
    // Unique id given to each AwContents object, starting from 1.
    private final int mId;

    // Permit any number of slashes, since chromium seems to canonicalize bad values.
    private static final Pattern sFileAndroidAssetPattern =
            Pattern.compile("^file:/*android_(asset|res).*");

    // Matches a data URL that (may) have a valid fragment selector, pulling the fragment selector
    // out into a group. Such a URL must contain a single '#' character and everything after that
    // must be a valid DOM id.
    // DOM id grammar: https://www.w3.org/TR/1999/REC-html401-19991224/types.html#type-name
    private static final Pattern sDataURLWithSelectorPattern =
            Pattern.compile("^[^#]*(#[A-Za-z][A-Za-z0-9\\-_:.]*)$");

    private static final String CONSTRUCTOR_HISTOGRAM_NAME =
            "Android.WebView.AwContentsConstructorTime";

    private static class ForceAuxiliaryBitmapRendering {
        private static final boolean sResult = lazyCheck();

        private static boolean lazyCheck() {
            return !AwContentsJni.get().hasRequiredHardwareExtensions();
        }
    }

    // Used to record the UMA histogram Android.WebView.LoadDataWithBaseUrl.UrlScheme. Since these
    // values are persisted to logs, they should never be renumbered or reused.
    @VisibleForTesting
    @IntDef({
        UrlScheme.EMPTY,
        UrlScheme.UNKNOWN_SCHEME,
        UrlScheme.HTTP_SCHEME,
        UrlScheme.HTTPS_SCHEME,
        UrlScheme.FILE_SCHEME,
        UrlScheme.FTP_SCHEME,
        UrlScheme.DATA_SCHEME,
        UrlScheme.JAVASCRIPT_SCHEME,
        UrlScheme.ABOUT_SCHEME,
        UrlScheme.CHROME_SCHEME,
        UrlScheme.BLOB_SCHEME,
        UrlScheme.CONTENT_SCHEME,
        UrlScheme.INTENT_SCHEME,
        UrlScheme.FILE_ANDROID_ASSET_SCHEME
    })
    public @interface UrlScheme {
        int EMPTY = 0;
        int UNKNOWN_SCHEME = 1;
        int HTTP_SCHEME = 2;
        int HTTPS_SCHEME = 3;
        int FILE_SCHEME = 4;
        int FTP_SCHEME = 5;
        int DATA_SCHEME = 6;
        int JAVASCRIPT_SCHEME = 7;
        int ABOUT_SCHEME = 8;
        int CHROME_SCHEME = 9;
        int BLOB_SCHEME = 10;
        int CONTENT_SCHEME = 11;
        int INTENT_SCHEME = 12;
        int FILE_ANDROID_ASSET_SCHEME = 13; // Covers android_asset and android_res URLs
        int COUNT = 14;
    }

    // Used to record Android.WebView.UsedInPopupWindow.
    @IntDef({
        UsedInPopupWindow.NOT_IN_POPUP_WINDOW,
        UsedInPopupWindow.IN_POPUP_WINDOW,
        UsedInPopupWindow.UNKNOWN,
    })
    public @interface UsedInPopupWindow {
        int NOT_IN_POPUP_WINDOW = 0;
        int IN_POPUP_WINDOW = 1;
        int UNKNOWN = 2;
        int COUNT = 3;
    }

    // Used to record Android.WebView.WebContent.AdoptResult.
    // Since these values are persisted to logs, they should never be renumbered or reused
    @IntDef({
        AdoptResult.SUCCESS,
        AdoptResult.DESTROYED,
        AdoptResult.OLD_CONTAINER_ATTACHED,
        AdoptResult.NEW_CONTAINER_ATTACHED,
    })
    public @interface AdoptResult {
        int SUCCESS = 0;
        int DESTROYED = 1;
        int OLD_CONTAINER_ATTACHED = 2;
        // Obsolete: new container may already be attached (e.g. when startup is deferred).
        int NEW_CONTAINER_ATTACHED = 3;
        int COUNT = 4;
    }

    /**
     * WebKit hit test related data structure. These are used to implement getHitTestResult,
     * requestFocusNodeHref, requestImageRef methods in WebView. All values should be updated
     * together. The native counterpart is AwHitTestData.
     */
    public static class HitTestData {
        // Used in getHitTestResult.
        public int hitTestResultType;
        public String hitTestResultExtraData;

        // Used in requestFocusNodeHref (all three) and requestImageRef (only imgSrc).
        public String href;
        public String anchorText;
        public String imgSrc;
    }

    /**
     * Interface that consumers of {@link AwContents} must implement to allow the proper dispatching
     * of view methods through the containing view.
     */
    public interface InternalAccessDelegate extends ViewEventSink.InternalAccessDelegate {
        /**
         * @see View#overScrollBy(int, int, int, int, int, int, int, int, boolean);
         */
        void overScrollBy(
                int deltaX,
                int deltaY,
                int scrollX,
                int scrollY,
                int scrollRangeX,
                int scrollRangeY,
                int maxOverScrollX,
                int maxOverScrollY,
                boolean isTouchEvent);

        /**
         * @see View#scrollTo(int, int)
         */
        void super_scrollTo(int scrollX, int scrollY);

        /**
         * @see View#setMeasuredDimension(int, int)
         */
        void setMeasuredDimension(int measuredWidth, int measuredHeight);

        /**
         * @see View#getScrollBarStyle()
         */
        int super_getScrollBarStyle();

        /**
         * @see View#startActivityForResult(Intent, int)
         */
        void super_startActivityForResult(Intent intent, int requestCode);

        /**
         * @see View#onConfigurationChanged(Configuration)
         */
        void super_onConfigurationChanged(Configuration newConfig);
    }

    /**
     * Class to support the creation of the content client factory happening externally while still
     * maintaining 1:1 ownership within AwContents.
     */
    public interface AwContentsClientFactory {
        AwContentsClient create(AwContents awContents);
    }

    /**
     * Class to facilitate dependency injection. Subclasses by test code to provide mock versions of
     * certain AwContents dependencies.
     */
    public static class DependencyFactory {
        public AwLayoutSizer createLayoutSizer() {
            return new AwLayoutSizer();
        }

        public AwScrollOffsetManager createScrollOffsetManager(
                AwScrollOffsetManager.Delegate delegate) {
            return new AwScrollOffsetManager(delegate);
        }

        public AwSettings createAwSettings(
                AwContents awContents,
                boolean isAccessFromFileUrlsGrantedByDefault,
                boolean supportsLegacyQuirks,
                boolean allowEmptyDocumentPersistence,
                boolean allowGeolocationOnInsecureOrigins,
                boolean doNotUpdateSelectionOnMutatingSelectionRange) {
            return new AwSettings(
                    awContents,
                    isAccessFromFileUrlsGrantedByDefault,
                    supportsLegacyQuirks,
                    allowEmptyDocumentPersistence,
                    allowGeolocationOnInsecureOrigins,
                    doNotUpdateSelectionOnMutatingSelectionRange);
        }
    }

    /** Visual state callback, see {@link #insertVisualStateCallback} for details. */
    @VisibleForTesting
    public abstract static class VisualStateCallback {
        /**
         * @param requestId the id passed to {@link AwContents#insertVisualStateCallback} which can
         *     be used to match requests with the corresponding callbacks.
         */
        public abstract void onComplete(long requestId);
    }

    @JniType("::android_webview::AwContents")
    interface NativeAwContents extends JniTypeToken {}

    // Owned by mDestroyConsumer, which destroys it on destroyNatives() or when this is GC'ed.
    private @Nullable JniUniquePtr<NativeAwContents> mNativeAwContents;
    private AwBrowserContext mBrowserContext;
    private @Nullable AwDownloadHandler mDownloadHandler;
    private ViewGroup mContainerView;
    private volatile ViewGroup mPrimaryContainerView;
    private AwDrawFnImpl mDrawFunctor;
    private Context mContext;
    private final int mAppTargetSdkVersion;
    private AwViewAndroidDelegate mViewAndroidDelegate;
    private WindowAndroidWrapper mWindowAndroid;
    private WebContents mWebContents;
    private final AwHeaderInterceptorStore mHeaderInterceptorStore =
            new AwHeaderInterceptorStore(this::supplyNativeHeaderInterceptorStore);
    private final AwMediaCaptureController mMediaCaptureController =
            new AwMediaCaptureController(this::supplyNativeMediaCaptureController);
    private ViewEventSink mViewEventSink;
    private WebContentsInternalsHolder mWebContentsInternalsHolder;
    private NavigationController mNavigationController;
    private final AwContentsClient mContentsClient;
    private final AwNavigationClient mNavigationClient = new AwNavigationClient();
    private AwWebContentsObserver mWebContentsObserver;
    private final AwContentsClientBridge mContentsClientBridge;
    private final AwWebContentsDelegateAdapter mWebContentsDelegate;
    private AwActionModeCallback mAwActionModeCallback;
    private @Nullable Consumer<GoogleAccountsEvent> mGoogleAccountsCallback;
    private String mGoogleAccountsGaiaId = "";
    private final ShouldInterceptRequestMediator mShouldInterceptRequestMediator;
    private final AwContentsIoThreadClient mIoThreadClient;
    private final InterceptNavigationDelegateImpl mInterceptNavigationDelegate;
    private InternalAccessDelegate mCurrentInternalAccessAdapter;
    private InternalAccessDelegate mPrimaryInternalAccessAdapter;
    private final AwDrawFnImpl.DrawFnAccess mDrawFnAccess;
    private final AwLayoutSizer mLayoutSizer;
    private final AwZoomControls mZoomControls;
    private final AwScrollOffsetManager mScrollOffsetManager;
    private final AwOverScrollHelper mOverScrollHelper;
    private final DisplayAndroidObserver mDisplayObserver;
    private @Nullable DisplayAndroid mObservedDisplay;
    private final AwPasswordEchoSettingController mPasswordEchoSettingController;
    // This can be accessed on any thread after construction. See AwContentsIoThreadClient.
    private final AwSettings mSettings;
    private final ScrollAccessibilityHelper mScrollAccessibilityHelper;

    private final ObserverList<PopupTouchHandleDrawable> mTouchHandleDrawables =
            new ObserverList<>();

    private boolean mIsPaused;
    private boolean mIsViewVisible;
    private boolean mIsWindowVisible;
    private boolean mIsAttachedToWindow;
    private long mPreferredFrameIntervalNanos;

    // Visibility state of |mWebContents|.
    private boolean mIsContentVisible;
    private boolean mIsUpdateVisibilityTaskPending;
    private final Runnable mUpdateVisibilityRunnable;
    @Nullable private InvalidateListener mInvalidateListener;
    @Nullable private AwWebSurface mWebSurface;

    private final SparseArray<WindowAndroid.IntentCallback> mOutstandingIntents =
            new SparseArray<>();
    private int mNextRequestCode = REQUEST_CODE_START;

    /**
     * Set to true if there is ever a call to {@link AwContents#getBrowserContextForPublicApi()}.
     * This flag is primarily used to prevent setting a new browser context via. {@link
     * AwContents#setBrowserContextForPublicApi(AwBrowserContext)} after it has been retrieved
     * externally.
     */
    private boolean mBrowserContextAccessed;

    /**
     * Set to true if the browser context has ever been set explicitly via. {@link
     * AwContents#setBrowserContextForPublicApi(AwBrowserContext)}.
     */
    private boolean mBrowserContextSetExplicitly;

    /** Set to true if {@link AwContents#evaluateJavaScript(String, Callback)} has been called. */
    private boolean mHasEvaluatedJavascript;

    @VisibleForTesting public static final long FUNCTOR_RECLAIM_DELAY_MS = 10000;
    private static final long CURRENTLY_VISIBLE = -1;
    private long mLastWindowVisibleTime = -1;
    private boolean mHasPendingReclaimTask;
    private BiFunction<Runnable, Long, Void> mPostDelayedTaskForTesting;

    private @RendererPriority int mRendererPriority;
    private boolean mRendererPriorityWaivedWhenNotVisible;

    protected Bitmap mFavicon;
    private boolean mHasRequestedVisitedHistoryFromClient;
    // Whether this WebView is a popup.
    private boolean mIsPopupWindow;

    // The base background color, i.e. not accounting for any CSS body from the current page.
    private int mBaseBackgroundColor = Color.WHITE;

    // Did background set by developer, now used for dark mode.
    private boolean mDidInitBackground;

    // Must call AwContentsJni.get().updateLastHitTestData first to update this before use.
    private final HitTestData mPossiblyStaleHitTestData = new HitTestData();

    private final @Nullable DefaultVideoPosterRequestHandler mDefaultVideoPosterRequestHandler;

    // Bound method for supplying Picture instances to the AwContentsClient. Will be null if the
    // picture listener API has not yet been enabled, or if it is using invalidation-only mode.
    private Callable<Picture> mPictureListenerContentProvider;

    private boolean mContainerViewFocused;
    private boolean mWindowFocused;

    private boolean mRestrictJavascriptInterface;

    // These come from the compositor and are updated synchronously (in contrast to the values in
    // RenderCoordinates, which are updated at end of every frame).
    private float mPageScaleFactor = 1.0f;
    private float mMinPageScaleFactor = 1.0f;
    private float mMaxPageScaleFactor = 1.0f;
    private float mContentWidthDip;
    private float mContentHeightDip;

    private AwPdfExporter mAwPdfExporter;

    private AwViewMethods mCurrentAwViewMethods;
    private final AwViewMethods mPrimaryAwViewMethods;
    @Nullable private FullScreenState mFullScreenState;
    @Nullable private Callback<Boolean> mFullscreenListener;

    // True when this AwContents has been destroyed.
    // Do not use directly, call isDestroyed() instead.
    private boolean mIsDestroyed;

    private AutofillProvider mAutofillProvider;

    private static String sCurrentLocales = "";

    // A holder of objects passed from WebContents and should be owned by AwContents that may
    // have direct or indirect reference back to WebView. They are used internally by
    // WebContents but all the references can create a new gc root that can keep WebView
    // instances from being freed when they are detached from view tree, hence lead to
    // memory leak. To avoid the issue, it is possible to use |WebContents.setInternalHolder|
    // to move the holder of those internal objects to AwContents. Note that they are still
    // used by WebContents, and AwContents doesn't have to know what's inside the holder.
    private WebContentsInternals mWebContentsInternals;

    private JavascriptInjector mJavascriptInjector;

    private OnscreenContentProvider mOnscreenContentProvider;

    private final AwDisplayCutoutController mDisplayCutoutController;
    private final AwDisplayModeController mDisplayModeController;
    private final AwTopInsetsController mTopInsetsController;
    private final Rect mCachedSafeAreaRect = new Rect();
    private AwDarkMode mAwDarkMode;

    private final StylusWritingController mStylusWritingController;

    // Permissions are requested on a drop event, and are released when another drag starts
    // (drag-started event) or when the current page navigates to a new URL.
    private DragAndDropPermissions mDragAndDropPermissions;

    // Storing the mapping of world name -> world ID for this webview.
    private final Map<String, Integer> mJsWorldNameIds;

    private static class WebContentsInternalsHolder implements WebContents.InternalsHolder {
        private final WeakReference<AwContents> mAwContentsRef;

        private WebContentsInternalsHolder(AwContents awContents) {
            mAwContentsRef = new WeakReference<>(awContents);
        }

        @Override
        public void set(WebContentsInternals internals) {
            AwContents awContents = mAwContentsRef.get();
            if (awContents == null) {
                throw new IllegalStateException("AwContents should be available at this time");
            }
            awContents.mWebContentsInternals = internals;
        }

        @Override
        public WebContentsInternals get() {
            AwContents awContents = mAwContentsRef.get();
            return awContents == null ? null : awContents.mWebContentsInternals;
        }

        public boolean weakRefCleared() {
            return mAwContentsRef.get() == null;
        }
    }

    private static final class AwContentsDestroyConsumer implements Consumer<Boolean> {
        private final JniUniquePtr<NativeAwContents> mNativeAwContents;
        private final List<JniRawPtr<?>> mSafePointers;
        // Hold onto a reference to the window (via its wrapper), so that it is not destroyed
        // until we are done here.
        private WindowAndroidWrapper mWindowAndroid;

        private AwContentsDestroyConsumer(
                JniUniquePtr<NativeAwContents> nativeAwContents,
                WindowAndroidWrapper windowAndroid,
                List<JniRawPtr<?>> safePointers) {
            mNativeAwContents = nativeAwContents;
            mWindowAndroid = windowAndroid;
            mSafePointers = safePointers;
            mWindowAndroid.incrementRefFromDestroyRunnable();
        }

        public void updateWindowAndroid(WindowAndroidWrapper newWindowAndroid) {
            mWindowAndroid.decrementRefFromDestroyRunnable();
            mWindowAndroid = newWindowAndroid;
            mWindowAndroid.incrementRefFromDestroyRunnable();
        }

        @Override
        public void accept(Boolean isExplicitCleanup) {
            if (!isExplicitCleanup) {
                TraceEvent.instant("CleanupReference.garbageCollection.AwContents");
                // Java peers are already unreachable, so ~AwContents() will see null weak refs.
                releaseSafePointers();
            }
            mNativeAwContents.destroy();
            releaseSafePointers();
            mWindowAndroid.decrementRefFromDestroyRunnable();
        }

        private void releaseSafePointers() {
            for (JniRawPtr<?> ptr : mSafePointers) {
                ptr.release();
            }
            mSafePointers.clear();
        }
    }

    void registerSafePointer(@Nullable JniRawPtr<?> ptr) {
        if (ptr != null && mSafePointers != null) {
            mSafePointers.add(ptr);
        }
    }

    void unregisterSafePointer(@Nullable JniRawPtr<?> ptr) {
        if (ptr != null && mSafePointers != null) {
            mSafePointers.remove(ptr);
        }
    }

    private class FullScreenState {
        private final FullScreenView mFullScreenView;
        private final boolean mWasContainerViewFocused;
        private final int mScrollX;
        private final int mScrollY;

        private FullScreenState() {
            mWasContainerViewFocused = mContainerView.isFocused();
            mScrollX = mScrollOffsetManager.getScrollX();
            mScrollY = mScrollOffsetManager.getScrollY();

            // In fullscreen mode FullScreenView owns the AwViewMethodsImpl and AwContents
            // a NullAwViewMethods.
            mFullScreenView = new FullScreenView(mContext, mCurrentAwViewMethods, AwContents.this);
            mFullScreenView.setFocusable(true);
            mFullScreenView.setFocusableInTouchMode(true);
            if (mWasContainerViewFocused) {
                mFullScreenView.requestFocus();
            }
        }

        private void enterFullScreen() {
            // Detach to tear down the GL functor if this is still associated with the old
            // container view. It will be recreated during the next call to onDraw attached to
            // the new container view.
            getViewMethods().onDetachedFromWindow();

            mCurrentAwViewMethods =
                    new NullAwViewMethods(
                            AwContents.this, mCurrentInternalAccessAdapter, mContainerView);

            // Associate this AwContents with the FullScreenView. Skip passing size of
            // FullScreenView down: FullScreenView is newly created and detached so has initial size
            // 0x0 before layout. Avoid this temporary resize to 0x0 which can cause flickers and
            // sometimes layout problems in the web page.
            setInternalAccessAdapter(mFullScreenView.getInternalAccessAdapter());
            setContainerView(mFullScreenView, /* keepCurrentSize= */ true);
        }

        private void exitFullScreen() {
            // Detach to tear down the GL functor if this is still associated with the old
            // container view. It will be recreated during the next call to onDraw attached to
            // the new container view.
            mPrimaryAwViewMethods.onDetachedFromWindow();

            // Swap the view delegates. In embedded mode the FullScreenView owns a
            // NullAwViewMethods and AwContents the AwViewMethodsImpl.
            mFullScreenView.setAwViewMethods(
                    new NullAwViewMethods(
                            AwContents.this,
                            mFullScreenView.getInternalAccessAdapter(),
                            mFullScreenView));
            mCurrentAwViewMethods = mPrimaryAwViewMethods;
            setInternalAccessAdapter(mPrimaryInternalAccessAdapter);
            setContainerView(mPrimaryContainerView, /* keepCurrentSize= */ false);

            // Return focus to the WebView.
            if (mWasContainerViewFocused) {
                mContainerView.requestFocus();
            }

            if (!isDestroyed(NO_WARN)) {
                AwContentsJni.get()
                        .restoreScrollAfterTransition(mNativeAwContents, mScrollX, mScrollY);
            }
        }

        private View getFullScreenView() {
            return mFullScreenView;
        }
    }

    // Reference to the active mNativeAwContents pointer while it is active use
    // (ie before it is destroyed).
    private CleanupReference mCleanupReference;
    private AwContentsDestroyConsumer mDestroyConsumer;
    private @Nullable List<JniRawPtr<?>> mSafePointers;

    @AnyThread
    public void onWebViewClientUpdated(WebViewClient client) {
        mShouldInterceptRequestMediator.onWebViewClientUpdated(client);
    }

    // --------------------------------------------------------------------------------------------
    private class AwContentsShouldInterceptRequestMediator extends ShouldInterceptRequestMediator {
        // All methods are called on the background thread.

        @Override
        public void shouldInterceptRequest(
                AwWebResourceRequest request, WebResponseCallback callback) {
            String url = request.getUrl();
            WebResourceResponseInfo webResourceResponseInfo;
            callback.setAwContentsClient(mContentsClient);
            if (mDefaultVideoPosterRequestHandler != null) {
                // Return the response directly if the url is default video poster url.
                webResourceResponseInfo =
                        mDefaultVideoPosterRequestHandler.shouldInterceptRequest(url);
                if (webResourceResponseInfo != null) {
                    callback.intercept(webResourceResponseInfo);
                    return;
                }
            }

            webResourceResponseInfo = mContentsClient.shouldInterceptRequest(request);
            callback.intercept(webResourceResponseInfo);
        }
    }

    // --------------------------------------------------------------------------------------------
    // When the navigation is for a newly created WebView (i.e. a popup), intercept the navigation
    // here for implementing shouldOverrideUrlLoading. This is to send the shouldOverrideUrlLoading
    // callback to the correct WebViewClient that is associated with the WebView.
    // Otherwise, use this delegate only to post onPageStarted messages.
    //
    // We are not using WebContentsObserver.didStartLoading because of stale URLs, out of order
    // onPageStarted's and double onPageStarted's.
    //
    private class InterceptNavigationDelegateImpl extends InterceptNavigationDelegate {
        @Override
        public void shouldIgnoreNavigation(
                NavigationHandle navigationHandle,
                GURL escapedUrl,
                boolean hiddenCrossFrame,
                boolean isSandboxedFrame,
                boolean shouldRunAsync,
                RequiredCallback<Boolean> resultCallback) {
            // The shouldOverrideUrlLoading call might have resulted in posting messages to the
            // UI thread. Using sendMessage here (instead of calling onPageStarted directly)
            // will allow those to run in order.
            if (!AwComputedFlags.pageStartedOnCommitEnabled(
                    navigationHandle.isRendererInitiated())) {
                GURL url =
                        navigationHandle.getBaseUrlForDataUrl().isEmpty()
                                ? navigationHandle.getUrl()
                                : navigationHandle.getBaseUrlForDataUrl();
                mContentsClient.getCallbackHelper().postOnPageStarted(url.getPossiblyInvalidSpec());
            }
            resultCallback.onResult(false);
        }
    }

    // --------------------------------------------------------------------------------------------
    private class AwLayoutSizerDelegate implements AwLayoutSizer.Delegate {
        @Override
        public void requestLayout() {
            ViewUtils.requestLayout(
                    mContainerView, "AwContents.AwLayoutSizerDelegate.requestLayout");
        }

        @Override
        public void setMeasuredDimension(int measuredWidth, int measuredHeight) {
            mCurrentInternalAccessAdapter.setMeasuredDimension(measuredWidth, measuredHeight);
        }

        @Override
        public boolean isLayoutParamsHeightWrapContent() {
            return mContainerView.getLayoutParams() != null
                    && (mContainerView.getLayoutParams().height
                            == ViewGroup.LayoutParams.WRAP_CONTENT);
        }

        @Override
        public void setForceZeroLayoutHeight(boolean forceZeroHeight) {
            getSettings().setForceZeroLayoutHeight(forceZeroHeight);
        }
    }

    // --------------------------------------------------------------------------------------------
    private class AwScrollOffsetManagerDelegate implements AwScrollOffsetManager.Delegate {
        @Override
        public void overScrollContainerViewBy(
                int deltaX,
                int deltaY,
                int scrollX,
                int scrollY,
                int scrollRangeX,
                int scrollRangeY,
                boolean isTouchEvent) {
            mCurrentInternalAccessAdapter.overScrollBy(
                    deltaX,
                    deltaY,
                    scrollX,
                    scrollY,
                    scrollRangeX,
                    scrollRangeY,
                    0,
                    0,
                    isTouchEvent);
        }

        @Override
        public void scrollContainerViewTo(int x, int y) {
            try {
                mCurrentInternalAccessAdapter.super_scrollTo(x, y);
            } catch (Throwable e) {
                AwThreadUtils.postToCurrentLooper(
                        () -> {
                            Log.e(
                                    TAG,
                                    "The following exception was raised by scrollContainerViewTo:");
                            throw e;
                        });
            }
        }

        @Override
        public void scrollNativeTo(int x, int y) {
            if (!isDestroyed(NO_WARN)) {
                AwContentsJni.get().scrollTo(mNativeAwContents, x, y);
            }
        }

        @Override
        public void smoothScroll(int targetX, int targetY, long durationMs) {
            if (!isDestroyed(NO_WARN)) {
                AwContentsJni.get().smoothScroll(mNativeAwContents, targetX, targetY, durationMs);
            }
        }

        @Override
        public int getContainerViewScrollX() {
            return mContainerView.getScrollX();
        }

        @Override
        public int getContainerViewScrollY() {
            return mContainerView.getScrollY();
        }

        @Override
        public void invalidate() {
            postInvalidate(false);
        }

        @Override
        public void cancelFling() {
            mWebContents.getEventForwarder().cancelFling(SystemClock.uptimeMillis(), false);
        }

        @Override
        public int getBottomViewportInset() {
            return mDisplayCutoutController.getBottomImeInset();
        }
    }

    // --------------------------------------------------------------------------------------------
    private class AwGestureStateListener extends GestureStateListener {
        @Override
        public void onPinchStarted() {
            // While it's possible to re-layout the view during a pinch gesture, the effect is very
            // janky (especially that the page scale update notification comes from the renderer
            // main thread, not from the impl thread, so it's usually out of sync with what's on
            // screen). It's also quite expensive to do a re-layout, so we simply postpone
            // re-layout for the duration of the gesture. This is compatible with what
            // WebViewClassic does.
            mLayoutSizer.freezeLayoutRequests();
        }

        @Override
        public void onPinchEnded() {
            mLayoutSizer.unfreezeLayoutRequests();
        }

        @Override
        public void onScrollUpdateGestureConsumed() {
            if (AwFeatureMap.isEnabled(AwFeatures.WEBVIEW_INVOKE_ZOOM_PICKER_ON_GSU)) {
                mZoomControls.invokeZoomPicker();
            }
        }

        @Override
        public void onScrollStarted(int scrollOffsetY, int scrollExtentY, boolean isDirectionUp) {
            if (!AwFeatureMap.isEnabled(AwFeatures.WEBVIEW_INVOKE_ZOOM_PICKER_ON_GSU)) {
                // This needs to be paired with call to setAutoDismissed(true) and a call to invoke
                // zoom picker, so that a delayed hide task is posted by android. This is happening
                // on scroll end below.
                mZoomControls.setAutoDismissed(false);
            }
            mZoomControls.invokeZoomPicker();
            mScrollAccessibilityHelper.setIsInAScroll(true);
        }

        @Override
        public void onScrollEnded(int scrollOffsetY, int scrollExtentY) {
            if (!AwFeatureMap.isEnabled(AwFeatures.WEBVIEW_INVOKE_ZOOM_PICKER_ON_GSU)) {
                mZoomControls.setAutoDismissed(true);
                // A call to invoke is required so that a delayed hide task can be posted by
                // android.
                mZoomControls.invokeZoomPicker();
            }
            mScrollAccessibilityHelper.setIsInAScroll(false);
        }

        @Override
        public void onScaleLimitsChanged(float minPageScaleFactor, float maxPageScaleFactor) {
            mZoomControls.updateZoomControls();
        }
    }

    // --------------------------------------------------------------------------------------------
    private class AwComponentCallbacks implements ComponentCallbacks2 {
        @Override
        public void onTrimMemory(final int level) {
            AwContents.this.onTrimMemory(level);
        }

        @Override
        public void onLowMemory() {}

        @Override
        public void onConfigurationChanged(Configuration configuration) {
            updateDefaultLocale();
        }
    }

    // --------------------------------------------------------------------------------------------
    private class AwDisplayAndroidObserver implements DisplayAndroidObserver {
        @Override
        public void onRotationChanged(int rotation) {}

        @Override
        public void onDIPScaleChanged(float dipScale) {
            if (TRACE) Log.i(TAG, "%s onDIPScaleChanged dipScale=%f", this, dipScale);

            AwContentsJni.get().setDipScale(mNativeAwContents, dipScale);
            mLayoutSizer.setDipScale(dipScale);
            mSettings.setDipScale(dipScale);
            if (AwFeatureMap.isEnabled(
                    AwFeatures.WEBVIEW_UPDATE_DISPLAY_OBSERVER_ON_DISPLAY_CHANGES)) {
                postInvalidate(false);
            }
        }
    }

    private void updateDisplayObserver() {
        if (!AwFeatureMap.isEnabled(
                AwFeatures.WEBVIEW_UPDATE_DISPLAY_OBSERVER_ON_DISPLAY_CHANGES)) {
            return;
        }
        if (!mIsAttachedToWindow || mWindowAndroid == null) return;
        DisplayAndroid display = mWindowAndroid.getWindowAndroid().getDisplay();
        if (display == mObservedDisplay) return;

        if (mObservedDisplay != null) {
            mObservedDisplay.removeObserver(mDisplayObserver);
        }
        mObservedDisplay = display;
        mObservedDisplay.addObserver(mDisplayObserver);
        mDisplayObserver.onDIPScaleChanged(display.getDipScale());
    }

    // --------------------------------------------------------------------------------------------
    /**
     * @param browserContext the browsing context to associate this view contents with.
     * @param containerView the view-hierarchy item this object will be bound to.
     * @param context the context to use, usually containerView.getContext().
     * @param internalAccessAdapter to access private methods on containerView.
     * @param drawFnAccess to access the draw functor provided by the WebView.
     * @param clientFactory will create the AwContentsClient which receives callbacks.
     */
    public AwContents(
            AwBrowserContext browserContext,
            ViewGroup containerView,
            Context context,
            InternalAccessDelegate internalAccessAdapter,
            AwDrawFnImpl.DrawFnAccess drawFnAccess,
            AwContentsClientFactory clientFactory) {
        this(
                browserContext,
                containerView,
                context,
                internalAccessAdapter,
                drawFnAccess,
                clientFactory,
                new DependencyFactory());
    }

    /**
     * This version of the constructor is used in test code to inject test versions of the classes
     * that this class depends on.
     *
     * @param browserContext the browsing context to associate this view contents with.
     * @param containerView the view-hierarchy item this object will be bound to.
     * @param context the context to use, usually containerView.getContext().
     * @param internalAccessAdapter to access private methods on containerView.
     * @param drawFnAccess to access the draw functor provided by the WebView.
     * @param clientFactory will create the AwContentsClient which receives callbacks.
     * @param dependencyFactory an instance of the DependencyFactory used to provide instances of
     *     classes that this class depends on.
     */
    public AwContents(
            AwBrowserContext browserContext,
            ViewGroup containerView,
            Context context,
            InternalAccessDelegate internalAccessAdapter,
            AwDrawFnImpl.DrawFnAccess drawFnAccess,
            AwContentsClientFactory clientFactory,
            DependencyFactory dependencyFactory) {
        this(
                browserContext,
                containerView,
                context,
                internalAccessAdapter,
                drawFnAccess,
                clientFactory,
                /* onSettingsCreated= */ null,
                dependencyFactory);
    }

    /**
     * @param browserContext the browsing context to associate this view contents with.
     * @param containerView the view-hierarchy item this object will be bound to.
     * @param context the context to use, usually containerView.getContext().
     * @param internalAccessAdapter to access private methods on containerView.
     * @param drawFnAccess to access the draw functor provided by the WebView.
     * @param clientFactory will create the AwContentsClient which receives callbacks.
     * @param onSettingsCreated optional callback invoked immediately after AwSettings is created,
     *     before containerView is interacted with.
     * @param dependencyFactory an instance of the DependencyFactory used to provide instances of
     *     classes that this class depends on.
     */
    public AwContents(
            AwBrowserContext browserContext,
            ViewGroup containerView,
            Context context,
            InternalAccessDelegate internalAccessAdapter,
            AwDrawFnImpl.DrawFnAccess drawFnAccess,
            AwContentsClientFactory clientFactory,
            @Nullable Callback<AwSettings> onSettingsCreated,
            DependencyFactory dependencyFactory) {
        assert browserContext != null;
        long startTime = SystemClock.uptimeMillis();
        sLastId += 1;
        mId = sLastId;
        mJsWorldNameIds = new HashMap<>();
        mJsWorldNameIds.put(PAGE_WORLD_NAME, 0);

        if (!browserContext.isDefaultAwBrowserContext()) {
            // The browser context has been explicitly set by the application.
            mBrowserContextSetExplicitly = true;
        }
        try (DualTraceEvent e1 = DualTraceEvent.scoped("AwContents.constructor")) {
            mBrowserContext = browserContext;

            // Immediately drain any prefetch requests that have been queued as soon as we have
            // the browser context.
            //
            // We will do this again at the end of the constructor in case any
            // prefetch requests have been queued during this constructor's execution.
            //
            // Longer term, and once the prefetch infra has been moved off of the UI thread,
            // we will be able to clean this up (see crbug.com/363939616), however
            // for now we need to attempt to clear the prefetch queue in multiple places.
            // TODO (crbug.com/363939616) Clean this up once prefetch infra supports bg thread.
            mBrowserContext.getPrefetchManager().executeQueuedPrefetchRequests();

            mTopInsetsController =
                    new AwTopInsetsController(
                            new AwTopInsetsController.Delegate() {
                                @Override
                                public void onTopInsetsLayoutChanged() {
                                    if (isDestroyed(NO_WARN)) return;
                                    AwContentsJni.get()
                                            .onTopControlsLayoutChanged(mNativeAwContents);
                                }

                                @Override
                                public void setTopVisualInset(int visualInset) {
                                    if (isDestroyed(NO_WARN)) return;
                                    AwContentsJni.get()
                                            .setTopControlsVisibleHeight(
                                                    mNativeAwContents, visualInset);
                                    // Draw in the frame that the app moves its bar in.
                                    postInvalidate(/* insideVSync= */ true);
                                }

                                @Override
                                public void setTouchOffsetY(int offsetY) {
                                    if (isDestroyed(NO_WARN)) return;
                                    mWebContents
                                            .getEventForwarder()
                                            .setCurrentTouchOffsetY(offsetY);
                                }
                            });
            mDisplayModeController =
                    new AwDisplayModeController(
                            new AwDisplayModeController.Delegate() {
                                @Override
                                public int getDisplayWidth() {
                                    WindowAndroid windowAndroid = mWindowAndroid.getWindowAndroid();
                                    return windowAndroid.getDisplay().getDisplayWidth();
                                }

                                @Override
                                public int getDisplayHeight() {
                                    WindowAndroid windowAndroid = mWindowAndroid.getWindowAndroid();
                                    return windowAndroid.getDisplay().getDisplayHeight();
                                }
                            },
                            containerView);
            mDisplayCutoutController =
                    new AwDisplayCutoutController(
                            new Delegate() {
                                @Override
                                public float getDipScale() {
                                    WindowAndroid windowAndroid = mWindowAndroid.getWindowAndroid();
                                    return windowAndroid.getDisplay().getDipScale();
                                }

                                @Override
                                public void setDisplayCutoutSafeArea(Insets insets) {
                                    if (mWebContents == null) return;
                                    mCachedSafeAreaRect.set(
                                            insets.left, insets.top, insets.right, insets.bottom);
                                    mWebContents.setDisplayCutoutSafeArea(mCachedSafeAreaRect);
                                }

                                @Override
                                public void bottomImeInsetChanged() {
                                    if (mWebContents != null
                                            && mWebContents.getRenderWidgetHostView() != null) {
                                        mWebContents
                                                .getRenderWidgetHostView()
                                                .onViewportInsetBottomChanged();
                                    }
                                }
                            },
                            containerView);
            mRendererPriority = RendererPriority.HIGH;
            mContext = context;
            mAppTargetSdkVersion = mContext.getApplicationInfo().targetSdkVersion;

            boolean isAccessFromFileUrlsGrantedByDefault =
                    mAppTargetSdkVersion < Build.VERSION_CODES.JELLY_BEAN;
            boolean areLegacyQuirksEnabled = mAppTargetSdkVersion < Build.VERSION_CODES.KITKAT;
            boolean allowEmptyDocumentPersistence = mAppTargetSdkVersion <= Build.VERSION_CODES.M;
            boolean allowGeolocationOnInsecureOrigins =
                    mAppTargetSdkVersion <= Build.VERSION_CODES.M;
            boolean doNotUpdateSelectionOnMutatingSelectionRange =
                    mAppTargetSdkVersion <= Build.VERSION_CODES.M;

            mSettings =
                    dependencyFactory.createAwSettings(
                            this,
                            isAccessFromFileUrlsGrantedByDefault,
                            areLegacyQuirksEnabled,
                            allowEmptyDocumentPersistence,
                            allowGeolocationOnInsecureOrigins,
                            doNotUpdateSelectionOnMutatingSelectionRange);

            if (mAppTargetSdkVersion < Build.VERSION_CODES.LOLLIPOP) {
                // Prior to Lollipop we always allowed third party cookies and mixed content.
                mSettings.setMixedContentMode(
                        android.webkit.WebSettings.MIXED_CONTENT_ALWAYS_ALLOW);
                mSettings.setAcceptThirdPartyCookies(true);
                mSettings.setZeroLayoutHeightDisablesViewportQuirk(true);
            }

            if (mAppTargetSdkVersion >= Build.VERSION_CODES.P) {
                mSettings.setCssHexAlphaColorEnabled(true);
                mSettings.setScrollTopLeftInteropEnabled(true);
            }

            if (mAppTargetSdkVersion >= Build.VERSION_CODES.KITKAT) {
                // On KK and above, favicons are automatically downloaded as the method
                // old apps use to enable that behavior is deprecated.
                AwSettings.setShouldDownloadFaviconsGlobal();
            }

            if (onSettingsCreated != null) {
                onSettingsCreated.onResult(mSettings);
            }

            updateDefaultLocale();

            // setWillNotDraw(false) is required since WebView draws its own contents using its
            // container view. If this is ever not the case we should remove this, as it removes
            // Android's gatherTransparentRegion optimization for the view.
            mContainerView = containerView;
            mPrimaryContainerView = containerView;
            mContainerView.setWillNotDraw(false);

            mPrimaryInternalAccessAdapter = internalAccessAdapter;
            mCurrentInternalAccessAdapter = mPrimaryInternalAccessAdapter;
            mDrawFnAccess = drawFnAccess;
            mContentsClient = clientFactory.create(this);
            mContentsClient
                    .getCallbackHelper()
                    .setCancelCallbackPoller(() -> AwContents.this.isDestroyed(NO_WARN));
            mPrimaryAwViewMethods = new AwViewMethodsImpl();
            mCurrentAwViewMethods = mPrimaryAwViewMethods;

            mLayoutSizer = dependencyFactory.createLayoutSizer();
            mLayoutSizer.setDelegate(new AwLayoutSizerDelegate());
            mWebContentsDelegate =
                    new AwWebContentsDelegateAdapter(
                            this, mContentsClient, mSettings, mContainerView);
            mContentsClientBridge =
                    new AwContentsClientBridge(
                            this, mContentsClient, AwContentsStatics.getClientCertLookupTable());
            mZoomControls = new AwZoomControls(this);
            mShouldInterceptRequestMediator = new AwContentsShouldInterceptRequestMediator();
            mIoThreadClient =
                    new AwContentsIoThreadClientImpl(
                            mSettings,
                            mContentsClient,
                            mShouldInterceptRequestMediator,
                            () -> mBrowserContext.getCookieManager().acceptCookie());
            mInterceptNavigationDelegate = new InterceptNavigationDelegateImpl();
            mDisplayObserver = new AwDisplayAndroidObserver();
            mPasswordEchoSettingController = new AwPasswordEchoSettingController(mSettings);
            mUpdateVisibilityRunnable = () -> updateWebContentsVisibility();

            AwSettings.ZoomSupportChangeListener zoomListener =
                    (supportsDoubleTapZoom, supportsMultiTouchZoom) -> {
                        if (isDestroyed(NO_WARN)) return;
                        GestureListenerManager gestureManager =
                                GestureListenerManager.fromWebContents(mWebContents);
                        gestureManager.updateDoubleTapSupport(supportsDoubleTapZoom);
                        gestureManager.updateMultiTouchZoomSupport(supportsMultiTouchZoom);
                    };
            mSettings.setZoomListener(zoomListener);
            if (AwFeatureMap.isEnabled(AwFeatures.WEBVIEW_IGNORE_DEFAULT_VIDEO_POSTER)) {
                mDefaultVideoPosterRequestHandler = null;
            } else {
                mDefaultVideoPosterRequestHandler =
                        new DefaultVideoPosterRequestHandler(mContentsClient);
                String defaultVideoPosterUrl =
                        mDefaultVideoPosterRequestHandler.getDefaultVideoPosterUrl();
                mSettings.setDefaultVideoPosterUrl(defaultVideoPosterUrl);
            }
            mScrollOffsetManager =
                    dependencyFactory.createScrollOffsetManager(
                            new AwScrollOffsetManagerDelegate());
            mOverScrollHelper = new AwOverScrollHelper(mContainerView, mScrollOffsetManager);
            mScrollAccessibilityHelper = new ScrollAccessibilityHelper(mContainerView);

            setOverScrollMode(mContainerView.getOverScrollMode());

            mAwDarkMode = new AwDarkMode(this);
            mStylusWritingController = new StylusWritingController(context.getApplicationContext());

            setNewAwContents(
                    AwContentsJni.get().init(mBrowserContext.getNativeBrowserContextPointer()));

            setContainerView(containerView, /* keepCurrentSize= */ false);
        }

        // Drain any scheduled prefetch requests that may have happened during this constructor's
        // execution. We will be able to clean this up once the prefetch infra is moved off of
        // the UI thread.
        // TODO (crbug.com/363939616) Clean this up once prefetch infra supports bg thread.
        mBrowserContext.getPrefetchManager().executeQueuedPrefetchRequests();

        long delta = SystemClock.uptimeMillis() - startTime;
        RecordHistogram.recordTimesHistogram(CONSTRUCTOR_HISTOGRAM_NAME, delta);
        if (mId == 1) {
            RecordHistogram.recordTimesHistogram(CONSTRUCTOR_HISTOGRAM_NAME + ".First", delta);
        }
    }

    private void initWebContents(
            ViewAndroidDelegate viewDelegate,
            InternalAccessDelegate internalDispatcher,
            WebContents webContents,
            WindowAndroid windowAndroid,
            WebContentsInternalsHolder internalsHolder,
            AutofillSelectionActionMenuDelegate selectionActionMenuDelegate) {
        webContents.setDelegates(
                PRODUCT_VERSION, viewDelegate, internalDispatcher, windowAndroid, internalsHolder);
        mViewEventSink = ViewEventSink.from(mWebContents);
        mViewEventSink.setHideKeyboardOnBlur(false);
        SelectionPopupController controller = SelectionPopupController.fromWebContents(webContents);
        mAwActionModeCallback = new AwActionModeCallback(this, webContents);
        controller.setActionModeCallback(mAwActionModeCallback);
        controller.setSelectionClient(SelectionClient.createSmartSelectionClient(webContents));
        controller.setSelectionActionMenuDelegate(selectionActionMenuDelegate);
        AwSelectionDropdownMenuDelegate.maybeSetWebViewDropdownSelectionMenuDelegate(controller);

        assert webContents != null;
        ImeAdapter adapter = assertNonNull(ImeAdapter.fromWebContents(webContents));

        // Listen for dpad events from IMEs (e.g. Samsung Cursor Control) so we know to enable
        // spatial navigation mode to allow these events to move focus out of the WebView.
        adapter.addEventObserver(
                new ImeEventObserver() {
                    @Override
                    public void onBeforeSendKeyEvent(KeyEvent event) {
                        if (AwContents.isDpadEvent(event)) {
                            mSettings.setSpatialNavigationEnabled(true);
                        }
                    }
                });
    }

    private void initializeAutofillProvider(
            AutofillSelectionActionMenuDelegate selectionActionMenuDelegate) {
        if (mAutofillProvider == null) {
            mAutofillProvider =
                    new AutofillProvider(
                            new WeakReference<>(mContext),
                            mContainerView,
                            mWebContents,
                            "Android WebView");
            mAutofillProvider.setServicePackageNameCallback(
                    AwAutofillProviderSyntheticTrial::registerForPackageName);
        } else {
            mAutofillProvider.setWebContents(mWebContents);
        }
        selectionActionMenuDelegate.setAutofillSelectionMenuItemHelper(
                new AutofillSelectionMenuItemHelper(mAutofillProvider));
        AwContentsJni.get().initializeAndroidAutofill(mNativeAwContents);
    }

    private boolean isSamsungMailApp() {
        // There are 2 different Samsung mail apps exhibiting bugs related to
        // http://crbug.com/781535.
        String currentPackageName = mContext.getPackageName();
        return "com.android.email".equals(currentPackageName)
                || "com.samsung.android.email.composer".equals(currentPackageName);
    }

    public boolean isFullScreen() {
        return mFullScreenState != null;
    }

    /**
     * Internal (to WebView code) accessor for the BrowserContext associated with this AwContents.
     *
     * <p>This will not perform any checks for {@link AwContents#isDestroyed(int)}.
     */
    public AwBrowserContext getBrowserContextInternal() {
        return mBrowserContext;
    }

    public AwContentsClient getContentsClient() {
        return mContentsClient;
    }

    /**
     * For multi-profile public API. For internal access to the browser context, use the member
     * variable {@link AwContents#mBrowserContext} directly. All Exception messages should be
     * developer friendly and refer to the browser context as a "Profile".
     *
     * @throws IllegalStateException if the WebView has been destroyed via. {@link
     *     AwContents#destroy()}.
     */
    public AwBrowserContext getBrowserContextForPublicApi() {
        if (isDestroyed(NO_WARN)) {
            throw new IllegalStateException("Cannot get profile for destroyed WebView.");
        }
        mBrowserContextAccessed = true;
        return mBrowserContext;
    }

    /**
     * For multi-profile public API. Sets a new browser context which will cause the web contents to
     * reinitialize. All Exception messages should be developer friendly and refer to the browser
     * context as a "Profile".
     *
     * @param browserContext The new browser context (profile) to use.
     * @throws IllegalStateException if the WebView has been destroyed via. {@link
     *     AwContents#destroy()}.
     * @throws IllegalStateException if the browser context has been accessed via. {@link
     *     AwContents#getBrowserContextForPublicApi()}.
     * @throws IllegalStateException if the browser context has already been set explicitly via.
     *     {@link AwContents#setBrowserContextForPublicApi(AwBrowserContext)}.
     * @throws IllegalStateException if the {@link AwContents#evaluateJavaScript(String, Callback)}
     *     has been called on the WebView.
     * @throws IllegalStateException if the WebView has previously navigated to a web page.
     */
    public void setBrowserContextForPublicApi(AwBrowserContext browserContext) {
        if (browserContext == mBrowserContext) {
            return;
        }
        if (isDestroyed(NO_WARN)) {
            throw new IllegalStateException(
                    "Cannot set new profile on a WebView that has been destroyed");
        }
        if (mBrowserContextAccessed) {
            throw new IllegalStateException(
                    "Cannot set new profile after the current one has been retrieved via. "
                            + "getProfile");
        }
        if (mBrowserContextSetExplicitly) {
            throw new IllegalStateException(
                    "Cannot set new profile after one has already been set" + "via. setProfile");
        }
        if (mHasEvaluatedJavascript) {
            throw new IllegalStateException(
                    "Cannot set new profile after call to evaluateJavascript");
        }

        final NavigationHistory navigationHistory = getNavigationHistory();
        if (navigationHistory.getEntryCount() != 0
                && !navigationHistory.getEntryAtIndex(0).isInitialEntry()) {
            throw new IllegalStateException(
                    "Cannot set new profile on a WebView that has been previously navigated.");
        }

        // Save existing state and reset.
        StateSnapshot previousState = captureStateAndResetView();
        mBrowserContext = browserContext;
        mBrowserContextSetExplicitly = true;
        setNewAwContents(
                AwContentsJni.get().init(mBrowserContext.getNativeBrowserContextPointer()));

        // Finally refresh all view state.
        restoreState(previousState);
    }

    public AwNavigationClient getNavigationClient() {
        return mNavigationClient;
    }

    /**
     * Transitions this {@link AwContents} to fullscreen mode and returns the {@link View} where the
     * contents will be drawn while in fullscreen, or null if this AwContents has already been
     * destroyed.
     */
    View enterFullScreen() {
        assert !isFullScreen();
        if (isDestroyed(NO_WARN)) return null;

        mFullScreenState = new FullScreenState();
        mFullScreenState.enterFullScreen();
        mTopInsetsController.setInFullscreen(true);
        if (mFullscreenListener != null) mFullscreenListener.onResult(true);

        return mFullScreenState.getFullScreenView();
    }

    /** Called when the app has requested to exit fullscreen. */
    public void requestExitFullscreen() {
        if (!isDestroyed(NO_WARN)) mWebContents.exitFullscreen();
    }

    /**
     * Returns this {@link AwContents} to embedded mode, where the {@link AwContents} are drawn in
     * the WebView.
     */
    void exitFullScreen() {
        if (!isFullScreen() || isDestroyed(NO_WARN)) {
            // exitFullScreen() can be called without a prior call to enterFullScreen() if a
            // "misbehave" app overrides onShowCustomView but does not add the custom view to
            // the window. Exiting avoids a crash.
            return;
        }

        FullScreenView fullScreenView = mFullScreenState.mFullScreenView;
        mFullScreenState.exitFullScreen();
        mFullScreenState = null;
        mTopInsetsController.setInFullscreen(false);
        fullScreenView.runPendingAdopt();
        if (mFullscreenListener != null) mFullscreenListener.onResult(false);
    }

    public void setFullscreenListener(@Nullable Callback<Boolean> listener) {
        mFullscreenListener = listener;
    }

    public boolean hasFullscreenListener() {
        return mFullscreenListener != null;
    }

    /**
     * Sets how much of the bar that the app draws over the top of the WebView is visible right now,
     * and the bar height that the page is laid out for. See {@link AwTopInsetsController}.
     */
    public void setTopInsets(int visualInset, int layoutInset) {
        if (isDestroyed(WARN)) return;
        mTopInsetsController.setInsets(visualInset, layoutInset);
    }

    AwTopInsetsController getTopInsetsController() {
        return mTopInsetsController;
    }

    public ObserverList<PopupTouchHandleDrawable> getTouchHandleDrawablesForTesting() {
        return mTouchHandleDrawables;
    }

    private void setInternalAccessAdapter(InternalAccessDelegate internalAccessAdapter) {
        mCurrentInternalAccessAdapter = internalAccessAdapter;
        mViewEventSink.setAccessDelegate(mCurrentInternalAccessAdapter);
    }

    public void adopt(ViewGroup newContainerView, InternalAccessDelegate internalAccessAdapter) {
        ThreadUtils.assertOnUiThread();
        if (isDestroyed(NO_WARN)) {
            recordAdoptResult(AdoptResult.DESTROYED);
            throw new IllegalStateException("AwContents is destroyed.");
        }
        if (mPrimaryContainerView.isAttachedToWindow()) {
            recordAdoptResult(AdoptResult.OLD_CONTAINER_ATTACHED);
            throw new IllegalStateException(
                    "AwContents must be detached from the window before adopting.");
        }
        if (isFullScreen()) {
            FullScreenView fullScreenView = mFullScreenState.mFullScreenView;
            // If we are already showing the full screen view, we rather wait for the
            // app developer to finish up before moving away.
            // We can only do this when the listener is also attached because WebContent
            // needs to delay some state changes in the API layer as well.
            if (fullScreenView.isAttachedToWindow() && mFullscreenListener != null) {
                fullScreenView.setPendingAdopt(
                        () -> {
                            if (!isDestroyed(NO_WARN)) {
                                adopt(newContainerView, internalAccessAdapter);
                            }
                        });
                return;
            }

            // Otherwise we can't handle this gracefully and should just exit.
            fullScreenView.setPendingAdopt(null);
            requestExitFullscreen();
        }
        recordAdoptResult(AdoptResult.SUCCESS);
        // Clear mOnscreenContentProvider so the old provider's ContentCaptureSession doesn't keep
        // the previous Activity alive. This is safe because mOnscreenContentProvider is already
        // nullable until WebViewChromium#onProvideContentCaptureStructure() creates a new one when
        // the new WebView is attached.
        // TODO(crbug.com/567873021): Move OnscreenContentProvider over to the ViewHost abstraction
        // once it lands so it stays tied to the View lifecycle instead of AwContents.
        setOnscreenContentProvider(null);
        // Cancel any open JS dialogs so that dialogs shown in the previous Activity don't leave the
        // page blocked if that Activity is destroyed.
        mContentsClientBridge.cancelPendingJsDialogs();
        cancelPendingIntents();
        updateContext(newContainerView.getContext());
        mPrimaryInternalAccessAdapter = internalAccessAdapter;
        setInternalAccessAdapter(internalAccessAdapter);
        mPrimaryContainerView = newContainerView;
        mDisplayCutoutController.unregisterContainerView(mContainerView);
        mDisplayCutoutController.registerContainerView(newContainerView);

        // A newly constructed container is detached and 0x0 unless it has already been attached
        // (e.g. when startup is deferred and adopt() drains from the run queue after the view was
        // added to a window) or explicitly laid out. Keep the page at its current size while
        // detached so we don't trigger a spurious 0x0 relayout before the new container lays out.
        boolean keepCurrentSize =
                !newContainerView.isAttachedToWindow()
                        && !newContainerView.isLaidOut()
                        && newContainerView.getWidth() == 0
                        && newContainerView.getHeight() == 0;
        setContainerView(newContainerView, keepCurrentSize);
    }

    private static void recordAdoptResult(@AdoptResult int result) {
        RecordHistogram.recordEnumeratedHistogram(
                "Android.WebView.WebContent.AdoptResult", result, AdoptResult.COUNT);
    }

    /**
     * @param newContainerView The new container view to bind to.
     * @param keepCurrentSize Whether to keep the current size instead of passing down the size of
     *     {@code newContainerView}, which hasn't been laid out yet.
     */
    private void setContainerView(ViewGroup newContainerView, boolean keepCurrentSize) {
        boolean isSwappingView = mContainerView != null && mContainerView != newContainerView;

        if (isSwappingView) {
            // setWillNotDraw(false) is required since WebView draws its own contents using its
            // container view. If this is ever not the case we should remove this, as it removes
            // Android's gatherTransparentRegion optimization for the view.
            mContainerView = newContainerView;
            mContainerView.setWillNotDraw(false);

            assert mDrawFunctor == null;

            mViewAndroidDelegate.setContainerView(mContainerView);
            if (mAwPdfExporter != null) {
                mAwPdfExporter.setContainerView(mContainerView);
            }
            mWebContentsDelegate.setContainerView(mContainerView);
            for (PopupTouchHandleDrawable drawable : mTouchHandleDrawables) {
                drawable.onContainerViewChanged(mContainerView);
            }

            mOverScrollHelper.setContainerView(mContainerView);
            setOverScrollMode(mContainerView.getOverScrollMode());
            mScrollAccessibilityHelper.setContainerView(mContainerView);
        }

        // NOTE: mCurrentAwViewMethods is used by the old container view, the WebView, so it might
        // refer to a NullAwViewMethods when in fullscreen. To ensure that the state is reconciled
        // with the new container view correctly, we bypass mCurrentAwViewMethods and use the real
        // implementation directly.
        mPrimaryAwViewMethods.onVisibilityChanged(mContainerView, mContainerView.getVisibility());
        mPrimaryAwViewMethods.onWindowVisibilityChanged(mContainerView.getWindowVisibility());

        boolean containerViewAttached = mContainerView.isAttachedToWindow();
        if (containerViewAttached && !mIsAttachedToWindow) {
            mPrimaryAwViewMethods.onAttachedToWindow();
        } else if (!containerViewAttached && mIsAttachedToWindow) {
            mPrimaryAwViewMethods.onDetachedFromWindow();
        }

        if (keepCurrentSize) {
            assert !containerViewAttached;
        } else {
            mPrimaryAwViewMethods.onSizeChanged(
                    mContainerView.getWidth(), mContainerView.getHeight(), 0, 0);
        }
        mPrimaryAwViewMethods.onWindowFocusChanged(mContainerView.hasWindowFocus());
        mPrimaryAwViewMethods.onFocusChanged(mContainerView.hasFocus(), 0, null);
        ViewUtils.requestLayout(mContainerView, "AwContents.onContainerViewChanged");

        if (mAutofillProvider != null) mAutofillProvider.onContainerViewChanged(mContainerView);
        mDisplayModeController.setCurrentContainerView(mContainerView);

        // This is unconditionally required during initialization. Even though the View is the same,
        // calling this causes AwDisplayCutoutController to destroy and recreate its
        // ViewPositionObserver.
        // Re-creating the observer resets its bound-tracker to [0,0], forcing it to fire an
        // immediate onPositionChanged event that correctly calculates Keyboard Window Insets!
        if (mDisplayCutoutController != null) {
            mDisplayCutoutController.setCurrentContainerView(mContainerView);
        }
    }

    public AwDrawFnImpl.DrawFnAccess getDrawFnAccess() {
        return mDrawFnAccess;
    }

    /**
     * Updates the context for the AwContents. This effectively reparents the AwContents to this new
     * context.
     *
     * @param newContext The new context to use.
     */
    private void updateContext(Context newContext) {
        mContext = ClassLoaderContextWrapperFactory.get(newContext);

        if (mSettings != null) {
            mSettings.updateContext();
        }

        WindowAndroidWrapper newWindowAndroid = getWindowAndroid(mContext);
        if (newWindowAndroid != mWindowAndroid) {
            mWindowAndroid = newWindowAndroid;
            if (ContextUtils.activityFromContext(mContext) != null) {
                mWebContents.setTopLevelNativeWindow(mWindowAndroid.getWindowAndroid());
            } else {
                mWebContents.setTopLevelNativeWindow(null);
            }
            mDestroyConsumer.updateWindowAndroid(newWindowAndroid);
        }
        if (mAutofillProvider != null) {
            mAutofillProvider.switchToContext(new WeakReference<>(mContext));
        }
    }

    /**
     * Retrieves the Context that was passed to use via our constructor or was updated via
     * AwContents#adopt. You should _not_ hold onto this Context in case AwContents gets reparented
     * to a new Context. Before calling this, first determine if you can use the ApplicationContext.
     *
     * <p>Note that this may return a non-Activity context (e.g. an application context) if the
     * AwContents was created with one.
     *
     * @return The Context provided to the AwContents.
     */
    public Context getProvidedContext() {
        ThreadUtils.assertOnUiThread();
        return mContext;
    }

    /**
     * Used for saving and restoring the WebView's state during a native web contents change.
     * Currently this occurs either after receiving popup contents, or after a browser context
     * change via. the multi-profile public API.
     */
    private static class StateSnapshot {
        public final boolean wasAttached;
        public final boolean wasViewVisible;
        public final boolean wasWindowVisible;
        public final boolean wasPaused;
        public final boolean wasFocused;
        public final boolean wasWindowFocused;
        public final Map<String, JavascriptInjector.InjectedInterface> javascriptInterfaces;
        public final @Nullable WebMessageListenerInfo[] webMessageListenerInfo;
        public final @Nullable PersistentJavascriptInfo[] persistentJavascriptInfo;
        public final Map<String, Integer> worldMapping;

        public StateSnapshot(AwContents awContents) {
            wasAttached = awContents.mIsAttachedToWindow;
            wasViewVisible = awContents.mIsViewVisible;
            wasWindowVisible = awContents.mIsWindowVisible;
            wasPaused = awContents.mIsPaused;
            wasFocused = awContents.mContainerViewFocused;
            wasWindowFocused = awContents.mWindowFocused;
            // Make deep copy.
            worldMapping = new HashMap<>(awContents.mJsWorldNameIds);

            // Save injected JavaScript interfaces.
            javascriptInterfaces = new HashMap<>();
            if (awContents.mWebContents != null) {
                javascriptInterfaces.putAll(awContents.getJavascriptInjector().getInterfaces());
            }

            // Save injected WebMessageListeners.
            webMessageListenerInfo =
                    AwContentsJni.get().getWebMessageListenerInfos(awContents.mNativeAwContents);
            persistentJavascriptInfo =
                    AwContentsJni.get().getPersistentJavascripts(awContents.mNativeAwContents);
        }
    }

    // This class destroys the WindowAndroid after it is gc-ed.
    private static class WindowAndroidWrapper {
        private final WindowAndroid mWindowAndroid;
        private final CleanupReference mCleanupReference;

        // This ref-counts is used only to destroy WindowAndroid eagerly
        // when AwContents is destroyed. The CleanupReference is still used
        // if a Wrapper is created without any AwContents.
        private int mRefFromAwContentsDestroyRunnable;

        public WindowAndroidWrapper(WindowAndroid windowAndroid) {
            mWindowAndroid = windowAndroid;
            mCleanupReference = new CleanupReference(this, (e) -> windowAndroid.destroy());
        }

        public WindowAndroid getWindowAndroid() {
            return mWindowAndroid;
        }

        public void incrementRefFromDestroyRunnable() {
            mRefFromAwContentsDestroyRunnable++;
        }

        public void decrementRefFromDestroyRunnable() {
            assert mRefFromAwContentsDestroyRunnable > 0;
            mRefFromAwContentsDestroyRunnable--;
            maybeCleanupEarly();
        }

        private void maybeCleanupEarly() {
            if (mRefFromAwContentsDestroyRunnable != 0) return;

            Context context = mWindowAndroid.getContext().get();
            if (context != null && sContextWindowMap.get(context) != this) return;

            mCleanupReference.cleanupNow();
            if (context != null) sContextWindowMap.remove(context);
        }
    }

    private static WeakHashMap<Context, WindowAndroidWrapper> sContextWindowMap;

    // getWindowAndroid is only called on UI thread, so there are no threading issues with lazy
    // initialization.
    private static WindowAndroidWrapper getWindowAndroid(Context context) {
        if (sContextWindowMap == null) sContextWindowMap = new WeakHashMap<>();
        WindowAndroidWrapper wrapper = sContextWindowMap.get(context);
        if (wrapper != null) return wrapper;

        try (DualTraceEvent e = DualTraceEvent.scoped("AwContents.getWindowAndroid")) {
            Activity activity = ContextUtils.activityFromContext(context);
            if (activity != null) {
                ActivityWindowAndroid activityWindow;
                try (DualTraceEvent e2 = DualTraceEvent.scoped("AwContents.createActivityWindow")) {
                    final boolean listenToActivityState = false;
                    activityWindow =
                            new ActivityWindowAndroid(
                                    context,
                                    listenToActivityState,
                                    IntentRequestTracker.createFromActivity(activity),
                                    /* insetObserver= */ null,
                                    /* occlusionTrackingAllowed= */ false);
                }
                wrapper = new WindowAndroidWrapper(activityWindow);
            } else {
                wrapper =
                        new WindowAndroidWrapper(
                                new WindowAndroid(context, /* occlusionTrackingAllowed= */ false));
            }
            sContextWindowMap.put(context, wrapper);
        }
        return wrapper;
    }

    /**
     * Set current locales to native. Propagates this information to the Accept-Language header for
     * subsequent requests. Note that this will affect <b>all</b> AwContents, not just this
     * instance, as all WebViews share the same NetworkContext/UrlRequestContextGetter.
     */
    @VisibleForTesting
    public void updateDefaultLocale() {
        String locales = LocaleUtils.getDefaultLocaleListString();
        if (!sCurrentLocales.equals(locales)) {
            sCurrentLocales = locales;

            // We cannot use the first language in sCurrentLocales for the UI language even on
            // Android N. LocaleUtils.getDefaultLocaleString() is capable for UI language but
            // it is not guaranteed to be listed at the first of sCurrentLocales. Therefore,
            // both values are passed to native.
            AwContentsJni.get()
                    .updateDefaultLocale(LocaleUtils.getDefaultLocaleString(), sCurrentLocales);
            mSettings.updateAcceptLanguages();
        }
    }

    private void setFunctor(AwDrawFnImpl functor) {
        if (mDrawFunctor == functor) return;
        AwDrawFnImpl oldFunctor = mDrawFunctor;
        mDrawFunctor = functor;
        updateNativeAwGLFunctor();

        if (oldFunctor != null) oldFunctor.destroy();
    }

    private void updateNativeAwGLFunctor() {
        AwContentsJni.get()
                .setCompositorFrameConsumer(
                        mNativeAwContents,
                        mDrawFunctor != null ? mDrawFunctor.getNativeCompositorFrameConsumer() : 0);
    }

    /* Common initialization routine for adopting a native AwContents instance into this
     * java instance.
     *
     * TAKE CARE! This method can get called multiple times per java instance. Code accordingly.
     * ^^^^^^^^^  See the native class declaration for more details on relative object lifetimes.
     */
    private void setNewAwContents(JniUniquePtr<NativeAwContents> newAwContentsPtr) {
        // Move the TextClassifier to the new WebContents.
        TextClassifier textClassifier = mWebContents != null ? getTextClassifier() : null;
        if (mNativeAwContents != null) {
            AwContentsJni.get()
                    .moveHeaderInterceptorsToNewAwContents(mNativeAwContents, newAwContentsPtr);
            destroyNatives();
        }

        assert mNativeAwContents == null && mCleanupReference == null && mWebContents == null;

        mNativeAwContents = newAwContentsPtr;
        mSafePointers = new ArrayList<>();
        updateNativeAwGLFunctor();

        mWebContents = AwContentsJni.get().getWebContents(mNativeAwContents);

        if (!mBrowserContextSetExplicitly) {
            mBrowserContext = AwContentsJni.get().getBrowserContext(mNativeAwContents);
        }

        mWindowAndroid = getWindowAndroid(mContext);
        mViewAndroidDelegate =
                new AwViewAndroidDelegate(
                        mContainerView,
                        mContentsClient,
                        mScrollOffsetManager,
                        mDisplayCutoutController);
        mWebContentsInternalsHolder = new WebContentsInternalsHolder(this);
        AutofillSelectionActionMenuDelegate selectionActionMenuDelegate =
                SelectionActionMenuDelegateProvider.getSelectionActionMenuDelegate();
        initWebContents(
                mViewAndroidDelegate,
                mCurrentInternalAccessAdapter,
                mWebContents,
                mWindowAndroid.getWindowAndroid(),
                mWebContentsInternalsHolder,
                selectionActionMenuDelegate);
        AwContentsJni.get()
                .setJavaPeers(
                        mNativeAwContents,
                        this,
                        mWebContentsDelegate,
                        mContentsClientBridge,
                        mIoThreadClient,
                        mInterceptNavigationDelegate,
                        mNavigationClient,
                        mMediaCaptureController);
        GestureListenerManager.fromWebContents(mWebContents)
                .addListener(new AwGestureStateListener());

        mNavigationController = mWebContents.getNavigationController();
        installWebContentsObservers();
        mSettings.setWebContents(mWebContents);
        mAwDarkMode.setWebContents(mWebContents);

        if (mGoogleAccountsCallback != null
                && AwFeatureMap.isEnabled(AwFeatures.WEBVIEW_PRESERVE_GOOGLE_ACCOUNT_MIRRORING)) {
            AwContentsJni.get()
                    .setGoogleAccountMirroringEnabled(
                            mNativeAwContents, true, mGoogleAccountsGaiaId);
        }

        if (SafeModeController.getInstance()
                .isActionEnabled(SafeModeActionIds.DISABLE_ANDROID_AUTOFILL)) {
            Log.i(TAG, "Android autofill is disabled by SafeMode");
        } else {
            initializeAutofillProvider(selectionActionMenuDelegate);
            // The sensitive content client has to be instantiated after the autofill
            // client, because the sensitive content client starts a flow which uses
            // `ScopedAutofillManagersObservation`.
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.VANILLA_ICE_CREAM
                    // If the content sensitivity of the container view (WebView) is not
                    // `CONTENT_SENSITIVITY_AUTO`, then we consider that the developer of the app
                    // which embeds WebView has opted out of the sensitive content feature.
                    && mContainerView.getContentSensitivity() == View.CONTENT_SENSITIVITY_AUTO
                    && AwFeatureMap.isEnabled(SensitiveContentFeatures.SENSITIVE_CONTENT)) {
                AwContentsJni.get().initSensitiveContentClient(mNativeAwContents);
            }
        }

        mDisplayObserver.onDIPScaleChanged(getDeviceScaleFactor());

        updateWebContentsVisibility();

        // The native side object has been bound to this java instance, so now is the time to
        // bind all the native->java relationships.
        mDestroyConsumer =
                new AwContentsDestroyConsumer(mNativeAwContents, mWindowAndroid, mSafePointers);
        mCleanupReference = new CleanupReference(this, mDestroyConsumer);
        if (textClassifier != null) setTextClassifier(textClassifier);
        if (mOnscreenContentProvider != null) {
            mOnscreenContentProvider.onWebContentsChanged(mWebContents);
        }

        mStylusWritingController.onWebContentsChanged(mWebContents);
        mTopInsetsController.onWebContentsChanged();
    }

    private void installWebContentsObservers() {
        if (mWebContentsObserver != null) {
            mWebContentsObserver.observe(null);
        }
        mWebContentsObserver = new AwWebContentsObserver(mWebContents, this, mContentsClient);
    }

    /**
     * Called on the "source" AwContents that is opening the popup window to provide the AwContents
     * to host the pop up content.
     *
     * <p>See //android_webview/docs/how-does-on-create-window-work.md for more details.
     */
    public void supplyContentsForPopup(AwContents newContents) {
        if (TRACE) Log.i(TAG, "%s supplyContentsForPopup", this);
        if (isDestroyed(WARN)) return;
        JniUniquePtr<NativeAwContents> popupNativeAwContents =
                AwContentsJni.get().releasePopupAwContents(mNativeAwContents);
        if (popupNativeAwContents == null) {
            Log.w(TAG, "Popup WebView bind failed: no pending content.");
            if (newContents != null) newContents.destroy();
            return;
        }
        if (newContents == null) {
            popupNativeAwContents.destroy();
            return;
        }

        newContents.receivePopupContents(popupNativeAwContents);
    }

    /**
     * Captures the WebView's state before doing a full reset of the view state to prepare for a new
     * native web contents.
     */
    private StateSnapshot captureStateAndResetView() {
        // Save the existing state.
        StateSnapshot state = new StateSnapshot(this);

        // Reset the view state.
        if (state.wasFocused) getViewMethods().onFocusChanged(false, 0, null);
        if (state.wasWindowFocused) getViewMethods().onWindowFocusChanged(false);
        if (state.wasViewVisible) setViewVisibilityInternal(false);
        if (state.wasWindowVisible) setWindowVisibilityInternal(false);
        if (state.wasAttached) getViewMethods().onDetachedFromWindow();
        if (!state.wasPaused) onPause();

        return state;
    }

    /**
     * Restores the WebView to its previous state before a native web contents change.
     *
     * @param previousState the state to restore to.
     */
    private void restoreState(StateSnapshot previousState) {
        if (!previousState.wasPaused) onResume();
        if (previousState.wasAttached) {
            getViewMethods().onAttachedToWindow();
            mContainerView.postInvalidateOnAnimation();
        }
        int w = mContainerView.getWidth();
        int h = mContainerView.getHeight();
        getViewMethods().onSizeChanged(w, h, 0, 0);
        if (previousState.wasWindowVisible) setWindowVisibilityInternal(true);
        if (previousState.wasViewVisible) setViewVisibilityInternal(true);
        if (previousState.wasWindowFocused) getViewMethods().onWindowFocusChanged(true);
        if (previousState.wasFocused) getViewMethods().onFocusChanged(true, 0, null);
        mJsWorldNameIds.clear();
        mJsWorldNameIds.putAll(previousState.worldMapping);

        // Restore injected JavaScript interfaces.
        for (Map.Entry<String, JavascriptInjector.InjectedInterface> entry :
                previousState.javascriptInterfaces.entrySet()) {
            @SuppressWarnings("unchecked")
            JavascriptInjector.InjectedInterface injected = entry.getValue();

            OriginMatcher matcher = new OriginMatcher();
            try {
                List<String> badRules = matcher.setRuleList(injected.getMatcherRules());
                // We should only be storing well formed rules at this point.
                assert badRules.size() == 0;

                getJavascriptInjector()
                        .addPossiblyUnsafeInterfaceToOrigins(
                                injected.getInjectedObject(),
                                entry.getKey(),
                                injected.getRequiredAnnotation(),
                                matcher);
            } finally {
                // The matcher has a native counter part so we need to clean it
                // after we are done with it. The injector will copy whatever it uses.
                matcher.destroy();
            }
        }

        // Build temporary reverse world for web message and script restoration.
        Map<Integer, String> worldLookupById = new HashMap<>();
        for (String key : mJsWorldNameIds.keySet()) {
            worldLookupById.put(mJsWorldNameIds.get(key), key);
        }

        // Restore injected WebMessageListeners.
        WebMessageListenerInfo[] previousWebMessageListenerInfo =
                previousState.webMessageListenerInfo;
        if (previousWebMessageListenerInfo != null) {
            for (WebMessageListenerInfo info : previousWebMessageListenerInfo) {
                addWebMessageListener(
                        info.mObjectName,
                        info.mAllowedOriginRules,
                        info.mHolder.getListener(),
                        worldLookupById.get(info.mWorldId));
            }
        }
        PersistentJavascriptInfo[] previousPersistentJavascripts =
                previousState.persistentJavascriptInfo;
        if (previousPersistentJavascripts != null) {

            for (PersistentJavascriptInfo info : previousPersistentJavascripts) {
                addJavaScriptOnEvent(
                        info.mScript,
                        info.mInjectionTime,
                        info.mAllowedOriginRules,
                        worldLookupById.get(info.mWorldId));
            }
        }
    }

    // Recap: supplyContentsForPopup() is called on the parent window's content, this method is
    // called on the popup window's content.
    // See //android_webview/docs/how-does-on-create-window-work.md for more details.
    private void receivePopupContents(JniUniquePtr<NativeAwContents> popupNativeAwContents) {
        if (isDestroyed(WARN)) {
            popupNativeAwContents.destroy();
            return;
        }
        // Capture as reset the view state for mNativeAwContents.
        StateSnapshot prePopupState = captureStateAndResetView();

        setNewAwContents(popupNativeAwContents);
        // We defer loading any URL on the popup until it has been properly initialized (through
        // setNewAwContents). We resume the load here.
        AwContentsJni.get().resumeLoadingCreatedPopupWebContents(mNativeAwContents);

        // Finally refresh all view state for mNativeAwContents.
        restoreState(prePopupState);
        if (mWebSurface != null) {
            mWebSurface.onWebContentsChanged();
        }

        mIsPopupWindow = true;
    }

    private JavascriptInjector getJavascriptInjector() {
        if (mJavascriptInjector == null) {
            mJavascriptInjector = JavascriptInjector.fromWebContents(mWebContents);
        }
        return mJavascriptInjector;
    }

    @CalledByNative
    private void onRendererResponsive(AwRenderProcess renderProcess) {
        if (isDestroyed(NO_WARN)) return;
        AwThreadUtils.postToCurrentLooper(
                () -> mContentsClient.onRendererResponsive(renderProcess));
    }

    @CalledByNative
    private void onRendererUnresponsive(AwRenderProcess renderProcess) {
        if (isDestroyed(NO_WARN)) return;
        AwThreadUtils.postToCurrentLooper(
                () -> mContentsClient.onRendererUnresponsive(renderProcess));
    }

    @VisibleForTesting
    @CalledByNativeUnchecked
    protected boolean onRenderProcessGone(int childProcessID, boolean crashed) {
        if (isDestroyed(NO_WARN)) return true;
        return mContentsClient.onRenderProcessGone(
                new AwRenderProcessGoneDetail(
                        crashed, AwContentsJni.get().getEffectivePriority(mNativeAwContents)));
    }

    public @RendererPriority int getEffectivePriorityForTesting() {
        assert !isDestroyed(NO_WARN);
        return AwContentsJni.get().getEffectivePriority(mNativeAwContents);
    }

    public AwDarkMode getAwDarkModeForTesting() {
        return mAwDarkMode;
    }

    public void flushBackForwardCache() {
        flushBackForwardCache(BackForwardCacheNotRestoredReason.CACHE_FLUSHED);
    }

    public void flushBackForwardCache(int reason) {
        if (isDestroyed(NO_WARN)) return;
        AwContentsJni.get().flushBackForwardCache(mNativeAwContents, reason);
    }

    public void startPrerendering(
            String prerenderingUrl,
            @Nullable AwPrefetchParameters prefetchParameters,
            @Nullable CancellationSignal cancellationSignal,
            Executor callbackExecutor,
            Callback<Void> activationCallback,
            Callback<Throwable> errorCallback) {
        if (isDestroyed(NO_WARN)) return;
        if (prefetchParameters != null) {
            IllegalArgumentException exception =
                    validateAdditionalHeaders(prefetchParameters.getAdditionalHeaders());
            if (exception != null) {
                throw exception;
            }
        }
        // `errorCallback` support is still under development. Ideally, an error message should be
        // propagated from the prerendering core, but for code simplification in the initial
        // implementation, bind a tentative error message here. See also the comments in
        // `PrerenderHandleImpl::OnHostDestroyed()`.
        // TODO(crbug.com/41490450): Pass a more meaningful error message to the error callback.
        long prerenderId =
                AwContentsJni.get()
                        .startPrerendering(
                                mNativeAwContents,
                                prerenderingUrl,
                                prefetchParameters,
                                () -> callbackExecutor.execute(activationCallback.bind(null)),
                                () ->
                                        callbackExecutor.execute(
                                                errorCallback.bind(
                                                        new Exception("Prerendering fails."))));
        if (prerenderId > 0 && cancellationSignal != null) {
            cancellationSignal.setOnCancelListener(
                    new CancellationSignal.OnCancelListener() {
                        @Override
                        public void onCancel() {
                            ThreadUtils.runOnUiThread(
                                    () -> {
                                        AwContentsJni.get()
                                                .cancelPrerendering(mNativeAwContents, prerenderId);
                                    });
                        }
                    });
        }
    }

    public void cancelAllPrerendering() {
        if (isDestroyed(NO_WARN)) return;
        AwContentsJni.get().cancelAllPrerendering(mNativeAwContents);
    }

    /** Destroys this object and deletes its native counterpart. */
    public void destroy() {
        if (TRACE) Log.i(TAG, "%s destroy", this);
        if (isDestroyed(NO_WARN)) return;

        if (mOnscreenContentProvider != null) {
            mOnscreenContentProvider.destroy();
            mOnscreenContentProvider = null;
        }

        if (mAutofillProvider != null) {
            mAutofillProvider.destroy();
            mAutofillProvider = null;
        }

        if (mAwDarkMode != null) {
            mAwDarkMode.destroy();
            mAwDarkMode = null;
        }

        mStylusWritingController.destroy();

        // Remove pending messages
        mContentsClient.getCallbackHelper().removeCallbacksAndMessages();

        if (mIsAttachedToWindow) {
            Log.w(TAG, "WebView.destroy() called while WebView is still attached to window.");
            // Need to call detach to avoid leaks because the real detach later will be ignored.
            mPrimaryAwViewMethods.onDetachedFromWindow();
        }
        mIsDestroyed = true;
        PostTask.postTask(TaskTraits.UI_DEFAULT, () -> destroyNatives());
        mMediaCaptureController.destroy();
    }

    /** Deletes the native counterpart of this object. */
    @VisibleForTesting
    public void destroyNatives() {
        if (mCleanupReference != null) {
            assert mNativeAwContents != null;

            mWebContentsObserver.observe(null);
            mWebContentsObserver = null;
            mNativeAwContents = null;
            mSafePointers = null;
            mWebContents = null;
            mNavigationController = null;
            mJavascriptInjector = null;

            // Keep mWebContentsInternals reachable during cleanupNow() so
            // WebContentsImpl.clearNativePtr() can destroy its UserDataHost.
            mCleanupReference.cleanupNow();
            mWebContentsInternals = null;
            mWebContentsInternalsHolder = null;
            mDestroyConsumer = null;
            mCleanupReference = null;
        }

        assert mWebContents == null;
        assert mWebContentsInternals == null;
        assert mWebContentsInternalsHolder == null;
        assert mNavigationController == null;
        assert mJavascriptInjector == null;
        assert mNativeAwContents == null;
        assert mDestroyConsumer == null;

        onDestroyed();
    }

    @VisibleForTesting
    protected void onDestroyed() {}

    /**
     * Returns whether this instance of WebView is flagged as destroyed. If {@link WARN} is passed
     * as a parameter, the method also issues a warning log message and dumps stack, as embedders
     * are advised not to call any methods on destroyed WebViews.
     *
     * @param warnIfDestroyed use {@link WARN} if the check is done from a method that is called via
     *     public WebView API, and {@link NO_WARN} otherwise.
     * @return whether this instance of WebView is flagged as destroyed.
     */
    private boolean isDestroyed(int warnIfDestroyed) {
        if (mIsDestroyed && warnIfDestroyed == WARN) {
            Log.w(TAG, "Application attempted to call on a destroyed WebView", new Throwable());
        }
        boolean destroyRunnableHasRun =
                mCleanupReference != null && mCleanupReference.hasCleanedUp();
        boolean weakRefsCleared =
                mWebContentsInternalsHolder != null && mWebContentsInternalsHolder.weakRefCleared();
        if (TRACE && destroyRunnableHasRun && !mIsDestroyed) {
            // Swallow the error. App developers are not going to do anything with an error msg.
            Log.d(TAG, "AwContents is kept alive past CleanupReference by finalizer");
        }
        return mIsDestroyed || destroyRunnableHasRun || weakRefsCleared;
    }

    @VisibleForTesting
    public WebContents getWebContents() {
        return mWebContents;
    }

    public AwHeaderInterceptorStore getHeaderInterceptorStore() {
        return mHeaderInterceptorStore;
    }

    public AwMediaCaptureController getMediaCaptureController() {
        return mMediaCaptureController;
    }

    private @Nullable JniRawPtr<AwHeaderInterceptorStore.Native>
            supplyNativeHeaderInterceptorStore() {
        return mNativeAwContents == null
                ? null
                : AwContentsJni.get().getHeaderInterceptorStoreFromJava(mNativeAwContents);
    }

    private @Nullable JniRawPtr<AwMediaCaptureController.Native>
            supplyNativeMediaCaptureController() {
        return mNativeAwContents == null
                ? null
                : AwContentsJni.get().getMediaCaptureControllerFromJava(mNativeAwContents);
    }

    public AwWebContentsObserver getWebContentsObserverForTesting() {
        return mWebContentsObserver;
    }

    @VisibleForTesting
    public NavigationController getNavigationController() {
        return mNavigationController;
    }

    public AutofillProvider getAutofillProviderForTesting() {
        return mAutofillProvider;
    }

    // Can be called from any thread.
    public AwSettings getSettings() {
        if (TRACE) Log.i(TAG, "%s getSettings", this);
        return mSettings;
    }

    ViewGroup getContainerView() {
        return mContainerView;
    }

    @AnyThread
    public ViewGroup getPrimaryContainerView() {
        return mPrimaryContainerView;
    }

    public AwPdfExporter getPdfExporter() {
        if (TRACE) Log.i(TAG, "%s getPdfExporter", this);
        if (isDestroyed(WARN)) return null;
        if (mAwPdfExporter == null) {
            mAwPdfExporter = new AwPdfExporter(mContainerView, this);
            AwContentsJni.get().createPdfExporter(mNativeAwContents, mAwPdfExporter);
        }
        return mAwPdfExporter;
    }

    public static void setAwDrawSWFunctionTable(long functionTablePointer) {
        AwContentsJni.get().setAwDrawSWFunctionTable(functionTablePointer);
    }

    /**
     * Disables contents of JS-to-Java bridge objects to be inspectable using Object.keys() method
     * and "for .. in" loops. This is intended for applications targeting earlier Android releases
     * where this was not possible, and we want to ensure backwards compatible behavior.
     */
    public void disableJavascriptInterfacesInspection() {
        if (TRACE) Log.i(TAG, "%s disableJavascriptInterfacesInspection", this);
        if (!isDestroyed(WARN)) {
            getJavascriptInjector().setAllowInspection(false);
        }
    }

    /**
     * Intended for test code.
     *
     * @return the number of native instances of this class.
     */
    @VisibleForTesting
    public static int getNativeInstanceCount() {
        return AwContentsJni.get().getNativeInstanceCount();
    }

    // This is only to avoid heap allocations inside getGlobalVisibleRect. It should treated
    // as a local variable in the function and not used anywhere else.
    private static final Rect sLocalGlobalVisibleRect = new Rect();

    private Rect getGlobalVisibleRect() {
        if (!mContainerView.getGlobalVisibleRect(sLocalGlobalVisibleRect)) {
            sLocalGlobalVisibleRect.setEmpty();
        }
        return sLocalGlobalVisibleRect;
    }

    public void setOnscreenContentProvider(
            @Nullable OnscreenContentProvider onscreenContentProvider) {
        if (mOnscreenContentProvider != null) {
            mOnscreenContentProvider.destroy();
        }
        mOnscreenContentProvider = onscreenContentProvider;
    }

    /** Release any DragAndDropPermissions currently held. */
    protected void releaseDragAndDropPermissions() {
        if (mDragAndDropPermissions != null) {
            mDragAndDropPermissions.release();
            mDragAndDropPermissions = null;
        }
    }

    String getScheme() {
        return AwContentsJni.get().getScheme(mNativeAwContents);
    }

    /**
     * Provides the on screen rect for the purposes of {@link AwWindowCoverageTracker} calculations.
     * Will return null if the AwContents is not visible or is destroyed.
     *
     * @return Either null, or a defensive copy of the global visible rectangle.
     */
    @Nullable
    Rect getRectForWindowCoverage() {
        // A workaround for a deeper problem: https://crbug.com/1232765#c19
        if (isDestroyed(AwContents.NO_WARN)) return null;

        if (!mIsAttachedToWindow || !mIsViewVisible || !mIsWindowVisible) return null;

        // The result of getGlobalVisibleRect can change underneath us, so take a
        // protective copy.
        return new Rect(getGlobalVisibleRect());
    }

    // --------------------------------------------------------------------------------------------
    //  WebView[Provider] method implementations
    // --------------------------------------------------------------------------------------------

    public void setLayoutParams(final ViewGroup.LayoutParams layoutParams) {
        mLayoutSizer.onLayoutParamsChange();
    }

    public int getContentHeightCss() {
        if (TRACE) Log.i(TAG, "%s getContentHeightCss", this);
        if (isDestroyed(WARN)) return 0;
        return (int) Math.ceil(mContentHeightDip);
    }

    public int getContentWidthCss() {
        if (TRACE) Log.i(TAG, "%s getContentWidthCss", this);
        if (isDestroyed(WARN)) return 0;
        return (int) Math.ceil(mContentWidthDip);
    }

    public Picture capturePicture() {
        if (TRACE) Log.i(TAG, "%s capturePicture", this);
        if (isDestroyed(WARN)) return null;
        JniUniquePtr<AwPicture.NativeAwPicture> nativeAwPicture;
        try (var ignored =
                LifetimeAssert.scopedDisable(
                        "AwPicture extends android.graphics.Picture which has no explicit"
                                + " destroy() API and relies on CleanupReference/GC.")) {
            nativeAwPicture =
                    AwContentsJni.get()
                            .capturePicture(
                                    mNativeAwContents,
                                    mScrollOffsetManager.computeHorizontalScrollRange(),
                                    mScrollOffsetManager.computeVerticalScrollRange());
        }
        return new AwPicture(nativeAwPicture);
    }

    public void clearView() {
        if (TRACE) Log.i(TAG, "%s clearView", this);
        if (!isDestroyed(WARN)) AwContentsJni.get().clearView(mNativeAwContents);
    }

    /**
     * Enable the onNewPicture callback.
     *
     * @param enabled Flag to enable the callback.
     * @param invalidationOnly Flag to call back only on invalidation without providing a picture.
     */
    public void enableOnNewPicture(boolean enabled, boolean invalidationOnly) {
        if (TRACE) Log.i(TAG, "%s enableOnNewPicture=%s", this, enabled);
        if (isDestroyed(WARN)) return;
        if (invalidationOnly) {
            mPictureListenerContentProvider = null;
        } else if (enabled && mPictureListenerContentProvider == null) {
            mPictureListenerContentProvider = () -> capturePicture();
        }
        AwContentsJni.get().enableOnNewPicture(mNativeAwContents, enabled);
    }

    public void findAllAsync(String searchString) {
        if (TRACE) Log.i(TAG, "%s findAllAsync", this);
        if (isDestroyed(WARN)) return;
        if (searchString == null) {
            throw new IllegalArgumentException("Search string shouldn't be null");
        }
        AwContentsJni.get().findAllAsync(mNativeAwContents, searchString);
    }

    public void findNext(boolean forward) {
        if (TRACE) Log.i(TAG, "%s findNext", this);
        if (!isDestroyed(WARN)) {
            AwContentsJni.get().findNext(mNativeAwContents, forward);
        }
    }

    public void clearMatches() {
        if (TRACE) Log.i(TAG, "%s clearMatches", this);
        if (!isDestroyed(WARN)) {
            AwContentsJni.get().clearMatches(mNativeAwContents);
        }
    }

    /** Returns the load progress of the WebContents, on a scale of 0-100. */
    public int getMostRecentProgress() {
        if (isDestroyed(WARN)) return 0;
        if (!mWebContents.isLoading()) return 100;
        return Math.round(100 * mWebContents.getLoadProgress());
    }

    public Bitmap getFavicon() {
        if (TRACE) Log.i(TAG, "%s getFavicon", this);
        if (isDestroyed(WARN)) return null;
        return mFavicon;
    }

    private void requestVisitedHistoryFromClient() {
        Callback<String[]> callback =
                value -> {
                    PostTask.runOrPostTask(
                            TaskTraits.UI_DEFAULT,
                            () -> {
                                if (!isDestroyed(NO_WARN)) {
                                    AwContentsJni.get().addVisitedLinks(mNativeAwContents, value);
                                }
                            });
                };
        mContentsClient.getVisitedHistory(callback);
    }

    /** WebView.loadUrl. */
    public void loadUrl(String url, Map<String, String> additionalHttpHeaders) {
        if (TRACE) Log.i(TAG, "%s loadUrl(extra headers)=%s", this, url);
        if (isDestroyed(WARN)) return;
        // Early out to match old WebView implementation
        if (url == null) {
            return;
        }
        // TODO: We may actually want to do some preliminary checks here (like filter
        // about://chrome).

        // For backwards compatibility, apps targeting less than K will have JS URLs evaluated
        // directly and any result of the evaluation will not replace the current page content.
        // Matching Chrome behavior more closely; apps targeting >= K that load a JS URL will
        // have the result of that URL replace the content of the current page.
        final String javaScriptScheme = "javascript:";
        if (mAppTargetSdkVersion < Build.VERSION_CODES.KITKAT && url.startsWith(javaScriptScheme)) {
            evaluateJavaScript(url.substring(javaScriptScheme.length()), null);
            return;
        }

        LoadUrlParams params = new LoadUrlParams(url, PageTransition.TYPED);
        if (additionalHttpHeaders != null && !additionalHttpHeaders.isEmpty()) {
            // Perform partial validation, which has been part of the WebView API behavior for a
            // long time.
            IllegalArgumentException exception =
                    validateAdditionalHeadersForLoadUrl(additionalHttpHeaders);
            if (exception != null) {
                throw exception;
            }
            // Silently reject invalid values to maintain API compatibility.
            // See https://crbug.com/450927905.
            Map<String, String> filteredHeaders = removeInvalidHttpHeaders(additionalHttpHeaders);
            RecordHistogram.recordCount100Histogram(
                    "Android.WebView.LoadUrl.RejectedHeaderCount",
                    additionalHttpHeaders.size() - filteredHeaders.size());
            params.setExtraHeaders(filteredHeaders);
        }

        loadUrl(params, AwNavigationInitiator.WEBVIEW_LOAD_URL);
    }

    /**
     * Check if any of the provided HTTP header key-value pairs contains invalid characters.
     *
     * <p>Warning: This method <em>only</em> checks for null, carriage return and line feed. Header
     * names are significantly more restricted than the check performed by this function, so it only
     * exists for historic compatibility.
     *
     * <p>Use {@link #validateAdditionalHeaders(Map)} instead if you want to correctly validate HTTP
     * header names and values.
     *
     * @param headers Map of HTTP header name-value pairs.
     * @return An exception if validation fails, or {@code null} otherwise.
     * @see #validateAdditionalHeaders(Map)
     */
    private static @Nullable IllegalArgumentException validateAdditionalHeadersForLoadUrl(
            Map<String, String> headers) {
        if (headers == null) return null;
        for (Map.Entry<String, String> header : headers.entrySet()) {
            String headerName = header.getKey();
            String headerValue = header.getValue();
            if (headerName != null && BAD_HEADER_CHAR.matcher(headerName).find()) {
                return new IllegalArgumentException(
                        BAD_HEADER_MSG + "Invalid header name '" + headerName + "'.");
            }
            if (headerValue != null && BAD_HEADER_CHAR.matcher(headerValue).find()) {
                return new IllegalArgumentException(
                        BAD_HEADER_MSG
                                + "Header '"
                                + headerName
                                + "' has invalid value '"
                                + headerValue
                                + "'");
            }
        }
        return null;
    }

    /**
     * Check if any of the provided HTTP header key-value pairs contains invalid characters.
     *
     * <p>This method uses the native validation from the //net layer.
     *
     * @param headers Map of HTTP header name-value pairs.
     * @return An exception if validation fails, or {@code null} otherwise.
     */
    /*package*/ static @Nullable IllegalArgumentException validateAdditionalHeaders(
            Map<String, String> headers) {
        if (headers == null) return null;
        for (Map.Entry<String, String> header : headers.entrySet()) {
            String headerName = header.getKey();
            String headerValue = header.getValue();
            if (headerName == null || !AwBrowserContext.isValidHttpHeaderName(headerName)) {
                return new IllegalArgumentException(
                        BAD_HEADER_MSG + "Invalid header name '" + headerName + "'.");
            }
            if (headerValue == null || !AwBrowserContext.isValidHttpHeaderValue(headerValue)) {
                return new IllegalArgumentException(
                        BAD_HEADER_MSG
                                + "Header '"
                                + headerName
                                + "' has invalid value '"
                                + headerValue
                                + "'");
            }
        }
        return null;
    }

    /**
     * Filters the input map of HTTP header key-values to only retain the valid header entries.
     *
     * <p>Returns a new map instance and does not modify the input.
     */
    private static Map<String, String> removeInvalidHttpHeaders(
            Map<String, String> originalHeaders) {
        Map<String, String> filteredHeaders = new HashMap<>(originalHeaders.size());
        for (Entry<String, String> entry : originalHeaders.entrySet()) {
            String name = entry.getKey();
            String value = entry.getValue();
            if (name != null
                    && value != null
                    && AwBrowserContext.isValidHttpHeaderName(name)
                    && AwBrowserContext.isValidHttpHeaderValue(value)) {
                filteredHeaders.put(name, value);
            }
        }
        return filteredHeaders;
    }

    /** WebView.loadUrl. */
    public void loadUrl(String url) {
        if (TRACE) Log.i(TAG, "%s loadUrl=%s", this, url);
        if (isDestroyed(WARN)) return;
        // Early out to match old WebView implementation
        if (url == null) {
            return;
        }
        loadUrl(url, null);
    }

    public AwNavigation navigate(AwNavigationParams params) {
        if (!AwFeatureMap.isEnabled(AwFeatures.WEBVIEW_NAVIGATE)) {
            throw new IllegalStateException("Navigate is disabled");
        }

        if (isDestroyed(NO_WARN)) {
            throw new IllegalStateException("Called navigate on a destroyed WebView.");
        }

        final String javaScriptScheme = "javascript:";
        if (params.url.startsWith(javaScriptScheme)) {
            throw new IllegalArgumentException("This API does not support javascript URLs");
        }

        IllegalArgumentException headerException = validateAdditionalHeaders(params.extraHeaders);
        if (headerException != null) {
            throw headerException;
        }

        if (params.referrer != null) {
            GURL referrerUrl = new GURL(params.referrer);
            // Only http(s) URLs can be sent as a referrer.
            if (!referrerUrl.isValid() || !UrlUtilities.isHttpOrHttps(referrerUrl)) {
                throw new IllegalArgumentException(
                        "Referrer must be a valid http or https URL: " + params.referrer);
            }
        }

        if (AwFeatureMap.isEnabled(AwFeatures.WEBVIEW_NAVIGATE_DRAIN_PREFETCH)) {
            // Drain any pending prefetch requests from the queue.
            // TODO (crbug.com/363939616) Clean this up once prefetch infra supports bg thread.
            mBrowserContext.getPrefetchManager().executeQueuedPrefetchRequests();
        }

        // TODO(crbug.com/408974593): Consider adding a fixupUrl option.
        // TODO(crbug.com/408974593): Allow developers to set the PageTransition type.
        LoadUrlParams loadUrlParams =
                new LoadUrlParams(params.url, PageTransition.TYPED | PageTransition.FROM_API);
        loadUrlParams.setShouldReplaceCurrentEntry(params.shouldReplaceCurrentEntry);
        loadUrlParams.setExtraHeaders(params.extraHeaders);
        // Remove extra headers for cross origin redirects to avoid data leakage - see
        // crbug.com/40051073
        loadUrlParams.setRemoveExtraHeadersOnCrossOriginRedirect(true);
        loadUrlParams.setOverrideUserAgent(UserAgentOverrideOption.TRUE);
        if (params.referrer != null) {
            // Like loadUrl, use the default referrer policy (strict-origin-when-cross-origin).
            loadUrlParams.setReferrer(new Referrer(params.referrer, ReferrerPolicy.DEFAULT));
        }

        assert loadUrlParams.getNavigationUIDataSupplier() == null;
        loadUrlParams.setNavigationUIDataSupplier(
                () ->
                        AwContentsJni.get()
                                .createNavigationUIData(AwNavigationInitiator.WEBVIEW_NAVIGATE));
        NavigationResult result = mNavigationController.loadUrl(loadUrlParams);
        NavigationHandle handle = result.getNavigationHandle();
        if (handle == null) {
            int reason = assertNonNull(result.getNotStartedReason());
            if (reason == NavigationNotStartedReason.DUPLICATE_NAVIGATION_IGNORED) {
                handle = result.getOngoingNavigationHandle();
            }
            if (handle == null) {
                throw createExceptionForNotStartedReason(reason, params.url);
            }
        }

        // The behavior of WebViewClassic uses the populateVisitedLinks callback in WebKit.
        // Chromium does not use this use code path and the best emulation of this behavior to call
        // request visited links once on the first URL load of the WebView.
        if (!mHasRequestedVisitedHistoryFromClient) {
            mHasRequestedVisitedHistoryFromClient = true;
            requestVisitedHistoryFromClient();
        }

        return mNavigationClient.getOrUpdateAwNavigationFor(handle);
    }

    // LINT.IfChange(NavigationNotStartedReason)
    @VisibleForTesting
    public static RuntimeException createExceptionForNotStartedReason(
            @NavigationNotStartedReason int reason, String url) {
        switch (reason) {
            case NavigationNotStartedReason.INVALID_URL:
                return new IllegalArgumentException("Invalid URL: " + url);
            case NavigationNotStartedReason.OVERSIZED_URL:
                return new IllegalArgumentException("URL length exceeds maximum allowed limit");
            case NavigationNotStartedReason.BLOCKED_RENDERER_DEBUG_URL:
                return new IllegalArgumentException("Renderer debug URLs are blocked: " + url);
            case NavigationNotStartedReason.DISALLOWED_SCHEME:
                return new IllegalArgumentException("URL scheme is not permitted: " + url);
            case NavigationNotStartedReason.RENDERER_DEBUG_URL_HANDLED:
                return new IllegalArgumentException("URL does not result in a navigation: " + url);
            case NavigationNotStartedReason.ATTACHING_INNER_DELEGATE:
                return new IllegalStateException(
                        "Cannot navigate while frame is attaching an inner delegate");
            case NavigationNotStartedReason.DUPLICATE_NAVIGATION_IGNORED:
                return new IllegalStateException(
                        "Navigation was ignored because an identical navigation is already"
                                + " ongoing: "
                                + url);
            case NavigationNotStartedReason.CONTEXT_SHUTDOWN:
                return new IllegalStateException(
                        "Cannot navigate because the context is shutting down");
            case NavigationNotStartedReason.CANCELLED_DURING_START:
                return new IllegalStateException(
                        "Navigation was cancelled synchronously during start");
            default:
                throw new IllegalArgumentException(
                        "Unhandled NavigationNotStartedReason: " + reason);
        }
    }

    // LINT.ThenChange(//content/public/browser/navigation_controller.h:NavigationNotStartedReason)

    /** WebView.postUrl. */
    public void postUrl(String url, byte[] postData) {
        if (TRACE) Log.i(TAG, "%s postUrl=%s", this, url);
        if (isDestroyed(WARN)) return;
        LoadUrlParams params = LoadUrlParams.createLoadHttpPostParams(url, postData);
        Map<String, String> headers = new HashMap<String, String>();
        headers.put("Content-Type", "application/x-www-form-urlencoded");
        params.setExtraHeaders(headers);
        loadUrl(params, /* navigationInitiator= */ null);
    }

    private static String fixupMimeType(String mimeType) {
        return TextUtils.isEmpty(mimeType) ? "text/html" : mimeType;
    }

    private static String fixupData(String data) {
        return TextUtils.isEmpty(data) ? "" : data;
    }

    private static String fixupBase(String url) {
        return TextUtils.isEmpty(url) ? ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL : url;
    }

    private static String fixupHistory(String url) {
        return TextUtils.isEmpty(url) ? ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL : url;
    }

    private static boolean isBase64Encoded(String encoding) {
        return "base64".equals(encoding);
    }

    /** WebView.loadData. */
    public void loadData(String data, String mimeType, String encoding) {
        if (TRACE) Log.i(TAG, "%s loadData", this);
        if (isDestroyed(WARN)) return;
        if (data != null && data.contains("#") && !isBase64Encoded(encoding)) {
            if (CompatQuirks.isEnabled(CompatQuirks.Quirk.FIXUP_OCTOTHORPES_IN_LOAD_DATA)) {
                // As of Chromium M72, data URI parsing strictly enforces encoding of '#'. To
                // support WebView applications which were not expecting this change, we do it for
                // them.
                data = fixupOctothorpesInLoadDataContent(data);
            }
        }
        loadUrl(
                LoadUrlParams.createLoadDataParams(
                        fixupData(data), fixupMimeType(mimeType), isBase64Encoded(encoding)),
                /* navigationInitiator= */ null);
    }

    /**
     * Helper method to fixup content passed to {@link #loadData} which may not have had '#'
     * characters encoded correctly. Historically Chromium did not strictly enforce the encoding of
     * '#' characters in Data URLs; they would be treated both as renderable content and as
     * potential URL fragments for DOM id matching. This behavior changed in Chromium M72 where
     * stricter parsing was enforced; the first '#' character now marks the end of the renderable
     * section and the start of the DOM fragment.
     *
     * @param data The content passed to {@link #loadData}, which may contain unencoded '#'s.
     * @return A version of the input with '#' characters correctly encoded, preserving any DOM id
     *     selector which may have been present in the original.
     */
    @VisibleForTesting
    public static String fixupOctothorpesInLoadDataContent(String data) {
        // If the data may have had a valid DOM selector, we duplicate the selector and append it as
        // a proper URL fragment. For example, "<a id='target'>Target</a>#target" will be converted
        // to "<a id='target'>Target</a>%23target#target". This preserves both the rendering (which
        // should render 'Target#target' on the page) and the DOM selector behavior (which should
        // scroll to the anchor).
        Matcher matcher = sDataURLWithSelectorPattern.matcher(data);
        String suffix = matcher.matches() ? matcher.group(1) : "";
        return data.replace("#", "%23") + suffix;
    }

    private @UrlScheme int schemeForUrl(@Nullable String url) {
        if (url == null || url.equals(ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL)) {
            return UrlScheme.EMPTY;
        } else if (url.startsWith("http:")) {
            return UrlScheme.HTTP_SCHEME;
        } else if (url.startsWith("https:")) {
            return UrlScheme.HTTPS_SCHEME;
        } else if (sFileAndroidAssetPattern.matcher(url).matches()) {
            return UrlScheme.FILE_ANDROID_ASSET_SCHEME;
        } else if (url.startsWith("file:")) {
            return UrlScheme.FILE_SCHEME;
        } else if (url.startsWith("ftp:")) {
            return UrlScheme.FTP_SCHEME;
        } else if (url.startsWith("data:")) {
            return UrlScheme.DATA_SCHEME;
        } else if (url.startsWith("javascript:")) {
            return UrlScheme.JAVASCRIPT_SCHEME;
        } else if (url.startsWith("about:")) {
            return UrlScheme.ABOUT_SCHEME;
        } else if (url.startsWith("chrome:")) {
            return UrlScheme.CHROME_SCHEME;
        } else if (url.startsWith("blob:")) {
            return UrlScheme.BLOB_SCHEME;
        } else if (url.startsWith("content:")) {
            return UrlScheme.CONTENT_SCHEME;
        } else if (url.startsWith("intent:")) {
            return UrlScheme.INTENT_SCHEME;
        }
        return UrlScheme.UNKNOWN_SCHEME;
    }

    /** WebView.loadDataWithBaseURL. */
    public void loadDataWithBaseURL(
            String baseUrl, String data, String mimeType, String encoding, String historyUrl) {
        if (TRACE) Log.i(TAG, "%s loadDataWithBaseURL=%s", this, baseUrl);
        if (isDestroyed(WARN)) return;

        data = fixupData(data);
        mimeType = fixupMimeType(mimeType);
        LoadUrlParams loadUrlParams;
        baseUrl = fixupBase(baseUrl);
        historyUrl = fixupHistory(historyUrl);

        if (baseUrl.startsWith("data:")) {
            RecordHistogram.recordCount1MHistogram(
                    "Android.WebView.LoadDataWithBaseUrl.DataSize.DataScheme", data.length());
            // For backwards compatibility with WebViewClassic, we use the value of |encoding|
            // as the charset, as long as it's not "base64".
            boolean isBase64 = isBase64Encoded(encoding);
            loadUrlParams =
                    LoadUrlParams.createLoadDataParamsWithBaseUrl(
                            data,
                            mimeType,
                            isBase64,
                            baseUrl,
                            historyUrl,
                            isBase64 ? null : encoding);
        } else {
            RecordHistogram.recordCount1MHistogram(
                    "Android.WebView.LoadDataWithBaseUrl.DataSize.NonDataScheme", data.length());
            // When loading data with a non-data: base URL, the classic WebView would effectively
            // "dump" that string of data into the WebView without going through regular URL
            // loading steps such as decoding URL-encoded entities. We achieve this same behavior by
            // base64 encoding the data that is passed here and then loading that as a data: URL.
            loadUrlParams =
                    LoadUrlParams.createLoadDataParamsWithBaseUrl(
                            Base64.encodeToString(
                                    data.getBytes(StandardCharsets.UTF_8), Base64.DEFAULT),
                            mimeType,
                            true,
                            baseUrl,
                            historyUrl,
                            "utf-8");
        }

        // This is a workaround for an issue with PlzNavigate and one of Samsung's OEM mail apps.
        // See http://crbug.com/781535.
        if (isSamsungMailApp() && SAMSUNG_WORKAROUND_BASE_URL.equals(loadUrlParams.getBaseUrl())) {
            PostTask.postDelayedTask(
                    TaskTraits.UI_DEFAULT,
                    () -> loadUrl(loadUrlParams, /* navigationInitiator= */ null),
                    SAMSUNG_WORKAROUND_DELAY);
            return;
        }
        loadUrl(loadUrlParams, /* navigationInitiator= */ null);
    }

    /**
     * Load url without fixing up the url string. Consumers of ContentView are responsible for
     * ensuring the URL passed in is properly formatted (i.e. the scheme has been added if left off
     * during user input).
     *
     * @param params Parameters for this load.
     * @param navigationInitiator Optional navigation initiator to attach to this load.
     */
    @VisibleForTesting
    public void loadUrl(
            LoadUrlParams params, @Nullable @AwNavigationInitiator Integer navigationInitiator) {
        // Drain any pending prefetch requests from the queue.
        // TODO (crbug.com/363939616) Clean this up once prefetch infra supports bg thread.
        mBrowserContext.getPrefetchManager().executeQueuedPrefetchRequests();

        if (params.getLoadUrlType() == LoadURLType.DATA && !params.isBaseUrlDataScheme()) {
            // This allows data URLs with a non-data base URL access to file:///android_asset/ and
            // file:///android_res/ URLs. If AwSettings.getAllowFileAccess permits, it will also
            // allow access to file:// URLs (subject to OS level permission checks). It also allows
            // access to content:// URLs if AwSettings.getAllowContentAccess permits.
            params.setCanLoadLocalResources(true);
            AwContentsJni.get().grantLocalSchemeAccessToChildProcess(mNativeAwContents);
        }

        // If we are reloading the same url, then set transition type as reload.
        if (params.getUrl() != null
                && params.getUrl().equals(mWebContents.getLastCommittedUrl().getSpec())
                && params.getTransitionType() == PageTransition.TYPED) {
            params.setTransitionType(PageTransition.RELOAD);
        } else if (navigationInitiator != null) {
            assert params.getNavigationUIDataSupplier() == null;
            @AwNavigationInitiator int initiatorId = navigationInitiator;
            params.setNavigationUIDataSupplier(
                    () -> AwContentsJni.get().createNavigationUIData(initiatorId));
        }
        params.setTransitionType(params.getTransitionType() | PageTransition.FROM_API);

        // For WebView, always use the user agent override, which is set
        // every time the user agent in AwSettings is modified.
        params.setOverrideUserAgent(UserAgentOverrideOption.TRUE);

        // We don't pass extra headers to the content layer, as WebViewClassic
        // was adding them in a very narrow set of conditions. See http://crbug.com/306873
        // However, if the embedder is attempting to inject a Referer header for their
        // loadUrl call, then we set that separately and remove it from the extra headers map/
        final String referer = "referer";
        Map<String, String> extraHeaders = params.getExtraHeaders();
        if (extraHeaders != null) {
            for (String header : extraHeaders.keySet()) {
                if (referer.equals(header.toLowerCase(Locale.US))) {
                    params.setReferrer(
                            new Referrer(extraHeaders.remove(header), ReferrerPolicy.DEFAULT));
                    params.setExtraHeaders(extraHeaders);
                    break;
                }
            }
        }

        AwContentsJni.get()
                .setExtraHeadersForUrl(
                        mNativeAwContents,
                        params.getUrl(),
                        params.getExtraHttpRequestHeadersString());
        params.setExtraHeaders(new HashMap<String, String>());

        // Ideally, the URL would only be "fixed" for user input (e.g. for URLs
        // entered into the Omnibox), but some WebView API consumers rely on
        // the legacy behavior where all navigations were subject to the
        // "fixing".  See also https://crbug.com/1145717.
        params.setUrl(UrlFormatter.fixupUrl(params.getUrl()).getPossiblyInvalidSpec());

        AwLoadUrlMetricsObserver.setPendingLoadUrlTimestamp(
                SystemClock.uptimeMillis(), mWebContents);
        NavigationResult result = mNavigationController.loadUrl(params);
        boolean success = result.getNavigationHandle() != null;
        RecordHistogram.recordBooleanHistogram("Android.WebView.LoadUrl.Success", success);

        if (!success) {
            RecordHistogram.recordEnumeratedHistogram(
                    "Android.WebView.LoadUrl.FailureScheme",
                    schemeForUrl(params.getUrl()),
                    UrlScheme.COUNT);
        }

        // The behavior of WebViewClassic uses the populateVisitedLinks callback in WebKit.
        // Chromium does not use this use code path and the best emulation of this behavior to call
        // request visited links once on the first URL load of the WebView.
        if (!mHasRequestedVisitedHistoryFromClient) {
            mHasRequestedVisitedHistoryFromClient = true;
            requestVisitedHistoryFromClient();
        }
    }

    /**
     * Get the URL of the current page. This is the visible URL of the {@link WebContents} which may
     * be a pending navigation or the last committed URL. For the last committed URL use
     * #getLastCommittedUrl().
     *
     * @return The URL of the current page or null if it's empty.
     */
    public String getUrl() {
        if (TRACE) Log.i(TAG, "%s getUrl", this);
        if (isDestroyed(WARN)) return null;
        GURL url = mWebContents.getVisibleUrl();
        if (url == null || url.getSpec().trim().isEmpty()) return null;
        return url.getSpec();
    }

    /**
     * Gets the last committed URL. It represents the current page that is displayed in WebContents.
     * It represents the current security context.
     *
     * @return The URL of the current page or null if it's empty.
     */
    public String getLastCommittedUrl() {
        if (TRACE) Log.i(TAG, "%s getLastCommittedUrl", this);
        if (isDestroyed(NO_WARN)) return null;
        GURL url = mWebContents.getLastCommittedUrl();
        if (url == null || url.isEmpty()) return null;
        return url.getSpec();
    }

    public void setBackgroundColor(int color) {
        if (TRACE) Log.i(TAG, "%s setBackgroundColor=%x", this, color);
        mBaseBackgroundColor = color;
        mDidInitBackground = true;
        if (!isDestroyed(WARN)) {
            AwContentsJni.get().setBackgroundColor(mNativeAwContents, color);
        }
    }

    public int getEffectiveBackgroundColorForTesting() {
        return getEffectiveBackgroundColor();
    }

    int getEffectiveBackgroundColor() {
        // Do not ask the WebContents for the background color, as it will always
        // report white prior to initial navigation or post destruction,  whereas we want
        // to use the client supplied base value in those cases.
        if (isDestroyed(NO_WARN)) {
            return mBaseBackgroundColor;
        } else if (!mContentsClient.isCachedRendererBackgroundColorValid()) {
            // In force dark mode or the dark style preferred , if background color not set,
            // this cause a white flash, just show black background.
            if ((mSettings.isForceDarkApplied() || mSettings.prefersDarkFromTheme())
                    && !mDidInitBackground) {
                return Color.BLACK;
            }
            return mBaseBackgroundColor;
        }
        return mContentsClient.getCachedRendererBackgroundColor();
    }

    public boolean isMultiTouchZoomSupported() {
        return mSettings.supportsMultiTouchZoom();
    }

    public View getZoomControlsViewForTest() {
        return mZoomControls.getZoomControlsViewForTest();
    }

    public AwZoomControls getZoomControlsForTest() {
        return mZoomControls;
    }

    @VisibleForTesting
    public int getEdgeEffectColor() {
        return mOverScrollHelper.getEdgeEffectColor();
    }

    /**
     * @see View#setOverScrollMode(int)
     */
    public void setOverScrollMode(int mode) {
        if (TRACE) Log.i(TAG, "%s setOverScrollMode", this);
        mOverScrollHelper.setOverScrollMode(mode, mContext);
    }

    /**
     * @see android.webkit.WebView#requestChildRectangleOnScreen(View, Rect, boolean)
     */
    public boolean requestChildRectangleOnScreen(View child, Rect rect, boolean immediate) {
        if (isDestroyed(WARN)) return false;

        // The contract of `ViewGroup.requestChildRectangleOnScreen()` states that `child` must be
        // a direct child of the receiver in the view hierarchy, yet crbug.com/523153630
        // demonstrates embedding apps passing the same WebView instance as both the receiver and
        // `child`, and Android CTS test `WebViewTest.testRequestChildRectangleOnScreen()` has the
        // same behaviour, so we support identical child and parent but make sure that the offset
        // from child to parent coordinates passed to the scroll offset manager is zero. These
        // checks are gated behind AccessibilityMagnificationFollowsFocus so they can be disabled
        // if incorrect.
        boolean flagEnabled = ContentFeatureList.isAccessibilityMagnificationFollowsFocusEnabled();
        if ((child == null || (child != mContainerView && child.getParent() != mContainerView))
                && flagEnabled) {
            return false;
        }

        int childOffsetX;
        int childOffsetY;
        if (child == mContainerView && flagEnabled) {
            childOffsetX = 0;
            childOffsetY = 0;
        } else {
            childOffsetX = child.getLeft() - child.getScrollX();
            childOffsetY = child.getTop() - child.getScrollY();
        }

        return mScrollOffsetManager.requestChildRectangleOnScreen(
                childOffsetX, childOffsetY, rect, immediate);
    }

    /**
     * @see android.webkit.WebView#stopLoading()
     */
    public void stopLoading() {
        if (TRACE) Log.i(TAG, "%s stopLoading", this);
        if (!isDestroyed(WARN)) mWebContents.stop();
    }

    /**
     * @see android.webkit.WebView#reload()
     */
    public void reload() {
        if (TRACE) Log.i(TAG, "%s reload", this);
        if (!isDestroyed(WARN)) mNavigationController.reload(true);
    }

    /**
     * @see android.webkit.WebView#canGoBack()
     */
    public boolean canGoBack() {
        return isDestroyed(WARN) ? false : mNavigationController.canGoBack();
    }

    /**
     * @see android.webkit.WebView#goBack()
     */
    public void goBack() {
        if (TRACE) Log.i(TAG, "%s goBack", this);
        if (!isDestroyed(WARN) && mNavigationController.canGoBack()) {
            mNavigationController.goBack();
        }
    }

    /**
     * @see android.webkit.WebView#canGoForward()
     */
    public boolean canGoForward() {
        return isDestroyed(WARN) ? false : mNavigationController.canGoForward();
    }

    /**
     * @see android.webkit.WebView#goForward()
     */
    public void goForward() {
        if (TRACE) Log.i(TAG, "%s goForward", this);
        if (!isDestroyed(WARN) && mNavigationController.canGoForward()) {
            mNavigationController.goForward();
        }
    }

    /**
     * @see android.webkit.WebView#canGoBackOrForward(int)
     */
    public boolean canGoBackOrForward(int steps) {
        return isDestroyed(WARN) ? false : mNavigationController.canGoToOffset(steps);
    }

    /**
     * @see android.webkit.WebView#goBackOrForward(int)
     */
    public void goBackOrForward(int steps) {
        if (TRACE) Log.i(TAG, "%s goBackOrForward=%d", this, steps);
        if (!canGoBackOrForward(steps)) {
            return;
        }
        if (!isDestroyed(WARN)) mNavigationController.goToOffset(steps);
    }

    /**
     * @see android.webkit.WebView#pauseTimers()
     */
    public void pauseTimers() {
        if (TRACE) Log.i(TAG, "%s pauseTimers", this);
        if (!isDestroyed(WARN)) {
            ContentViewStatics.setWebKitSharedTimersSuspended(true);
        }
    }

    /**
     * @see android.webkit.WebView#resumeTimers()
     */
    public void resumeTimers() {
        if (TRACE) Log.i(TAG, "%s resumeTimers", this);
        if (!isDestroyed(WARN)) {
            ContentViewStatics.setWebKitSharedTimersSuspended(false);
        }
    }

    /**
     * @see android.webkit.WebView#onPause()
     */
    public void onPause() {
        if (TRACE) Log.i(TAG, "%s onPause", this);
        if (mIsPaused || isDestroyed(NO_WARN)) return;
        mIsPaused = true;
        AwContentsJni.get().setIsPaused(mNativeAwContents, mIsPaused);

        // Geolocation is paused/resumed via the page visibility mechanism.
        updateWebContentsVisibility();
    }

    /**
     * @see android.webkit.WebView#onResume()
     */
    public void onResume() {
        if (TRACE) Log.i(TAG, "%s onResume", this);
        if (!mIsPaused || isDestroyed(NO_WARN)) return;
        mIsPaused = false;
        AwContentsJni.get().setIsPaused(mNativeAwContents, mIsPaused);
        updateWebContentsVisibility();
    }

    /**
     * @see android.webkit.WebView#isPaused()
     */
    public boolean isPaused() {
        if (TRACE) Log.i(TAG, "%s isPaused", this);
        return isDestroyed(WARN) ? false : mIsPaused;
    }

    /**
     * Clears the resource cache. Note that the cache is per-application, so this will clear the
     * cache for all WebViews used.
     *
     * @param includeDiskFiles if false, only the RAM cache is cleared
     */
    public void clearCache(boolean includeDiskFiles) {
        if (TRACE) Log.i(TAG, "%s clearCache", this);
        if (!isDestroyed(WARN)) {
            AwContentsJni.get().clearCache(mNativeAwContents, includeDiskFiles);
        }
    }

    public void documentHasImages(Message message) {
        if (TRACE) Log.i(TAG, "%s documentHasImages", this);
        if (!isDestroyed(WARN)) {
            AwContentsJni.get().documentHasImages(mNativeAwContents, message);
        }
    }

    public void saveWebArchive(
            final String basename, boolean autoname, final Callback<String> callback) {
        if (TRACE) Log.i(TAG, "%s saveWebArchive=%s", this, basename);
        if (!autoname) {
            saveWebArchiveInternal(basename, callback);
            return;
        }
        // If auto-generating the file name, handle the name generation on a background thread
        // as it will require I/O access for checking whether previous files existed.
        new AsyncTask<String>() {
            @Override
            protected String doInBackground() {
                return generateArchiveAutoNamePath(getOriginalUrl(), basename);
            }

            @Override
            protected void onPostExecute(String result) {
                saveWebArchiveInternal(result, callback);
            }
        }.executeOnExecutor(AsyncTask.THREAD_POOL_EXECUTOR);
    }

    public String getOriginalUrl() {
        if (TRACE) Log.i(TAG, "%s getOriginalUrl", this);
        if (isDestroyed(WARN)) return null;
        NavigationHistory history = getNavigationHistory();
        int currentIndex = history.getCurrentEntryIndex();
        // The current entry will always exist, but only return it if it is not
        // the initial NavigationEntry, to preserve legacy behavior. This is
        // because initial NavigationEntries used to not exist (see
        // https://crbug.com/524208), and the API used to return null when
        // no navigation had committed. Keeping the legacy behavior prevents
        // unexpected breakages on things that depend on it. See also
        // https://crbug.com/1277414.
        if (!history.getEntryAtIndex(currentIndex).isInitialEntry()) {
            return history.getEntryAtIndex(currentIndex).getOriginalUrl().getSpec();
        }

        // When there is no committed navigation, return null.
        return null;
    }

    /**
     * @see NavigationController#getNavigationHistory()
     */
    public NavigationHistory getNavigationHistory() {
        return isDestroyed(WARN) ? null : mNavigationController.getNavigationHistory();
    }

    /**
     * @see android.webkit.WebView#getTitle()
     */
    public String getTitle() {
        if (TRACE) Log.i(TAG, "%s getTitle", this);
        return isDestroyed(WARN) ? null : mWebContents.getTitle();
    }

    public Color getThemeColor() {
        if (TRACE) Log.i(TAG, "%s getThemeColor", this);
        int color = isDestroyed(WARN) ? Color.TRANSPARENT : mWebContents.getThemeColor();
        return Color.valueOf(color);
    }

    /**
     * @see android.webkit.WebView#clearHistory()
     */
    public void clearHistory() {
        if (TRACE) Log.i(TAG, "%s clearHistory", this);
        if (!isDestroyed(WARN)) mNavigationController.clearHistory();
    }

    /**
     * @see android.webkit.WebView#getCertificate()
     */
    public SslCertificate getCertificate() {
        if (TRACE) Log.i(TAG, "%s getCertificate", this);
        return isDestroyed(WARN)
                ? null
                : SslUtil.getCertificateFromDerBytes(
                        AwContentsJni.get().getCertificate(mNativeAwContents));
    }

    /**
     * @see android.webkit.WebView#clearSslPreferences()
     */
    public void clearSslPreferences() {
        if (TRACE) Log.i(TAG, "%s clearSslPreferences", this);
        if (!isDestroyed(WARN)) mNavigationController.clearSslPreferences();
    }

    /**
     * Method to return all hit test values relevant to public WebView API. Note that this expose
     * more data than needed for WebView.getHitTestResult. Unsafely returning reference to mutable
     * internal object to avoid excessive garbage allocation on repeated calls.
     */
    public HitTestData getLastHitTestResult() {
        if (TRACE) Log.i(TAG, "%s getLastHitTestResult", this);
        if (isDestroyed(WARN)) return null;
        AwContentsJni.get().updateLastHitTestData(mNativeAwContents);
        return mPossiblyStaleHitTestData;
    }

    /**
     * @see android.webkit.WebView#requestFocusNodeHref()
     */
    public void requestFocusNodeHref(Message msg) {
        if (TRACE) Log.i(TAG, "%s requestFocusNodeHref", this);
        if (msg == null || isDestroyed(WARN)) return;

        AwContentsJni.get().updateLastHitTestData(mNativeAwContents);
        Bundle data = msg.getData();

        // In order to maintain compatibility with the old WebView's implementation,
        // the absolute (full) url is passed in the |url| field, not only the href attribute.
        data.putString("url", mPossiblyStaleHitTestData.href);
        data.putString("title", mPossiblyStaleHitTestData.anchorText);
        data.putString("src", mPossiblyStaleHitTestData.imgSrc);
        msg.setData(data);
        msg.sendToTarget();
    }

    /**
     * @see android.webkit.WebView#requestImageRef()
     */
    public void requestImageRef(Message msg) {
        if (TRACE) Log.i(TAG, "%s requestImageRef", this);
        if (msg == null || isDestroyed(WARN)) return;

        AwContentsJni.get().updateLastHitTestData(mNativeAwContents);
        Bundle data = msg.getData();
        data.putString("url", mPossiblyStaleHitTestData.imgSrc);
        msg.setData(data);
        msg.sendToTarget();
    }

    @VisibleForTesting
    public float getPageScaleFactor() {
        return mPageScaleFactor;
    }

    private float getDeviceScaleFactor() {
        return mWindowAndroid.getWindowAndroid().getDisplay().getDipScale();
    }

    /**
     * Add a JavaScript snippet that will run after the document has been created, but before any
     * script in the document executes. Note that calling this method multiple times will add
     * multiple scripts. Added scripts will take effect from the next navigation. If want to remove
     * previously set script, use the returned ScriptHandler object to do so. Any JavaScript objects
     * injected by addWebMessageListener() or addJavascriptInterface() will be available to use in
     * this script. Scripts can be removed using the ScriptHandler object returned when they were
     * added. The DOM tree may not be ready at the moment that the script runs.
     *
     * <p>If multiple scripts are added, they will be executed in the same order they were added.
     *
     * @param script The JavaScript snippet to be run.
     * @param allowedOriginRules The JavaScript snippet will run on every frame whose origin matches
     *     any one of the allowedOriginRules.
     * @return A {@link ScriptHandler} for removing the script.
     * @throws IllegalArgumentException if one of the allowedOriginRules is invalid or one of
     *     jsObjectName and allowedOriginRules is {@code null}.
     */
    public ScriptHandler addDocumentStartJavaScript(String script, String[] allowedOriginRules) {
        return addJavaScriptOnEvent(
                script, DocumentInjectionTime.DOCUMENT_START, allowedOriginRules, PAGE_WORLD_NAME);
    }

    /**
     * Add a JavaScript snippet that will run at the specified injection time. Note that calling
     * this method multiple times will add multiple scripts. Added scripts will take effect from the
     * next navigation. If want to remove previously set script, use the returned ScriptHandler
     * object to do so. Any JavaScript objects injected by addWebMessageListener() or
     * addJavascriptInterface() will be available to use in this script if they are added to the
     * same world as this script. Note that addJavascriptInterface does not support isolated worlds
     * at this time. Scripts can be removed using the ScriptHandler object returned when they were
     * added. The DOM tree may not be ready for document start javascript when those scripts run.
     *
     * <p>If multiple scripts are added, they will be executed in the same order they were added.
     *
     * @param script The JavaScript snippet to be run.
     * @param injectionEvent The event to inject scripts on: documentstart or documentend.
     * @param allowedOriginRules The JavaScript snippet will run on every frame whose origin matches
     *     any one of the allowedOriginRules.
     * @param worldName The world that this script should run in.
     * @return A {@link ScriptHandler} for removing the script.
     * @throws IllegalArgumentException if one of the allowedOriginRules is invalid or one of
     *     jsObjectName and allowedOriginRules is {@code null}, or the world is an isolated world
     *     and has not been previously registered.
     */
    public ScriptHandler addJavaScriptOnEvent(
            String script,
            @DocumentInjectionTime.EnumType int injectionEvent,
            String[] allowedOriginRules,
            String worldName) {
        if (TRACE) Log.i(TAG, "%s addJavaScriptOnEvent", this);
        if (isDestroyed(WARN)) return null;
        if (script == null) {
            throw new IllegalArgumentException("script shouldn't be null.");
        }
        if (!mJsWorldNameIds.containsKey(worldName)) {
            throw new IllegalArgumentException("worldName [" + worldName + "] is not registered.");
        }

        for (int i = 0; i < allowedOriginRules.length; ++i) {
            if (TextUtils.isEmpty(allowedOriginRules[i])) {
                throw new IllegalArgumentException(
                        "allowedOriginRules[" + i + "] shouldn't be null or empty");
            }
        }

        return new ScriptHandler(
                this,
                AwContentsJni.get()
                        .addPersistentJavaScript(
                                mNativeAwContents,
                                script,
                                injectionEvent,
                                allowedOriginRules,
                                mJsWorldNameIds.get(worldName)));
    }

    /* package */ void removeDocumentStartJavaScript(int scriptId) {
        if (isDestroyed(WARN)) return;
        AwContentsJni.get().removePersistentJavaScript(mNativeAwContents, scriptId);
    }

    /**
     * Add the {@link WebMessageListener} to AwContents, it will also inject the JavaScript object
     * with the given name to frames that have origins matching the allowedOriginRules. Note that
     * this call will not inject the JS object immediately. The JS object will be injected only for
     * future navigations (in DidClearWindowObject).
     *
     * @param jsObjectName The name for the injected JavaScript object for this {@link
     *     WebMessageListener}.
     * @param allowedOriginRules A list of matching rules for the allowed origins. The JavaScript
     *     object will be injected when the frame's origin matches any one of the allowed origins.
     *     If a wildcard "*" is provided, it will inject JavaScript object to all frames.
     * @param listener The {@link WebMessageListener} to be called when received onPostMessage().
     * @throws IllegalArgumentException if one of the allowedOriginRules is invalid or one of
     *     jsObjectName and allowedOriginRules is {@code null}.
     * @throws NullPointerException if listener is {@code null}.
     */
    public void addWebMessageListener(
            String jsObjectName, String[] allowedOriginRules, WebMessageListener listener) {
        addWebMessageListener(jsObjectName, allowedOriginRules, listener, PAGE_WORLD_NAME);
    }

    /**
     * Add the {@link WebMessageListener} to AwContents, it will also inject the JavaScript object
     * with the given name to frames that have origins matching the allowedOriginRules. Note that
     * this call will not inject the JS object immediately. The JS object will be injected only for
     * future navigations (in DidClearWindowObject). This flavor allows specifying which world the
     * object will be accessible in.
     *
     * @param jsObjectName The name for the injected JavaScript object for this {@link
     *     WebMessageListener}.
     * @param allowedOriginRules A list of matching rules for the allowed origins. The JavaScript
     *     object will be injected when the frame's origin matches any one of the allowed origins.
     *     If a wildcard "*" is provided, it will inject JavaScript object to all frames.
     * @param listener The {@link WebMessageListener} to be called when received onPostMessage().
     * @param worldName The name of the world to execute the listener in.
     * @throws IllegalArgumentException if one of the allowedOriginRules is invalid or one of
     *     jsObjectName and allowedOriginRules is {@code null} or if the world is not previously
     *     registered.
     * @throws NullPointerException if listener is {@code null}.
     */
    public void addWebMessageListener(
            String jsObjectName,
            String[] allowedOriginRules,
            WebMessageListener listener,
            String worldName) {
        if (TRACE) Log.i(TAG, "%s addWebMessageListener=%s", this, jsObjectName);
        if (isDestroyed(WARN)) return;
        if (listener == null) {
            throw new NullPointerException("listener shouldn't be null");
        }
        if (!mJsWorldNameIds.containsKey(worldName)) {
            throw new IllegalArgumentException("worldName [" + worldName + "] is not registered.");
        }

        if (TextUtils.isEmpty(jsObjectName)) {
            throw new IllegalArgumentException("jsObjectName shouldn't be null or empty string");
        }

        for (int i = 0; i < allowedOriginRules.length; ++i) {
            if (TextUtils.isEmpty(allowedOriginRules[i])) {
                throw new IllegalArgumentException(
                        "allowedOriginRules[" + i + "] is null or empty");
            }
        }

        final String exceptionMessage =
                AwContentsJni.get()
                        .addWebMessageListener(
                                mNativeAwContents,
                                new WebMessageListenerHolder(listener),
                                jsObjectName,
                                allowedOriginRules,
                                mJsWorldNameIds.get(worldName));

        if (!TextUtils.isEmpty(exceptionMessage)) {
            throw new IllegalArgumentException(exceptionMessage);
        }
    }

    /**
     * Removes the {@link WebMessageListener} added by {@link addWebMessageListener}. This call will
     * immediately remove the JavaScript object/WebMessageListener mapping pair. So any messages
     * from the JavaScript object will be dropped. However the JavaScript object will only be
     * removed for future navigations. This removes the WebMessageListener from the page world.
     */
    public void removeWebMessageListener(String jsObjectName) {
        removeWebMessageListener(jsObjectName, PAGE_WORLD_NAME);
    }

    /**
     * Removes the {@link WebMessageListener} added by {@link addWebMessageListener}. This call will
     * immediately remove the JavaScript object/WebMessageListener mapping pair. So any messages
     * from the JavaScript object will be dropped. However the JavaScript object will only be
     * removed for future navigations. This removes the WebMessageListener from the world specified.
     */
    public void removeWebMessageListener(String jsObjectName, String world) {
        if (TRACE) Log.i(TAG, "%s removeWebMessageListener=%s", this, jsObjectName);
        if (isDestroyed(WARN)) return;
        AwContentsJni.get()
                .removeWebMessageListener(
                        mNativeAwContents, jsObjectName, mJsWorldNameIds.get(world));
    }

    /**
     * Configures Google Account Mirroring.
     *
     * <p>By setting a callback and optional gaiaId, WebView will send a `X-Chrome-Connected` header
     * to Google login domains, which changes the web behavior so account changes can be handled by
     * the embedder.
     *
     * <p>This header will contain the value of {@code gaiaId} when sent to Google Drive and Google
     * Docs, since those domains need it for correct account management. If the user is not
     * currently signed in, the value should just be empty. The {@code gaiaId} value is ignored for
     * all other domains.
     *
     * <p>Call with a {@code null} callback value to disable mirroring.
     *
     * @param gaiaId The current gaia ID. Empty string if the user is not signed in.
     * @param callback The callback to invoke when a Google accounts event occurs.
     */
    public void configureGoogleAccountMirroring(
            @NonNull String gaiaId, @Nullable Consumer<GoogleAccountsEvent> callback) {
        if (TRACE) Log.i(TAG, "%s configureGoogleAccountMirroring", this);
        if (isDestroyed(WARN)) return;
        mGoogleAccountsCallback = callback;
        mGoogleAccountsGaiaId = gaiaId != null ? gaiaId : "";
        AwContentsJni.get()
                .setGoogleAccountMirroringEnabled(
                        mNativeAwContents, callback != null, mGoogleAccountsGaiaId);
    }

    @CalledByNative
    private void onGoogleAccountsRequest(
            int serviceType,
            @JniType("std::string") String continueUrl,
            boolean isOutermostMainFrame,
            boolean isNavigationRequest) {

        if (isDestroyed(NO_WARN)) return;
        if (mGoogleAccountsCallback != null) {
            mGoogleAccountsCallback.accept(
                    new GoogleAccountsEvent(
                            serviceType, continueUrl, isOutermostMainFrame, isNavigationRequest));
        }
    }

    /**
     * Registers the Javascript world for later use.
     *
     * <p>If the same world has been created before, it will return the previously created world.
     *
     * @param name The name of the world to register.
     * @return The id of the registered world.
     * @throws IllegalStateException if there are too many worlds created.
     */
    public int registerJavaScriptWorld(String name) {
        if (mJsWorldNameIds.containsKey(name)) {
            return mJsWorldNameIds.get(name);
        }
        if (mJsWorldNameIds.size() >= MAX_JS_WORLDS) {
            throw new IllegalStateException("Maximum number of JS worlds reached.");
        }
        int id = mJsWorldNameIds.size();
        mJsWorldNameIds.put(name, id);
        return id;
    }

    /**
     * @see android.webkit.WebView#getScale()
     *     <p>Please note that the scale returned is the page scale multiplied by the screen density
     *     factor. See CTS WebViewTest.testSetInitialScale.
     */
    public float getScale() {
        if (TRACE) Log.i(TAG, "%s getScale", this);
        if (isDestroyed(WARN)) return 1;
        return mPageScaleFactor * getDeviceScaleFactor();
    }

    /**
     * @see android.webkit.WebView#flingScroll(int, int)
     */
    public void flingScroll(int velocityX, int velocityY) {
        if (TRACE) Log.i(TAG, "%s flingScroll", this);
        if (isDestroyed(WARN)) return;
        mWebContents
                .getEventForwarder()
                .startFling(
                        SystemClock.uptimeMillis(),
                        /* x= */ 0f,
                        /* y= */ 0f,
                        /* rawX= */ 0f,
                        /* rawY= */ 0f,
                        -velocityX,
                        -velocityY,
                        /* syntheticScroll= */ false,
                        /* preventBoosting= */ true,
                        /* isTouchpadEvent= */ false,
                        /* targetViewport= */ true);
    }

    /**
     * @see android.webkit.WebView#pageUp(boolean)
     */
    public boolean pageUp(boolean top) {
        if (TRACE) Log.i(TAG, "%s pageUp", this);
        if (isDestroyed(WARN)) return false;
        return mScrollOffsetManager.pageUp(top);
    }

    /**
     * @see android.webkit.WebView#pageDown(boolean)
     */
    public boolean pageDown(boolean bottom) {
        if (TRACE) Log.i(TAG, "%s pageDown", this);
        if (isDestroyed(WARN)) return false;
        return mScrollOffsetManager.pageDown(bottom);
    }

    /**
     * @see android.webkit.WebView#canZoomIn()
     */
    // This method uses the term 'zoom' for legacy reasons, but relates
    // to what chrome calls the 'page scale factor'.
    public boolean canZoomIn() {
        if (TRACE) Log.i(TAG, "%s canZoomIn", this);
        if (isDestroyed(WARN)) return false;
        final float zoomInExtent = mMaxPageScaleFactor - mPageScaleFactor;
        return zoomInExtent > ZOOM_CONTROLS_EPSILON;
    }

    /**
     * @see android.webkit.WebView#canZoomOut()
     */
    // This method uses the term 'zoom' for legacy reasons, but relates
    // to what chrome calls the 'page scale factor'.
    public boolean canZoomOut() {
        if (TRACE) Log.i(TAG, "%s canZoomOut", this);
        if (isDestroyed(WARN)) return false;
        final float zoomOutExtent = mPageScaleFactor - mMinPageScaleFactor;
        return zoomOutExtent > ZOOM_CONTROLS_EPSILON;
    }

    /**
     * @see android.webkit.WebView#zoomIn()
     */
    // This method uses the term 'zoom' for legacy reasons, but relates
    // to what chrome calls the 'page scale factor'.
    public boolean zoomIn() {
        if (!canZoomIn()) {
            return false;
        }
        zoomBy(ZoomConstants.ZOOM_IN_DELTA);
        return true;
    }

    /**
     * @see android.webkit.WebView#zoomOut()
     */
    // This method uses the term 'zoom' for legacy reasons, but relates
    // to what chrome calls the 'page scale factor'.
    public boolean zoomOut() {
        if (!canZoomOut()) {
            return false;
        }
        zoomBy(ZoomConstants.ZOOM_OUT_DELTA);
        return true;
    }

    /** Resets the zoom to default */
    // This method uses the term 'zoom' for legacy reasons, but relates
    // to what chrome calls the 'page scale factor'.
    public boolean zoomReset() {
        zoomByInternal(ZoomConstants.ZOOM_RESET_DELTA);
        return true;
    }

    /**
     * @see android.webkit.WebView#zoomBy()
     */
    // This method uses the term 'zoom' for legacy reasons, but relates
    // to what chrome calls the 'page scale factor'.
    public void zoomBy(float delta) {
        if (delta < 0.01f || delta > 100.0f) {
            throw new IllegalStateException("zoom delta value outside [0.01, 100] range.");
        }
        zoomByInternal(delta);
    }

    private void zoomByInternal(float delta) {
        if (TRACE) Log.i(TAG, "%s zoomBy=%f", this, delta);
        if (isDestroyed(WARN)) return;
        AwContentsJni.get().zoomBy(mNativeAwContents, delta);
    }

    /**
     * @see android.webkit.WebView#invokeZoomPicker()
     */
    public void invokeZoomPicker() {
        if (TRACE) Log.i(TAG, "%s invokeZoomPicker", this);
        if (!isDestroyed(WARN)) mZoomControls.invokeZoomPicker();
    }

    /**
     * @see android.webkit.WebView#preauthorizePermission(Uri, long)
     */
    public void preauthorizePermission(Uri origin, long resources) {
        if (TRACE) Log.i(TAG, "%s preauthorizePermission=%s", this, origin);
        if (isDestroyed(NO_WARN)) return;
        AwContentsJni.get().preauthorizePermission(mNativeAwContents, origin.toString(), resources);
    }

    /**
     * @see WebContents#evaluateJavaScript(String, JavaScriptCallback)
     */
    public void evaluateJavaScript(String script, final Callback<String> callback) {
        if (TRACE) Log.i(TAG, "%s evaluateJavascript=%s", this, script);
        if (isDestroyed(WARN)) return;
        JavaScriptCallback jsCallback = null;
        if (callback != null) {
            jsCallback =
                    jsonResult -> {
                        // Post the application callback back to the current thread to ensure the
                        // application callback is executed without any native code on the stack.
                        // This so that any exception thrown by the application callback won't
                        // have to be propagated through a native call stack.
                        AwThreadUtils.postToCurrentLooper(callback.bind(jsonResult));
                    };
        }

        mHasEvaluatedJavascript = true;
        mWebContents.evaluateJavaScript(script, jsCallback);
    }

    public void evaluateJavaScriptForTests(String script, final Callback<String> callback) {
        if (TRACE) Log.i(TAG, "%s evaluateJavascriptForTests=%s", this, script);
        if (isDestroyed(NO_WARN)) return;
        JavaScriptCallback jsCallback = null;
        if (callback != null) {
            jsCallback = jsonResult -> callback.onResult(jsonResult);
        }

        mWebContents.evaluateJavaScriptForTests(script, jsCallback);
    }

    /**
     * Send a MessageEvent to main frame.
     *
     * @param messagePayload The message payload to send.
     * @param targetOrigin The expected target frame's origin.
     * @param sentPorts ports for the JavaScript MessageEvent.
     */
    public void postMessageToMainFrame(
            MessagePayload messagePayload, String targetOrigin, MessagePort[] sentPorts) {
        if (TRACE) Log.i(TAG, "%s postMessageToMainFrame", this);
        if (isDestroyed(WARN)) return;

        RenderFrameHost mainFrame = mWebContents.getMainFrame();
        // If the RenderFrameHost or the RenderFrame doesn't exist we couldn't post the message.
        if (mainFrame == null || !mainFrame.isRenderFrameLive()) return;

        if (messagePayload.getType() == MessagePayloadType.SHARED_ARRAY_BUFFER) {
            if (!mainFrame.isCrossOriginIsolated()) {
                throw new IllegalStateException(
                        "Cannot send SharedArrayBuffer to a frame that is not cross-origin"
                                + " isolated. If this was"
                                + " intended, consider allowing your origin with"
                                + " `Profile#setCrossOriginIsolatedAllowlist()`, and add the"
                                + " Document-Isolation-Policy header the page's response.");
            }
            // A SharedArrayBuffer cannot go over WebContents#postMessageToMainFrame: the
            // shared memory region backing it has no place in TransferableMessage, the
            // renderer-to-renderer message type, and content has no channel that can carry
            // it. Deliver it over WebView's own frame interface instead.
            //
            // That bypasses WebContentsImpl#postMessageToMainFrame, so the argument
            // handling it would have done has to happen here.
            if (sentPorts != null) {
                for (MessagePort port : sentPorts) {
                    if (port.isClosed() || port.isTransferred()) {
                        throw new IllegalStateException("Port is already closed or transferred");
                    }
                    if (port.isStarted()) {
                        throw new IllegalStateException("Port is already started");
                    }
                }
            }
            // Internally a wildcard target origin is the empty string.
            AwContentsJni.get()
                    .postSharedArrayBufferMessageToMainFrame(
                            mNativeAwContents,
                            messagePayload,
                            "*".equals(targetOrigin) ? "" : targetOrigin,
                            sentPorts);
            return;
        }

        mWebContents.postMessageToMainFrame(messagePayload, null, targetOrigin, sentPorts);
    }

    /** Creates a message channel and returns the ports for each end of the channel. */
    public MessagePort[] createMessageChannel() {
        if (TRACE) Log.i(TAG, "%s createMessageChannel", this);
        if (isDestroyed(WARN)) return null;
        return MessagePort.createPair();
    }

    public boolean hasAccessedInitialDocument() {
        if (TRACE) Log.i(TAG, "%s hasAccessedInitialDocument", this);
        if (isDestroyed(NO_WARN)) return false;
        return mWebContents.hasAccessedInitialDocument();
    }

    private WebContentsAccessibility getWebContentsAccessibility() {
        return WebContentsAccessibility.fromWebContents(mWebContents);
    }

    public void onProvideVirtualStructure(ViewStructure structure) {
        if (TRACE) Log.i(TAG, "%s onProvideVirtualStructure", this);
        if (isDestroyed(WARN)) return;
        if (!mWebContentsObserver.didEverCommitNavigation()) {
            // TODO(sgurun) write a test case for this condition crbug/605251
            structure.setChildCount(0);
            return;
        }
        // for webview, the platform already calculates the scroll (as it is a view) in
        // ViewStructure tree. Do not offset for it in the snapshop x,y position calculations.
        getWebContentsAccessibility().onProvideVirtualStructure(structure, true);
    }

    public void onProvideAutoFillVirtualStructure(ViewStructure structure, int flags) {
        if (TRACE) Log.i(TAG, "%s onProvideAutoFillVirtualStructure", this);
        if (mAutofillProvider != null) {
            mAutofillProvider.onProvideAutoFillVirtualStructure(structure, flags);
        }
    }

    public void autofill(final SparseArray<AutofillValue> values) {
        if (TRACE) Log.i(TAG, "%s autofill", this);
        if (mAutofillProvider != null) {
            mAutofillProvider.autofill(values);
        }
    }

    public boolean isSelectActionModeAllowed(int actionModeItem) {
        return (mSettings.getDisabledActionModeMenuItems() & actionModeItem) != actionModeItem;
    }

    // --------------------------------------------------------------------------------------------
    //  View and ViewGroup method implementations
    // --------------------------------------------------------------------------------------------

    /**
     * Starts an activity that returns a result to the given callback. Calls
     * android.view.View#startActivityForResult. A RuntimeException will be thrown by Android
     * framework if startActivityForResult is called with a non-Activity context.
     *
     * @param intent The intent that starts the activity.
     * @param callback The callback to receive the result from the activity.
     * @return Whether the activity was found.
     */
    public boolean startActivityForResult(Intent intent, WindowAndroid.IntentCallback callback) {
        // TODO(anukul.chand): check if we can replace existing implementation with WindowAndroid's
        //  intent dispatch handling/tracking.
        try {
            // We always use the default internal access delegate to start the activity
            // because it has access to the hidden API View#startActivityForResult.
            mPrimaryInternalAccessAdapter.super_startActivityForResult(intent, mNextRequestCode);
        } catch (ActivityNotFoundException e) {
            return false;
        }

        mOutstandingIntents.put(mNextRequestCode, callback);
        mNextRequestCode++;

        return true;
    }

    public void onActivityResult(int requestCode, int resultCode, Intent data) {
        if (TRACE) Log.i(TAG, "%s onActivityResult", this);
        if (isDestroyed(NO_WARN)) return;

        WindowAndroid.IntentCallback callback = mOutstandingIntents.get(requestCode);
        mOutstandingIntents.delete(requestCode);
        if (callback != null) {
            callback.onIntentCompleted(resultCode, data);
            return;
        }

        Log.e(TAG, "Received activity result for an unknown request code %d", requestCode);
    }

    private void cancelPendingIntents() {
        for (int i = mOutstandingIntents.size() - 1; i >= 0; i--) {
            onActivityResult(mOutstandingIntents.keyAt(i), Activity.RESULT_CANCELED, null);
        }
    }

    private static void recordIfAttachedToPopupWindow(View view) {
        ViewGroup.LayoutParams viewGroupParams = view.getRootView().getLayoutParams();
        if (viewGroupParams instanceof WindowManager.LayoutParams params) {
            if (params.type == WindowManager.LayoutParams.TYPE_APPLICATION_PANEL
                    || params.type == WindowManager.LayoutParams.TYPE_APPLICATION_ATTACHED_DIALOG) {
                recordUsedInPopupWindow(UsedInPopupWindow.IN_POPUP_WINDOW);
            } else {
                recordUsedInPopupWindow(UsedInPopupWindow.NOT_IN_POPUP_WINDOW);
            }
        } else {
            recordUsedInPopupWindow(UsedInPopupWindow.UNKNOWN);
        }
    }

    private static void recordUsedInPopupWindow(@UsedInPopupWindow int value) {
        RecordHistogram.recordEnumeratedHistogram(
                "Android.WebView.UsedInPopupWindow", value, UsedInPopupWindow.COUNT);
    }

    /**
     * @see android.view.View#onApplyWindowInsets(WindowInsets)
     */
    public WindowInsets onApplyWindowInsets(WindowInsets insets) {
        if (mDisplayCutoutController != null) {
            return mDisplayCutoutController.onApplyWindowInsets(insets);
        }
        return insets;
    }

    /**
     * @see android.view.View#onResolvePointerIcon(MotionEvent, int)
     */
    public PointerIcon onResolvePointerIcon(MotionEvent event, int pointerIndex) {
        return mStylusWritingController.resolvePointerIcon();
    }

    private void setViewVisibilityInternal(boolean visible) {
        mIsViewVisible = visible;
        if (!isDestroyed(NO_WARN)) {
            AwContentsJni.get().setViewVisibility(mNativeAwContents, mIsViewVisible);
        }
        postUpdateWebContentsVisibility();
    }

    private void setWindowVisibilityInternal(boolean visible) {
        mIsWindowVisible = visible;
        if (!isDestroyed(NO_WARN)) {
            AwContentsJni.get().setWindowVisibility(mNativeAwContents, mIsWindowVisible);
        }
        // Using TimeUtils to allow it being overridden in tests.
        mLastWindowVisibleTime = visible ? CURRENTLY_VISIBLE : TimeUtils.uptimeMillis();
        if (!visible) afterWindowHiddenTask();
        postUpdateWebContentsVisibility();
    }

    private void afterWindowHiddenTask() {
        try (TraceEvent e = TraceEvent.scoped("afterWindowHiddenTask")) {
            if (isDestroyed(NO_WARN)) return;
            if (mLastWindowVisibleTime == CURRENTLY_VISIBLE) return;

            long timeNotVisibleMs = TimeUtils.uptimeMillis() - mLastWindowVisibleTime;
            // Not in background for long enough.
            if (timeNotVisibleMs < FUNCTOR_RECLAIM_DELAY_MS) {
                // A task has been posted. If it's not far enough into the future, it will
                // reschedule itself, nothing to do.
                if (mHasPendingReclaimTask) return;
                mHasPendingReclaimTask = true;

                // We may have any number of fg <-> bg transitions happen in the meantime. Make
                // sure that we only reclaim memory when we've spent enough continuous time in
                // background. Use a weak ref to make sure we don't prevent AwContents from being
                // GC-eligible while this task is in the queue.
                WeakReference<AwContents> weakAwc = new WeakReference<>(this);
                Runnable task =
                        () -> {
                            AwContents awc = weakAwc.get();
                            if (awc != null) {
                                awc.mHasPendingReclaimTask = false;
                                awc.afterWindowHiddenTask();
                            }
                        };
                long delayMs = FUNCTOR_RECLAIM_DELAY_MS - timeNotVisibleMs;
                postDelayedTaskWithOverride(task, delayMs);
                return;
            }

            if (mDrawFunctor != null) {
                // Clear the functor. This causes native-side resources to be freed. The functor
                // will be re-created at the next draw.
                setFunctor(null);
                // Since we discarded the functor, it is a good time to reclaim resources as well.
                AwContentsJni.get()
                        .trimMemory(
                                mNativeAwContents, ComponentCallbacks2.TRIM_MEMORY_COMPLETE, false);
            }
        }
    }

    /* PostTask can be overridden for testing. */
    private void postDelayedTaskWithOverride(Runnable task, long delayMs) {
        if (mPostDelayedTaskForTesting != null) {
            mPostDelayedTaskForTesting.apply(task, delayMs);
        } else {
            PostTask.postDelayedTask(TaskTraits.UI_DEFAULT, task, delayMs);
        }
    }

    @VisibleForTesting
    public boolean hasDrawFunctor() {
        return mDrawFunctor != null;
    }

    public void setPostDelayedTaskForTesting(BiFunction<Runnable, Long, Void> fn) {
        mPostDelayedTaskForTesting = fn;
    }

    private void postUpdateWebContentsVisibility() {
        if (mIsUpdateVisibilityTaskPending) return;
        // When WebView is attached to a visible window, WebView will be
        // attached to a window whose visibility is initially invisible, then
        // the window visibility will be updated to true. This means CVC
        // visibility will be set to false then true immediately, in the same
        // function call of View#dispatchAttachedToWindow.  DetachedFromWindow
        // is a similar case, where window visibility changes before AwContents
        // is detached from window.
        //
        // To prevent this flip of CVC visibility, post the task to update CVC
        // visibility during attach, detach and window visibility change.
        mIsUpdateVisibilityTaskPending = true;
        PostTask.postTask(TaskTraits.UI_DEFAULT, mUpdateVisibilityRunnable);
    }

    private void updateWebContentsVisibility() {
        mIsUpdateVisibilityTaskPending = false;
        if (isDestroyed(NO_WARN)) return;
        boolean contentVisible = AwContentsJni.get().isVisible(mNativeAwContents);

        if (contentVisible && !mIsContentVisible) {
            mWebContents.updateWebContentsVisibility(Visibility.VISIBLE);
        } else if (!contentVisible && mIsContentVisible) {
            mWebContents.updateWebContentsVisibility(Visibility.HIDDEN);
        }
        mIsContentVisible = contentVisible;
        updateChildProcessImportance();
    }

    /**
     * Returns true if the page is visible according to DOM page visibility API. See
     * http://www.w3.org/TR/page-visibility/ This method is only called by tests and will return the
     * supposed CVC visibility without waiting a pending mUpdateVisibilityRunnable to run.
     */
    @VisibleForTesting
    public boolean isPageVisible() {
        if (isDestroyed(NO_WARN)) return mIsContentVisible;
        return AwContentsJni.get().isVisible(mNativeAwContents);
    }

    /**
     * Returns true if the web contents has an associated interstitial. This method is only called
     * by tests.
     */
    public boolean isDisplayingInterstitialForTesting() {
        return AwContentsJni.get().isDisplayingInterstitialForTesting(mNativeAwContents);
    }

    /** Returns the last compositor scroll velocity in pixels/s. Only for tests. */
    public float getVelocityInPixelsPerSecondForTesting() {
        return AwContentsJni.get().getVelocityInPixelsPerSecond(mNativeAwContents);
    }

    /** Key for opaque state in bundle. Note this is only public for tests. */
    public static final String SAVE_RESTORE_STATE_KEY = "WEBVIEW_CHROMIUM_STATE";

    /**
     * Save the state of this AwContents into provided Bundle.
     *
     * @param outState The Bundle to save the state into.
     * @param maxSize a limit on the size of the state.
     * @param includeForwardState whether to include state accessible through goForward (not
     *     necessary for embedders without a forward button).
     * @return False if saving state failed.
     */
    public boolean saveState(Bundle outState, int maxSize, boolean includeForwardState) {
        if (isDestroyed(WARN) || outState == null) return false;

        byte[] state = serializeState(maxSize, includeForwardState);
        if (state == null) return false;

        int stateSizeKb = state.length / 1024;
        RecordHistogram.recordCount1000Histogram("Android.WebView.SaveState.Size", stateSizeKb);
        outState.putByteArray(SAVE_RESTORE_STATE_KEY, state);
        return true;
    }

    /**
     * Save the state of this AwContents into a byte array.
     *
     * @param maxSize a limit on the size of the state.
     * @param includeForwardState whether to include state accessible through goForward (not
     *     necessary for embedders without a forward button).
     * @return The state, or null if saving state failed.
     */
    public @Nullable byte[] serializeState(int maxSize, boolean includeForwardState) {
        if (TRACE) Log.i(TAG, "%s serializeState", this);
        if (isDestroyed(WARN)) return null;
        if (maxSize < 0) {
            throw new IllegalArgumentException("maxSize can't be less than zero.");
        }

        return AwContentsJni.get().getOpaqueState(mNativeAwContents, maxSize, includeForwardState);
    }

    /** See {@link AwContents#saveState(Bundle, int, boolean)}. */
    public boolean saveState(Bundle outState) {
        return saveState(outState, Integer.MAX_VALUE, true);
    }

    /**
     * Restore the state of this AwContents into provided Bundle.
     *
     * @param inState Must be a bundle returned by saveState.
     * @return False if restoring state failed.
     */
    public boolean restoreState(Bundle inState) {
        if (isDestroyed(WARN) || inState == null) return false;

        byte[] state = inState.getByteArray(SAVE_RESTORE_STATE_KEY);
        if (state == null) return false;

        return restoreState(state);
    }

    /**
     * Restore the state of this AwContents from a byte array.
     *
     * @param state The state to restore. It may come from an older WebView version. The state must
     *     come from a byte array returned by {@link #serializeState(int, boolean)}.
     * @return False if restoring state failed.
     */
    public boolean restoreState(byte[] state) {
        if (TRACE) Log.i(TAG, "%s restoreState(byte[])", this);
        if (isDestroyed(WARN) || state == null) return false;

        boolean result = AwContentsJni.get().restoreFromOpaqueState(mNativeAwContents, state);

        // The onUpdateTitle callback normally happens when a page is loaded,
        // but is optimized out in the restoreState case because the title is
        // already restored. See WebContentsImpl::UpdateTitleForEntry. So we
        // call the callback explicitly here.
        if (result) mContentsClient.onReceivedTitle(mWebContents.getTitle());

        return result;
    }

    /**
     * @see WebViewBuilder#restrictJavascriptInterface()
     */
    public void restrictJavascriptInterface() {
        mRestrictJavascriptInterface = true;
    }

    /**
     * @see JavascriptInjector#addPossiblyUnsafeInterface(Object, String, Class)
     */
    public void addJavascriptInterface(Object object, String name) {
        if (mRestrictJavascriptInterface) {
            throw new IllegalStateException(
                    "addJavascriptInterface cannot be called on a WebView built with "
                            + "restrictJavascriptInterface()");
        }
        addJavascriptInterface(object, name, List.of("*"));
    }

    public List<String> addJavascriptInterface(
            Object object, String name, List<String> originAllowlist) {
        if (TRACE) Log.i(TAG, "%s addJavascriptInterface=%s", this, name);
        if (isDestroyed(WARN)) return Collections.emptyList();

        if (originAllowlist == null) {
            throw new IllegalArgumentException(
                    "A null origin allowlist was provided to addJavascriptInterface");
        }
        if (originAllowlist.size() == 0) {
            throw new IllegalArgumentException(
                    "The origin allowlist provided to addJavascriptInterface must have values");
        }

        Class<? extends Annotation> requiredAnnotation = null;
        if (mAppTargetSdkVersion >= Build.VERSION_CODES.JELLY_BEAN_MR1) {
            requiredAnnotation = JavascriptInterface.class;
        }

        // If any rules were ill-formed, we will skip injection and return the
        // bad rules.
        OriginMatcher matcher = new OriginMatcher();
        try {
            List<String> badRules = matcher.setRuleList(originAllowlist);
            if (badRules.size() != 0) {
                return badRules;
            }

            getJavascriptInjector()
                    .addPossiblyUnsafeInterfaceToOrigins(object, name, requiredAnnotation, matcher);
        } finally {
            // The matcher has a native counter part so we need to clean it
            // after we are done with it. The injector will copy whatever it uses.
            matcher.destroy();
        }

        return Collections.emptyList();
    }

    /**
     * @see android.webkit.WebView#removeJavascriptInterface(String)
     */
    public void removeJavascriptInterface(String interfaceName) {
        if (mRestrictJavascriptInterface) {
            throw new IllegalStateException(
                    "removeJavascriptInterface cannot be called on a WebView built with "
                            + "restrictJavascriptInterface()");
        }
        if (TRACE) Log.i(TAG, "%s removeInterface=%s", this, interfaceName);
        if (isDestroyed(WARN)) return;

        getJavascriptInjector().removeInterface(interfaceName);
    }

    /**
     * @see android.webkit.WebView#clearFormData().
     *     <p>The popup shall also be hidden on the WebView detached from window.
     */
    public void hideAutofillPopup() {
        if (TRACE) Log.i(TAG, "%s hideAutofillPopup", this);
        if (mAutofillProvider != null) {
            mAutofillProvider.hideDatalistPopup();
        }
    }

    public void setNetworkAvailable(boolean networkUp) {
        if (TRACE) Log.i(TAG, "%s setNetworkAvailable=%s", this, networkUp);
        if (!isDestroyed(WARN)) {
            // For backward compatibility when an app uses this API disable the
            // Network Information API to prevent inconsistencies,
            // see crbug.com/520088.
            NetworkChangeNotifier.setAutoDetectConnectivityState(false);
            AwContentsJni.get().setJsOnlineProperty(mNativeAwContents, networkUp);
        }
    }

    /**
     * Sets the handler for downloads started in this AwContents. While a handler is set, WebView
     * runs the Chromium download engine for these downloads and hands each one to the handler as an
     * {@link AwWebDownload}, which the handler saves with {@link AwWebDownload#saveTo} or rejects
     * with {@link AwWebDownload#cancel()}. The legacy {@code DownloadListener} is not notified for
     * downloads in this AwContents. Replaces any previously set handler.
     *
     * @see #clearDownloadHandler()
     */
    public void setDownloadHandler(AwDownloadHandler handler) {
        ThreadUtils.assertOnUiThread();
        if (TRACE) Log.i(TAG, "%s setDownloadHandler=%s", this, handler);
        mDownloadHandler = handler;
    }

    /**
     * Clears the handler set by {@link #setDownloadHandler}, restoring the legacy {@code
     * DownloadListener} behavior for downloads started afterwards in this AwContents.
     */
    public void clearDownloadHandler() {
        ThreadUtils.assertOnUiThread();
        if (TRACE) Log.i(TAG, "%s clearDownloadHandler", this);
        mDownloadHandler = null;
    }

    @CalledByNative
    private boolean hasDownloadHandler() {
        return mDownloadHandler != null;
    }

    /**
     * Inserts a {@link VisualStateCallback}.
     *
     * <p>The {@link VisualStateCallback} will be inserted in Blink and will be invoked when the
     * contents of the DOM tree at the moment that the callback was inserted (or later) are drawn
     * into the screen. In other words, the following events need to happen before the callback is
     * invoked:
     *
     * <ol>
     *   <li>The DOM tree is committed becoming the pending tree - see ThreadProxy::BeginMainFrame.
     *   <li>The pending tree is activated becoming the active tree.
     *   <li>A frame swap happens that draws the active tree into the screen.
     * </ol>
     *
     * @param requestId an id that will be returned from the callback invocation to allow callers to
     *     match requests with callbacks.
     * @param callback the callback to be inserted
     * @throws IllegalStateException if this method is invoked after {@link #destroy()} has been
     *     called.
     */
    public void insertVisualStateCallback(long requestId, VisualStateCallback callback) {
        if (TRACE) Log.i(TAG, "%s insertVisualStateCallback", this);
        if (isDestroyed(NO_WARN)) {
            throw new IllegalStateException(
                    "insertVisualStateCallback cannot be called after the WebView has been"
                            + " destroyed");
        }
        if (callback == null) {
            throw new IllegalArgumentException("VisualStateCallback shouldn't be null");
        }
        AwContentsJni.get().insertVisualStateCallback(mNativeAwContents, requestId, callback);
    }

    public boolean isPopupWindow() {
        return mIsPopupWindow;
    }

    private void updateChildProcessImportance() {
        @ChildProcessImportance int effectiveImportance = ChildProcessImportance.IMPORTANT;
        if (mRendererPriorityWaivedWhenNotVisible && !mIsContentVisible) {
            effectiveImportance = ChildProcessImportance.NORMAL;
        } else {
            switch (mRendererPriority) {
                case RendererPriority.HIGH:
                    effectiveImportance = ChildProcessImportance.IMPORTANT;
                    break;
                case RendererPriority.LOW:
                    effectiveImportance = ChildProcessImportance.MODERATE;
                    break;
                case RendererPriority.WAIVED:
                    effectiveImportance = ChildProcessImportance.NORMAL;
                    break;
                default:
                    assert false;
            }
        }
        @ChildProcessImportance
        int subframeImportance =
                AwFeatureMap.isEnabled(AwFeatures.WEBVIEW_SUBFRAME_IMPORTANCE)
                        ? effectiveImportance
                        : ChildProcessImportance.NORMAL;
        mWebContents.setPrimaryPageImportance(effectiveImportance, subframeImportance);
    }

    @RendererPriority
    public int getRendererRequestedPriority() {
        return mRendererPriority;
    }

    public boolean getRendererPriorityWaivedWhenNotVisible() {
        return mRendererPriorityWaivedWhenNotVisible;
    }

    public void setAudioMuted(boolean mute) {
        if (isDestroyed(WARN)) return;
        mWebContents.setAudioMuted(mute);
    }

    public boolean isAudioMuted() {
        if (isDestroyed(WARN)) return false;
        return mWebContents.isAudioMuted();
    }

    public void setRendererPriorityPolicy(
            @RendererPriority int rendererRequestedPriority, boolean waivedWhenNotVisible) {
        if (TRACE) Log.i(TAG, "%s setRendererPriorityPolicy", this);
        if (isDestroyed(WARN)) return;
        mRendererPriority = rendererRequestedPriority;
        mRendererPriorityWaivedWhenNotVisible = waivedWhenNotVisible;
        updateChildProcessImportance();
    }

    public void setTextClassifier(TextClassifier textClassifier) {
        if (TRACE) Log.i(TAG, "%s setTextClassifier", this);
        if (isDestroyed(WARN)) return;
        assert mWebContents != null;
        SelectionPopupController.fromWebContents(mWebContents).setTextClassifier(textClassifier);
    }

    public TextClassifier getTextClassifier() {
        if (TRACE) Log.i(TAG, "%s getTextClassifier", this);
        if (isDestroyed(WARN)) return TextClassifier.NO_OP;
        assert mWebContents != null;
        return SelectionPopupController.fromWebContents(mWebContents).getTextClassifier();
    }

    public AwRenderProcess getRenderProcess() {
        if (isDestroyed(WARN)) {
            return null;
        }
        return AwContentsJni.get().getRenderProcess(mNativeAwContents);
    }

    @Nullable
    public AwDisplayCutoutController getDisplayCutoutController() {
        return mDisplayCutoutController;
    }

    public int getDisplayMode() {
        return mDisplayModeController.getDisplayMode();
    }

    // --------------------------------------------------------------------------------------------
    //  Methods called from native via JNI
    // --------------------------------------------------------------------------------------------

    @CalledByNative
    private static void onDocumentHasImagesResponse(boolean result, Message message) {
        message.arg1 = result ? 1 : 0;
        message.sendToTarget();
    }

    @CalledByNative
    private void onReceivedTouchIconUrl(@JniType("std::string") String url, boolean precomposed) {
        mContentsClient.onReceivedTouchIconUrl(url, precomposed);
    }

    @CalledByNative
    private void onReceivedIcon(@JniType("SkBitmap") @Nullable Bitmap bitmap) {
        mContentsClient.onReceivedIcon(bitmap);
        int bitmapAllocatedKB = bitmap.getAllocationByteCount() / 1024;
        // Any icon above 100MB can go into the overflow bucket.
        RecordHistogram.recordCount100000Histogram(
                "Android.WebView.Memory.FaviconJavaAllocatedMemory2", bitmapAllocatedKB);
        mFavicon = bitmap;
    }

    @CalledByNative
    private PopupTouchHandleDrawable onCreateTouchHandle() {
        return PopupTouchHandleDrawable.create(
                mTouchHandleDrawables, mWebContents, mContainerView, mTopInsetsController);
    }

    /** Callback for generateMHTML. */
    @CalledByNative
    private static void generateMHTMLCallback(
            @JniType("std::string") String path, long size, Callback<String> callback) {
        if (callback == null) return;
        AwThreadUtils.postToUiThreadLooper(callback.bind(size < 0 ? null : path));
    }

    @CalledByNative
    private void onDownloadRequested(
            JniUniquePtr<AwWebDownload.NativeAwWebDownload> nativeAwWebDownload,
            @JniType("std::string") String url,
            @JniType("std::string") String mimeType,
            long contentLength,
            @JniType("std::string") String suggestedFilename,
            boolean isExplicitDownload,
            boolean isForMainFrame,
            boolean hasGesture,
            @JniType("::android_webview::AwWebDownload::DangerType") @AwWebDownloadDangerType
                    int dangerType) {
        AwWebDownload download =
                new AwWebDownload(
                        nativeAwWebDownload,
                        url,
                        mimeType,
                        contentLength,
                        suggestedFilename,
                        isExplicitDownload,
                        isForMainFrame,
                        hasGesture);
        AwDownloadHandler handler = mDownloadHandler;
        if (handler == null) {
            download.cancel();
            return;
        }
        if (dangerType == AwWebDownloadDangerType.NONE) {
            handler.onDownloadRequested(download);
        } else {
            handler.onDangerousDownloadRequested(download, dangerType);
        }
    }

    @CalledByNative
    private void onReceivedHttpAuthRequest(
            AwHttpAuthHandler handler,
            @JniType("std::string") String host,
            @JniType("std::string") String realm) {
        try (TraceEvent event =
                TraceEvent.scoped("WebView.APICallback.ON_RECEIVED_HTTP_AUTH_REQUEST")) {
            mContentsClient.onReceivedHttpAuthRequest(handler, host, realm);

            AwHistogramRecorder.recordCallbackInvocation(
                    AwHistogramRecorder.WebViewCallbackType.ON_RECEIVED_HTTP_AUTH_REQUEST);
        }
    }

    public AwGeolocationPermissions getGeolocationPermissions() {
        return mBrowserContext.getGeolocationPermissions();
    }

    public void invokeGeolocationCallback(boolean value, String requestingFrame) {
        if (TRACE) Log.i(TAG, "%s invokeGeolocationCallback", this);
        if (isDestroyed(NO_WARN)) return;
        AwContentsJni.get().invokeGeolocationCallback(mNativeAwContents, value, requestingFrame);
    }

    @CalledByNative
    private void onGeolocationPermissionsShowPrompt(@JniType("std::string") String origin) {
        if (isDestroyed(NO_WARN)) return;
        AwGeolocationPermissions permissions = mBrowserContext.getGeolocationPermissions();
        // Reject if geoloaction is disabled, or the origin has a retained deny
        if (!mSettings.getGeolocationEnabled()) {
            AwContentsJni.get().invokeGeolocationCallback(mNativeAwContents, false, origin);
            return;
        }
        // Allow if the origin has a retained allow
        if (permissions.hasOrigin(origin)) {
            AwContentsJni.get()
                    .invokeGeolocationCallback(
                            mNativeAwContents, permissions.isOriginAllowed(origin), origin);
            return;
        }
        mContentsClient.onGeolocationPermissionsShowPrompt(
                origin, new AwGeolocationCallback(origin, this));
    }

    @CalledByNative
    private void onGeolocationPermissionsHidePrompt() {
        mContentsClient.onGeolocationPermissionsHidePrompt();
    }

    @CalledByNative
    private void onPermissionRequest(AwPermissionRequest awPermissionRequest) {
        mContentsClient.onPermissionRequest(awPermissionRequest);
    }

    @CalledByNative
    private void onPermissionRequestCanceled(AwPermissionRequest awPermissionRequest) {
        mContentsClient.onPermissionRequestCanceled(awPermissionRequest);
    }

    @CalledByNative
    private void logOriginVisit(long originHash) {
        if (isDestroyed(NO_WARN)) return;
        PostTask.postTask(
                TaskTraits.BEST_EFFORT_MAY_BLOCK,
                () -> AwOriginVisitLogger.logOriginVisit(originHash));
    }

    @CalledByNative
    public void onFindResultReceived(
            int activeMatchOrdinal, int numberOfMatches, boolean isDoneCounting) {
        mContentsClient.onFindResultReceived(activeMatchOrdinal, numberOfMatches, isDoneCounting);
    }

    @CalledByNative
    public void onNewPicture() {
        // Don't call capturePicture() here but instead defer it until the posted task runs within
        // the callback helper, to avoid doubling back into the renderer compositor in the middle
        // of the notification it is sending up to here.
        mContentsClient.getCallbackHelper().postOnNewPicture(mPictureListenerContentProvider);
    }

    @CalledByNative
    public void onPreferredFrameIntervalChanged(long preferredFrameIntervalNanos) {
        mPreferredFrameIntervalNanos = preferredFrameIntervalNanos;
    }

    /**
     * Invokes the given {@link VisualStateCallback}.
     *
     * @param callback the callback to be invoked
     * @param requestId the id passed to {@link AwContents#insertVisualStateCallback}
     */
    @CalledByNative
    public void invokeVisualStateCallback(
            final VisualStateCallback callback, final long requestId) {
        if (isDestroyed(NO_WARN)) return;
        // Posting avoids invoking the callback inside invoking_composite_
        // (see synchronous_compositor_impl.cc and crbug/452530).
        AwThreadUtils.postToUiThreadLooper(() -> callback.onComplete(requestId));
    }

    // Called as a result of AwContentsJni.get().updateLastHitTestData.
    @CalledByNative
    private void updateHitTestData(
            int type,
            @JniType("std::optional<std::string>") @Nullable String extra,
            @JniType("std::optional<std::u16string>") @Nullable String href,
            @JniType("std::optional<std::u16string>") @Nullable String anchorText,
            @JniType("std::optional<std::string>") @Nullable String imgSrc) {
        mPossiblyStaleHitTestData.hitTestResultType = type;
        mPossiblyStaleHitTestData.hitTestResultExtraData = extra;
        mPossiblyStaleHitTestData.href = href;
        mPossiblyStaleHitTestData.anchorText = anchorText;
        mPossiblyStaleHitTestData.imgSrc = imgSrc;
    }

    public boolean isAttachedToWindow() {
        return mIsAttachedToWindow;
    }

    /** Listener notified when an external surface needs to redraw. */
    public interface InvalidateListener {
        /**
         * Called when the surface needs to be redrawn. {@code insideVSync} is true during a VSync
         * BeginFrame (equivalent to {@link View#invalidate()}) and false outside VSync (equivalent
         * to {@link View#postInvalidateOnAnimation()}).
         */
        void onInvalidate(boolean insideVSync);
    }

    /**
     * Sets a listener to be notified when an external surface (e.g. {@link AwWebSurface}) needs to
     * redraw. This covers both native invalidations and View framework callbacks (like scroll or
     * window attachment) that normally invalidate {@code mContainerView} directly.
     */
    public void setInvalidateListener(@Nullable InvalidateListener listener) {
        mInvalidateListener = listener;
    }

    void setWebSurface(@Nullable AwWebSurface webSurface) {
        mWebSurface = webSurface;
    }

    public void setAsyncScrollingEnabled(boolean enabled) {
        if (isDestroyed(NO_WARN)) return;
        AwContentsJni.get().setAsyncScrollingEnabled(mNativeAwContents, enabled);
    }

    public int getScrollX() {
        return mContainerView.getScrollX();
    }

    public int getScrollY() {
        return mContainerView.getScrollY();
    }

    @CalledByNative
    private void postInvalidate(boolean insideVSync) {
        // While fullscreen, the FullScreenView draws the page rather than the AwWebSurface.
        if (mInvalidateListener != null && !isFullScreen()) {
            mInvalidateListener.onInvalidate(insideVSync);
            return;
        }
        if (insideVSync) {
            mContainerView.invalidate();
        } else {
            mContainerView.postInvalidateOnAnimation();
        }
    }

    @CalledByNative
    private int[] getLocationOnScreen() {
        int[] result = new int[2];
        mContainerView.getLocationOnScreen(result);
        return result;
    }

    @CalledByNative
    private void onWebLayoutPageScaleFactorChanged(float webLayoutPageScaleFactor) {
        // This change notification comes from the renderer thread, not from the cc/ impl thread.
        mLayoutSizer.onPageScaleChanged(webLayoutPageScaleFactor);
    }

    @CalledByNative
    private void onWebLayoutContentsSizeChanged(int widthCss, int heightCss) {
        // This change notification comes from the renderer thread, not from the cc/ impl thread.
        mLayoutSizer.onContentSizeChanged(widthCss, heightCss);
    }

    @CalledByNative
    private void scrollContainerViewTo(int xPx, int yPx) {
        // Both xPx and yPx are in physical pixel scale.
        mScrollOffsetManager.scrollContainerViewTo(xPx, yPx);
    }

    @CalledByNative
    private void updateScrollState(
            int maxContainerViewScrollOffsetX,
            int maxContainerViewScrollOffsetY,
            float contentWidthDip,
            float contentHeightDip,
            float pageScaleFactor,
            float minPageScaleFactor,
            float maxPageScaleFactor) {
        mContentWidthDip = contentWidthDip;
        mContentHeightDip = contentHeightDip;
        mScrollOffsetManager.setMaxScrollOffset(
                maxContainerViewScrollOffsetX, maxContainerViewScrollOffsetY);
        setPageScaleFactorAndLimits(pageScaleFactor, minPageScaleFactor, maxPageScaleFactor);
    }

    @CalledByNative
    private void didOverscroll(
            int deltaX, int deltaY, float velocityX, float velocityY, boolean insideVSync) {
        mScrollOffsetManager.overScrollBy(deltaX, deltaY);
        if (mOverScrollHelper.didOverscroll(deltaX, deltaY, velocityX, velocityY, insideVSync)) {
            postInvalidate(insideVSync);
        }
    }

    /** Determine if at least one edge of the WebView extends over the edge of the window. */
    private boolean extendsOutOfWindow() {
        int[] loc = new int[2];
        mContainerView.getLocationOnScreen(loc);
        int x = loc[0];
        int y = loc[1];
        mContainerView.getRootView().getLocationOnScreen(loc);
        int rootX = loc[0];
        int rootY = loc[1];

        // Get the position of the current view, relative to its root view
        int relativeX = x - rootX;
        int relativeY = y - rootY;

        if (relativeX < 0
                || relativeY < 0
                || relativeX + mContainerView.getWidth() > mContainerView.getRootView().getWidth()
                || relativeY + mContainerView.getHeight()
                        > mContainerView.getRootView().getHeight()) {
            return true;
        }
        return false;
    }

    /**
     * Determine if it's reasonable to show any sort of interstitial. If the WebView is not visible,
     * the user may not be able to interact with the UI.
     *
     * @return true if the WebView is visible
     */
    @VisibleForTesting
    @CalledByNative
    protected boolean canShowInterstitial() {
        return mIsAttachedToWindow && mIsViewVisible;
    }

    @CalledByNative
    private int getErrorUiType() {
        if (extendsOutOfWindow()) {
            return ErrorUiType.QUIET_GIANT;
        } else if (canShowBigInterstitial()) {
            return ErrorUiType.LOUD;
        } else {
            return ErrorUiType.QUIET_SMALL;
        }
    }

    /**
     * Determine if it's suitable to show the interstitial for browsers and main UIs. If the WebView
     * is close to full-screen, we assume the app is using it as the main UI, so we show the same
     * interstitial Chrome uses. Otherwise, we assume the WebView is part of a larger composed page,
     * and will show a different interstitial.
     *
     * @return true if the WebView should display the large interstitial
     */
    @VisibleForTesting
    protected boolean canShowBigInterstitial() {
        double percentOfScreenHeight =
                (double) mContainerView.getHeight() / mContainerView.getRootView().getHeight();

        // Make a guess as to whether the WebView is the predominant part of the UI
        return mContainerView.getWidth() == mContainerView.getRootView().getWidth()
                && percentOfScreenHeight >= MIN_SCREEN_HEIGHT_PERCENTAGE_FOR_INTERSTITIAL;
    }

    /**
     * Return the device locale in the same format we use to populate the 'hl' query parameter for
     * Safe Browsing interstitial urls, as done in BaseUIManager::app_locale().
     */
    public static String getSafeBrowsingLocaleForTesting() {
        return AwContentsJni.get().getSafeBrowsingLocaleForTesting();
    }

    /** Returns the AwContents instance associated with {@code webContents}, or null. */
    public static AwContents fromWebContents(WebContents webContents) {
        return AwContentsJni.get().fromWebContents(webContents);
    }

    // -------------------------------------------------------------------------------------------
    // Helper methods
    // -------------------------------------------------------------------------------------------

    private void setPageScaleFactorAndLimits(
            float pageScaleFactor, float minPageScaleFactor, float maxPageScaleFactor) {
        if (mPageScaleFactor == pageScaleFactor
                && mMinPageScaleFactor == minPageScaleFactor
                && mMaxPageScaleFactor == maxPageScaleFactor) {
            return;
        }
        mMinPageScaleFactor = minPageScaleFactor;
        mMaxPageScaleFactor = maxPageScaleFactor;
        if (mPageScaleFactor != pageScaleFactor) {
            float oldPageScaleFactor = mPageScaleFactor;
            mPageScaleFactor = pageScaleFactor;
            float dipScale = getDeviceScaleFactor();
            mContentsClient
                    .getCallbackHelper()
                    .postOnScaleChangedScaled(
                            oldPageScaleFactor * dipScale, mPageScaleFactor * dipScale);
        }
        mZoomControls.updateZoomControls();
    }

    private void saveWebArchiveInternal(String path, final Callback<String> callback) {
        if (path == null || isDestroyed(WARN)) {
            if (callback == null) return;

            AwThreadUtils.postToUiThreadLooper(callback.bind(null));
        } else {
            AwContentsJni.get().generateMHTML(mNativeAwContents, path, callback);
        }
    }

    /**
     * Try to generate a pathname for saving an MHTML archive. This roughly follows WebView's
     * autoname logic.
     */
    private static String generateArchiveAutoNamePath(String originalUrl, String baseName) {
        String name = null;
        if (originalUrl != null && !originalUrl.isEmpty()) {
            try {
                String path = new URL(originalUrl).getPath();
                int lastSlash = path.lastIndexOf('/');
                if (lastSlash > 0) {
                    name = path.substring(lastSlash + 1);
                } else {
                    name = path;
                }
            } catch (MalformedURLException e) {
                // If it fails parsing the URL, we'll just rely on the default name below.
            }
        }

        if (TextUtils.isEmpty(name)) name = "index";

        String testName = baseName + name + WEB_ARCHIVE_EXTENSION;
        if (!new File(testName).exists()) return testName;

        for (int i = 1; i < 100; i++) {
            testName = baseName + name + "-" + i + WEB_ARCHIVE_EXTENSION;
            if (!new File(testName).exists()) return testName;
        }

        Log.e(TAG, "Unable to auto generate archive name for path: %s", baseName);
        return null;
    }

    @Override
    public void extractSmartClipData(int x, int y, int width, int height) {
        if (TRACE) Log.i(TAG, "%s extractSmartClipData", this);
        if (!isDestroyed(WARN)) {
            mWebContents.requestSmartClipExtract(x, y, width, height);
        }
    }

    @Override
    public void setSmartClipResultHandler(final Handler resultHandler) {
        if (TRACE) Log.i(TAG, "%s setSmartClipResultHandler", this);
        if (isDestroyed(WARN)) return;

        mWebContents.setSmartClipResultHandler(resultHandler);
    }

    protected void insertVisualStateCallbackIfNotDestroyed(
            long requestId, VisualStateCallback callback) {
        if (TRACE) Log.i(TAG, "%s insertVisualStateCallbackIfNotDestroyed", this);
        if (isDestroyed(NO_WARN)) return;
        AwContentsJni.get().insertVisualStateCallback(mNativeAwContents, requestId, callback);
    }

    // Detects whether a View is a Jetpack Compose wrapper. See http://b/521949426.
    // Compose explicitly overrides View#getAccessibilityClassName() to return these hardcoded
    // strings so that out-of-process accessibility services (like TalkBack) can identify the nodes.
    // This is safe to rely on because R8 cannot obfuscate the strings without breaking
    // accessibility.
    private static boolean isComposeView(View view) {
        CharSequence accClassName = view.getAccessibilityClassName();
        return accClassName != null && accClassName.toString().contains("androidx.compose.");
    }

    private static int getComposeHierarchyDepth(View view) {
        int depth = 1;
        for (ViewParent parent = view.getParent();
                parent instanceof View;
                parent = parent.getParent()) {
            if (isComposeView((View) parent)) {
                return depth;
            }
            depth++;
        }
        return 0;
    }

    private static void recordComposeHierarchyDepth(View view) {
        RecordHistogram.recordCount100Histogram(
                "Android.WebView.ComposeHierarchyDepth", getComposeHierarchyDepth(view));
    }

    public static boolean isDpadEvent(KeyEvent event) {
        if (event.getAction() == KeyEvent.ACTION_DOWN) {
            switch (event.getKeyCode()) {
                case KeyEvent.KEYCODE_DPAD_CENTER:
                case KeyEvent.KEYCODE_DPAD_DOWN:
                case KeyEvent.KEYCODE_DPAD_UP:
                case KeyEvent.KEYCODE_DPAD_LEFT:
                case KeyEvent.KEYCODE_DPAD_RIGHT:
                    return true;
            }
        }
        return false;
    }

    public AwViewAndroidDelegate getViewAndroidDelegateForTesting() {
        return mViewAndroidDelegate;
    }

    @VisibleForTesting
    public void onTrimMemory(final int level) {
        try (TraceEvent e = TraceEvent.scoped("onTrimMemory", String.valueOf(level))) {
            boolean visibleRectEmpty = getGlobalVisibleRect().isEmpty();
            final boolean visible = mIsViewVisible && mIsWindowVisible && !visibleRectEmpty;

            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        if (isDestroyed(NO_WARN)) return;
                        if (level >= ComponentCallbacks2.TRIM_MEMORY_BACKGROUND) {
                            if (mDrawFunctor != null) {
                                setFunctor(null);
                            }
                        }
                        AwContentsJni.get().trimMemory(mNativeAwContents, level, visible);
                    });
        }
    }

    /**
     * Returns the {@code AwViewMethods} instance that should be used for the WebView. This will be
     * the production implementation when the WebView is hosting the AwContents and the null
     * implementation when it isn't (and the AwContents is attached to a FullScreenView).
     */
    public AwViewMethods getViewMethods() {
        return mCurrentAwViewMethods;
    }

    // --------------------------------------------------------------------------------------------
    // This is the AwViewMethods implementation that does real work. The AwViewMethodsImpl is
    // hooked up to the WebView in embedded mode and to the FullScreenView in fullscreen mode,
    // but not to both at the same time.
    private class AwViewMethodsImpl implements AwViewMethods {
        private int mLayerType = View.LAYER_TYPE_NONE;
        private ComponentCallbacks2 mComponentCallbacks;

        // Only valid within software onDraw().
        private final Rect mClipBoundsTemporary = new Rect();

        // Variables that track the state as of the previous onDraw call.
        private final Rect mPreviousGlobalVisibleRect = new Rect();
        private boolean mPreviouslyVisible;
        private String mPreviousScheme = "";

        private boolean mSizeIsSmallForFrameRateHints;

        // The current AwWindowCoverageTracker, if any. This will be non-null when the AwContents is
        // attached to the Window and size tracking is enabled. It will be null otherwise.
        private AwWindowCoverageTracker mAwWindowCoverageTracker;

        // The framework may temporarily detach our container view, for example during layout if
        // we are a child of a ListView. This may cause many toggles of View focus, which we
        // suppress when in this state.
        private boolean mTemporarilyDetached;

        @Override
        public void onDraw(Canvas canvas) {
            try {
                TraceEvent.begin("AwContents.onDraw");
                onDrawInner(canvas);
            } finally {
                TraceEvent.end("AwContents.onDraw");
            }
        }

        @SuppressLint("DrawAllocation") // For new AwDrawFnImpl.
        private void onDrawInner(Canvas canvas) {
            if (isDestroyed(NO_WARN)) {
                TraceEvent.instant("EarlyOut_destroyed");
                canvas.drawColor(getEffectiveBackgroundColor());
                return;
            }

            boolean isHardwareAccelerated = mIsAttachedToWindow && canvas.isHardwareAccelerated();

            // For hardware draws, the clip at onDraw time could be different
            // from the clip during DrawGL.
            if (!isHardwareAccelerated && !canvas.getClipBounds(mClipBoundsTemporary)) {
                TraceEvent.instant("EarlyOut_software_empty_clip");
                return;
            }

            if (isHardwareAccelerated && mDrawFunctor == null) {
                setFunctor(new AwDrawFnImpl(mDrawFnAccess));
            }

            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.VANILLA_ICE_CREAM) {
                float frameRate =
                        mSizeIsSmallForFrameRateHints
                                ? View.REQUESTED_FRAME_RATE_CATEGORY_DEFAULT
                                : View.REQUESTED_FRAME_RATE_CATEGORY_HIGH;
                if (mPreferredFrameIntervalNanos > 0) {
                    frameRate = (float) 1e9 / mPreferredFrameIntervalNanos;
                }
                mContainerView.setRequestedFrameRate(frameRate);
                float velocity =
                        AwContentsJni.get().getVelocityInPixelsPerSecond(mNativeAwContents);
                mContainerView.setFrameContentVelocity(velocity);
            }

            mScrollOffsetManager.syncScrollOffsetFromOnDraw();
            int scrollX = mContainerView.getScrollX();
            int scrollY = mContainerView.getScrollY();
            Rect globalVisibleRect = getGlobalVisibleRect();

            if (mAwWindowCoverageTracker != null) {
                boolean visible = mIsAttachedToWindow && mIsViewVisible && mIsWindowVisible;
                String scheme = AwContentsJni.get().getScheme(mNativeAwContents);

                if (!globalVisibleRect.equals(mPreviousGlobalVisibleRect)
                        || mPreviouslyVisible != visible
                        || !mPreviousScheme.equals(scheme)) {
                    mPreviousGlobalVisibleRect.set(globalVisibleRect);
                    mPreviouslyVisible = visible;
                    mPreviousScheme = scheme;

                    mAwWindowCoverageTracker.onInputsUpdated();
                }
            }

            boolean didDraw =
                    AwContentsJni.get()
                            .onDraw(
                                    mNativeAwContents,
                                    canvas,
                                    isHardwareAccelerated,
                                    scrollX,
                                    scrollY,
                                    globalVisibleRect.left,
                                    globalVisibleRect.top,
                                    globalVisibleRect.right,
                                    globalVisibleRect.bottom,
                                    ForceAuxiliaryBitmapRendering.sResult);
            if (isHardwareAccelerated
                    && !ForceAuxiliaryBitmapRendering.sResult
                    && AwContentsJni.get().needToDrawBackgroundColor(mNativeAwContents)) {
                TraceEvent.instant("DrawBackgroundColor");
                canvas.drawColor(getEffectiveBackgroundColor());
            }
            if (didDraw && isHardwareAccelerated && !ForceAuxiliaryBitmapRendering.sResult) {
                didDraw = mDrawFunctor.requestDraw(canvas);
            }
            if (didDraw) {
                int scrollXDiff = mContainerView.getScrollX() - scrollX;
                int scrollYDiff = mContainerView.getScrollY() - scrollY;
                canvas.translate(-scrollXDiff, -scrollYDiff);
            } else {
                TraceEvent.instant("NativeDrawFailed");
                canvas.drawColor(getEffectiveBackgroundColor());
            }

            mOverScrollHelper.onDraw(canvas);

            // Tint everything one color, to make WebViews easier to spot.
            if (CommandLine.getInstance().hasSwitch(AwSwitches.HIGHLIGHT_ALL_WEBVIEWS)) {
                int semiTransparentYellow = Color.argb(80, 252, 252, 109);
                canvas.drawColor(semiTransparentYellow);
            }
        }

        @Override
        public void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
            mLayoutSizer.onMeasure(widthMeasureSpec, heightMeasureSpec);
        }

        @Override
        public void requestFocus() {
            if (isDestroyed(NO_WARN)) return;
            if (!mContainerView.isInTouchMode() && mSettings.shouldFocusFirstNode()) {
                AwContentsJni.get().focusFirstNode(mNativeAwContents);
            }
        }

        @Override
        public void setLayerType(int layerType, Paint paint) {
            if (TRACE) Log.i(TAG, "%s setLayerType", AwContents.this);
            mLayerType = layerType;
            updateHardwareAcceleratedFeaturesToggle();
        }

        private void updateHardwareAcceleratedFeaturesToggle() {
            mSettings.setEnableSupportedHardwareAcceleratedFeatures(
                    mIsAttachedToWindow
                            && mContainerView.isHardwareAccelerated()
                            && (mLayerType == View.LAYER_TYPE_NONE
                                    || mLayerType == View.LAYER_TYPE_HARDWARE));
        }

        @Override
        public InputConnection onCreateInputConnection(EditorInfo outAttrs) {
            return isDestroyed(NO_WARN)
                    ? null
                    : ImeAdapter.fromWebContents(mWebContents).onCreateInputConnection(outAttrs);
        }

        @Override
        public boolean onDragEvent(DragEvent event) {
            if (isDestroyed(NO_WARN)) {
                return false;
            }

            if (event.getAction() == DragEvent.ACTION_DRAG_STARTED) {
                releaseDragAndDropPermissions();
            } else if (event.getAction() == DragEvent.ACTION_DROP) {
                Activity activity = ContextUtils.activityFromContext(mContext);
                if (activity != null) {
                    mDragAndDropPermissions =
                            DragAndDropPermissionsUtils.requestPermissions(activity, event);
                }
                // Content URIs in the drop are only used if this drop granted permissions for them.
                mWebContents
                        .getEventForwarder()
                        .setDropUriPermissionsGranted(mDragAndDropPermissions != null);
            }
            mTopInsetsController.onDragEvent();
            return mWebContents.getEventForwarder().onDragEvent(event, mContainerView);
        }

        @Override
        public boolean onKeyUp(int keyCode, KeyEvent event) {
            return isDestroyed(NO_WARN) ? false : mWebContents.getEventForwarder().onKeyUp(event);
        }

        @Override
        public boolean dispatchKeyEvent(KeyEvent event) {
            if (isDestroyed(NO_WARN)) return false;
            if (isDpadEvent(event)) {
                mSettings.setSpatialNavigationEnabled(true);
            }

            // Following check is dup'ed from |ContentUiEventHandler.dispatchKeyEvent| to avoid
            // embedder-specific customization, which is necessary only for WebView.
            if (GamepadList.dispatchKeyEvent(event)) return true;

            // This check reflects Chrome's behavior and is a workaround for http://b/7697782.
            if (mContentsClient.hasWebViewClient()
                    && mContentsClient.shouldOverrideKeyEvent(event)) {
                return mCurrentInternalAccessAdapter.super_dispatchKeyEvent(event);
            }
            return mWebContents.getEventForwarder().dispatchKeyEvent(event);
        }

        @Override
        public boolean onTouchEvent(MotionEvent event) {
            if (TouchEventFilter.hasInvalidToolType(event)) {
                return false;
            }
            if (isDestroyed(NO_WARN)) return false;
            if (event.getActionMasked() == MotionEvent.ACTION_DOWN) {
                mSettings.setSpatialNavigationEnabled(false);
            }

            AwContentsJni.get().onInputEvent(mNativeAwContents);

            mTopInsetsController.onMotionEvent(event);
            mScrollOffsetManager.setProcessingTouchEvent(true);
            boolean rv = mWebContents.getEventForwarder().onTouchEvent(event);
            mScrollOffsetManager.setProcessingTouchEvent(false);

            if (event.getActionMasked() == MotionEvent.ACTION_DOWN) {
                // If the stylus is above an editable element, prevent the parent element from
                // intercepting the scroll event.
                if (event.getPointerCount() == 1
                        && event.getToolType(0) == MotionEvent.TOOL_TYPE_STYLUS
                        && getLastHitTestResult().hitTestResultType
                                == 9 /* HitTestDataType::kEditText */) {
                    mContainerView.getParent().requestDisallowInterceptTouchEvent(true);
                }
            }

            mOverScrollHelper.onTouchEvent(event);

            return rv;
        }

        @Override
        public boolean onHoverEvent(MotionEvent event) {
            if (isDestroyed(NO_WARN)) return false;
            mTopInsetsController.onMotionEvent(event);
            return mWebContents.getEventForwarder().onHoverEvent(event);
        }

        @Override
        public boolean onGenericMotionEvent(MotionEvent event) {
            if (isDestroyed(NO_WARN)) return false;
            mTopInsetsController.onMotionEvent(event);
            return mWebContents.getEventForwarder().onGenericMotionEvent(event);
        }

        @Override
        public void onConfigurationChanged(Configuration newConfig) {
            if (TRACE) Log.i(TAG, "%s onConfigurationChanged", AwContents.this);

            if (!isDestroyed(NO_WARN)) {
                if (AwFeatureMap.isEnabled(
                        AwFeatures.WEBVIEW_UPDATE_DISPLAY_OBSERVER_ON_DISPLAY_CHANGES)) {
                    updateDisplayObserver();
                }
                mViewEventSink.onConfigurationChanged(newConfig);
                mCurrentInternalAccessAdapter.super_onConfigurationChanged(newConfig);
                mWebContents.notifyRendererPreferenceUpdate();
            }
        }

        @Override
        public void onAttachedToWindow() {
            if (TRACE) Log.i(TAG, "%s onAttachedToWindow", AwContents.this);

            if (isDestroyed(NO_WARN)) return;
            if (mIsAttachedToWindow) {
                Log.w(TAG, "onAttachedToWindow called when already attached. Ignoring");
                return;
            }
            mIsAttachedToWindow = true;
            mTemporarilyDetached = false;

            updateDisplayObserver();

            mPasswordEchoSettingController.onAttachedToWindow();

            mViewEventSink.onAttachedToWindow();
            AwContentsJni.get()
                    .onAttachedToWindow(
                            mNativeAwContents,
                            mContainerView.getWidth(),
                            mContainerView.getHeight());
            updateHardwareAcceleratedFeaturesToggle();
            postUpdateWebContentsVisibility();

            // Web Contents preferences depends on the device configuration for dark mode. While
            // the View was detached from the Window, we may have missed an onConfigurationChanged,
            // so trigger an update when reattached.
            mWebContents.notifyRendererPreferenceUpdate();

            updateDefaultLocale();

            if (mComponentCallbacks != null) return;
            mComponentCallbacks = new AwComponentCallbacks();
            mContext.registerComponentCallbacks(mComponentCallbacks);
            StylusWritingSettingsState.getInstance().registerObserver(mStylusWritingController);

            if (mDisplayCutoutController != null) mDisplayCutoutController.onAttachedToWindow();

            mAwWindowCoverageTracker =
                    AwWindowCoverageTracker.getOrCreateForRootView(
                            AwContents.this, mContainerView.getRootView());
            mAwWindowCoverageTracker.trackContents(AwContents.this);

            recordIfAttachedToPopupWindow(mContainerView);
            recordComposeHierarchyDepth(mContainerView);

            // AwWebSurface#draw is gated on isAttachedToWindow(), and won't see the View
            // framework's draw pass for mContainerView.
            postInvalidate(false);
        }

        @Override
        public void onDetachedFromWindow() {
            if (TRACE) Log.i(TAG, "%s onDetachedFromWindow", AwContents.this);

            if (isDestroyed(NO_WARN)) return;
            if (!mIsAttachedToWindow) {
                Log.w(TAG, "onDetachedFromWindow called when already detached. Ignoring");
                return;
            }

            mPasswordEchoSettingController.onDetachedFromWindow();

            if (mObservedDisplay != null) {
                mObservedDisplay.removeObserver(mDisplayObserver);
                mObservedDisplay = null;
            }
            detachWindowCoverageTracker();

            mIsAttachedToWindow = false;
            hideAutofillPopup();
            AwContentsJni.get().onDetachedFromWindow(mNativeAwContents);

            mViewEventSink.onDetachedFromWindow();
            updateHardwareAcceleratedFeaturesToggle();
            postUpdateWebContentsVisibility();
            setFunctor(null);

            if (mComponentCallbacks != null) {
                mContext.unregisterComponentCallbacks(mComponentCallbacks);
                mComponentCallbacks = null;
            }

            StylusWritingSettingsState.getInstance().unregisterObserver(mStylusWritingController);

            mScrollAccessibilityHelper.removePostedCallbacks();
            mZoomControls.dismissZoomPicker();

            if (mDisplayCutoutController != null) {
                mDisplayCutoutController.onDetachedFromWindow();
            }
        }

        private void detachWindowCoverageTracker() {
            if (mAwWindowCoverageTracker == null) return;
            mAwWindowCoverageTracker.untrackContents(AwContents.this);
            mAwWindowCoverageTracker = null;
        }

        @Override
        public void onWindowFocusChanged(boolean hasWindowFocus) {
            if (isDestroyed(NO_WARN)) return;
            mWindowFocused = hasWindowFocus;
            mViewEventSink.onWindowFocusChanged(hasWindowFocus);
            mStylusWritingController.onWindowFocusChanged(hasWindowFocus);
            Clipboard.getInstance().onWindowFocusChanged(hasWindowFocus);
        }

        @Override
        public void onFocusChanged(boolean focused, int direction, Rect previouslyFocusedRect) {
            if (isDestroyed(NO_WARN) || mTemporarilyDetached) return;
            mContainerViewFocused = focused;
            mViewEventSink.onViewFocusChanged(focused);
        }

        @Override
        public void onSizeChanged(int w, int h, int ow, int oh) {
            if (isDestroyed(NO_WARN)) return;

            if (mDisplayCutoutController != null) mDisplayCutoutController.onSizeChanged();

            DisplayMetrics displayMetrics = mContext.getResources().getDisplayMetrics();
            float pixelCount = (float) displayMetrics.widthPixels * displayMetrics.heightPixels;
            float displayPixelCount = pixelCount == 0f ? Float.POSITIVE_INFINITY : pixelCount;
            int viewPixelCount = w * h;
            float ratio = viewPixelCount / displayPixelCount;
            mSizeIsSmallForFrameRateHints = ratio < 0.5f;

            mScrollOffsetManager.setContainerViewSize(w, h);
            // The AwLayoutSizer needs to go first so that if we're in
            // fixedLayoutSize mode the update to enter fixedLayoutSize mode is sent before the
            // first resize update.
            mLayoutSizer.onSizeChanged(w, h, ow, oh);
            AwContentsJni.get().onSizeChanged(mNativeAwContents, w, h, ow, oh);
        }

        @Override
        public void onVisibilityChanged(View changedView, int visibility) {
            boolean viewVisible = mContainerView.getVisibility() == View.VISIBLE;
            if (mIsViewVisible == viewVisible) return;
            setViewVisibilityInternal(viewVisible);
        }

        @Override
        public void onWindowVisibilityChanged(int visibility) {
            boolean windowVisible = visibility == View.VISIBLE;
            if (mIsWindowVisible == windowVisible) return;
            setWindowVisibilityInternal(windowVisible);
        }

        @Override
        public void onContainerViewScrollChanged(int l, int t, int oldl, int oldt) {
            // A side-effect of View.onScrollChanged is that the scroll accessibility event being
            // sent by the base class implementation. This is completely hidden from the base
            // classes and cannot be prevented, which is why we need the code below.
            mScrollAccessibilityHelper.removePostedViewScrolledAccessibilityEventCallback();
            mScrollOffsetManager.onContainerViewScrollChanged(l, t);
            // View#scrollTo invalidates mContainerView directly in the framework without calling
            // postInvalidate, so ensure the surface is invalidated as well.
            postInvalidate(false);
        }

        @Override
        public void onContainerViewOverScrolled(
                int scrollX, int scrollY, boolean clampedX, boolean clampedY) {
            int oldX = mContainerView.getScrollX();
            int oldY = mContainerView.getScrollY();

            mScrollOffsetManager.onContainerViewOverScrolled(scrollX, scrollY, clampedX, clampedY);

            mOverScrollHelper.pullGlow(oldX, oldY);
        }

        @Override
        public int computeHorizontalScrollRange() {
            return mScrollOffsetManager.computeHorizontalScrollRange();
        }

        @Override
        public int computeHorizontalScrollOffset() {
            return mScrollOffsetManager.computeHorizontalScrollOffset();
        }

        @Override
        public int computeVerticalScrollRange() {
            return mScrollOffsetManager.computeVerticalScrollRange();
        }

        @Override
        public int computeVerticalScrollOffset() {
            return mScrollOffsetManager.computeVerticalScrollOffset();
        }

        @Override
        public int computeVerticalScrollExtent() {
            return mScrollOffsetManager.computeVerticalScrollExtent();
        }

        @Override
        public void computeScroll() {
            if (isDestroyed(NO_WARN)) return;
            AwContentsJni.get()
                    .onComputeScroll(
                            mNativeAwContents, AnimationUtils.currentAnimationTimeMillis());
        }

        @Override
        public boolean onCheckIsTextEditor() {
            if (isDestroyed(NO_WARN)) return false;
            assert mWebContents != null;
            ImeAdapter adapter = assertNonNull(ImeAdapter.fromWebContents(mWebContents));
            // Gracefully handle a null adapter in non-debug builds.
            return adapter != null && adapter.onCheckIsTextEditor();
        }

        @Override
        public AccessibilityNodeProvider getAccessibilityNodeProvider() {
            if (isDestroyed(NO_WARN)) return null;
            WebContentsAccessibility wcax = getWebContentsAccessibility();
            return wcax != null ? wcax.getAccessibilityNodeProvider() : null;
        }

        @Override
        public boolean performAccessibilityAction(final int action, final Bundle arguments) {
            return false;
        }

        @Override
        public void onStartTemporaryDetach() {
            mTemporarilyDetached = true;
        }

        @Override
        public void onFinishTemporaryDetach() {
            mTemporarilyDetached = false;
        }
    }

    @NativeMethods
    interface Natives {
        JniUniquePtr<NativeAwContents> init(long browserContextPointer);

        boolean hasRequiredHardwareExtensions();

        void setAwDrawSWFunctionTable(long functionTablePointer);

        int getNativeInstanceCount();

        void updateDefaultLocale(
                @JniType("std::string") String locale, @JniType("std::string") String localeList);

        @JniType("base::i18n::LanguageTag")
        String getSafeBrowsingLocaleForTesting();

        AwContents fromWebContents(WebContents webContents);

        long createNavigationUIData(@AwNavigationInitiator int navigationInitiator);

        void setJavaPeers(
                JniPtr<NativeAwContents> self,
                AwContents awContents,
                AwWebContentsDelegate webViewWebContentsDelegate,
                AwContentsClientBridge contentsClientBridge,
                AwContentsIoThreadClient ioThreadClient,
                InterceptNavigationDelegate navigationInterceptionDelegate,
                AwNavigationClient navigationClient,
                AwMediaCaptureController mediaCaptureController);

        void moveHeaderInterceptorsToNewAwContents(
                JniPtr<NativeAwContents> self, JniPtr<NativeAwContents> newAwContents);

        void initializeAndroidAutofill(JniPtr<NativeAwContents> self);

        void initSensitiveContentClient(JniPtr<NativeAwContents> self);

        WebContents getWebContents(JniPtr<NativeAwContents> self);

        AwBrowserContext getBrowserContext(JniPtr<NativeAwContents> self);

        JniRawPtr<AwHeaderInterceptorStore.Native> getHeaderInterceptorStoreFromJava(
                JniPtr<NativeAwContents> self);

        JniRawPtr<AwMediaCaptureController.Native> getMediaCaptureControllerFromJava(
                JniPtr<NativeAwContents> self);

        void setCompositorFrameConsumer(
                JniPtr<NativeAwContents> self, long nativeCompositorFrameConsumer);

        void documentHasImages(JniPtr<NativeAwContents> self, Message message);

        // Delivers `payload`, which must hold a SharedArrayBuffer, to the main frame's
        // document. Unlike WebContents#postMessageToMainFrame this can carry the shared
        // memory region backing the buffer. An empty `targetOrigin` is a wildcard.
        void postSharedArrayBufferMessageToMainFrame(
                JniPtr<NativeAwContents> self,
                MessagePayload payload,
                @JniType("std::u16string") String targetOrigin,
                @Nullable MessagePort[] ports);

        void generateMHTML(
                JniPtr<NativeAwContents> self,
                @JniType("std::string") String path,
                Callback<String> callback);

        void addVisitedLinks(
                JniPtr<NativeAwContents> self,
                @JniType("std::vector<std::string>") String[] visitedLinks);

        void zoomBy(JniPtr<NativeAwContents> self, float delta);

        void onComputeScroll(JniPtr<NativeAwContents> self, long currentAnimationTimeMillis);

        boolean onDraw(
                JniPtr<NativeAwContents> self,
                Canvas canvas,
                boolean isHardwareAccelerated,
                int scrollX,
                int scrollY,
                int visibleLeft,
                int visibleTop,
                int visibleRight,
                int visibleBottom,
                boolean forceAuxiliaryBitmapRendering);

        float getVelocityInPixelsPerSecond(JniPtr<NativeAwContents> self);

        boolean needToDrawBackgroundColor(JniPtr<NativeAwContents> self);

        void findAllAsync(
                JniPtr<NativeAwContents> self, @JniType("std::u16string") String searchString);

        void findNext(JniPtr<NativeAwContents> self, boolean forward);

        void clearMatches(JniPtr<NativeAwContents> self);

        void clearCache(JniPtr<NativeAwContents> self, boolean includeDiskFiles);

        byte[] getCertificate(JniPtr<NativeAwContents> self);

        void updateLastHitTestData(JniPtr<NativeAwContents> self);

        void onSizeChanged(JniPtr<NativeAwContents> self, int w, int h, int ow, int oh);

        void onTopControlsLayoutChanged(JniPtr<NativeAwContents> self);

        void setTopControlsVisibleHeight(JniPtr<NativeAwContents> self, int visibleHeight);

        void scrollTo(JniPtr<NativeAwContents> self, int x, int y);

        void restoreScrollAfterTransition(JniPtr<NativeAwContents> self, int x, int y);

        void smoothScroll(JniPtr<NativeAwContents> self, int targetX, int targetY, long durationMs);

        void setViewVisibility(JniPtr<NativeAwContents> self, boolean visible);

        void setWindowVisibility(JniPtr<NativeAwContents> self, boolean visible);

        void setIsPaused(JniPtr<NativeAwContents> self, boolean paused);

        void setAsyncScrollingEnabled(JniPtr<NativeAwContents> self, boolean enabled);

        void onAttachedToWindow(JniPtr<NativeAwContents> self, int w, int h);

        void onDetachedFromWindow(JniPtr<NativeAwContents> self);

        boolean isVisible(JniPtr<NativeAwContents> self);

        boolean isDisplayingInterstitialForTesting(JniPtr<NativeAwContents> self);

        void setDipScale(JniPtr<NativeAwContents> self, float dipScale);

        @JniType("std::string")
        String getScheme(JniPtr<NativeAwContents> self);

        void onInputEvent(JniPtr<NativeAwContents> self);

        // Returns null if save state fails.
        byte[] getOpaqueState(
                JniPtr<NativeAwContents> self, int maxSize, boolean includeForwardState);

        // Returns false if restore state fails.
        boolean restoreFromOpaqueState(JniPtr<NativeAwContents> self, byte[] state);

        @Nullable
        JniUniquePtr<NativeAwContents> releasePopupAwContents(JniPtr<NativeAwContents> self);

        void focusFirstNode(JniPtr<NativeAwContents> self);

        void setBackgroundColor(JniPtr<NativeAwContents> self, int color);

        JniUniquePtr<AwPicture.NativeAwPicture> capturePicture(
                JniPtr<NativeAwContents> self, int width, int height);

        void enableOnNewPicture(JniPtr<NativeAwContents> self, boolean enabled);

        void insertVisualStateCallback(
                JniPtr<NativeAwContents> self, long requestId, VisualStateCallback callback);

        void clearView(JniPtr<NativeAwContents> self);

        void setExtraHeadersForUrl(
                JniPtr<NativeAwContents> self,
                @JniType("std::string") String url,
                @JniType("std::string") String extraHeaders);

        void invokeGeolocationCallback(
                JniPtr<NativeAwContents> self,
                boolean value,
                @JniType("std::string") String requestingFrame);

        int getEffectivePriority(JniPtr<NativeAwContents> self);

        void setJsOnlineProperty(JniPtr<NativeAwContents> self, boolean networkUp);

        void trimMemory(JniPtr<NativeAwContents> self, int level, boolean visible);

        void createPdfExporter(JniPtr<NativeAwContents> self, AwPdfExporter awPdfExporter);

        void preauthorizePermission(
                JniPtr<NativeAwContents> self,
                @JniType("std::string") String origin,
                long resources);

        void grantLocalSchemeAccessToChildProcess(JniPtr<NativeAwContents> self);

        void resumeLoadingCreatedPopupWebContents(JniPtr<NativeAwContents> self);

        AwRenderProcess getRenderProcess(JniPtr<NativeAwContents> self);

        int addPersistentJavaScript(
                JniPtr<NativeAwContents> self,
                @JniType("std::u16string") String script,
                @JniType("js_injection::mojom::DocumentInjectionTime")
                        @DocumentInjectionTime.EnumType
                        int eventType,
                @JniType("std::vector<std::string>") String[] allowedOriginRules,
                int worldId);

        void removePersistentJavaScript(JniPtr<NativeAwContents> self, int scriptId);

        @JniType("std::u16string")
        String addWebMessageListener(
                JniPtr<NativeAwContents> self,
                WebMessageListenerHolder listener,
                @JniType("std::u16string") String jsObjectName,
                @JniType("std::vector<std::string>") String[] allowedOrigins,
                int worldId);

        void removeWebMessageListener(
                JniPtr<NativeAwContents> self,
                @JniType("std::u16string") String jsObjectName,
                int worldId);

        @JniType("std::vector")
        WebMessageListenerInfo[] getWebMessageListenerInfos(JniPtr<NativeAwContents> self);

        @JniType("std::vector")
        PersistentJavascriptInfo[] getPersistentJavascripts(JniPtr<NativeAwContents> self);

        void flushBackForwardCache(JniPtr<NativeAwContents> self, int reason);

        long startPrerendering(
                JniPtr<NativeAwContents> self,
                @JniType("std::string") String prerenderingUrl,
                @Nullable AwPrefetchParameters prefetchParameters,
                @JniType("base::OnceClosure") Runnable activationCallback,
                @JniType("base::OnceClosure") Runnable errorCallback);

        void cancelPrerendering(JniPtr<NativeAwContents> self, long prerenderId);

        void cancelAllPrerendering(JniPtr<NativeAwContents> self);

        void setGoogleAccountMirroringEnabled(
                JniPtr<NativeAwContents> self,
                boolean enabled,
                @JniType("std::string") String gaiaId);
    }
}
