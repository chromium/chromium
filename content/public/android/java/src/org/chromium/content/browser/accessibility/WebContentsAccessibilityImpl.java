// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content.browser.accessibility;

import static androidx.core.view.accessibility.AccessibilityEventCompat.CONTENT_CHANGE_TYPE_SORT_DIRECTION;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.ACTION_ARGUMENT_EXTEND_SELECTION_BOOLEAN;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.ACTION_ARGUMENT_HTML_ELEMENT_STRING;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.ACTION_ARGUMENT_MOVEMENT_GRANULARITY_INT;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.ACTION_ARGUMENT_PROGRESS_VALUE;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.ACTION_ARGUMENT_SELECTION_END_INT;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.ACTION_ARGUMENT_SELECTION_START_INT;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.ACTION_ARGUMENT_SET_TEXT_CHARSEQUENCE;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_ACCESSIBILITY_FOCUS;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_CLEAR_ACCESSIBILITY_FOCUS;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_CLEAR_FOCUS;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_CLICK;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_COLLAPSE;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_CONTEXT_CLICK;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_COPY;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_CUT;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_EXPAND;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_FOCUS;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_HIDE_TOOLTIP;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_IME_ENTER;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_LONG_CLICK;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_NEXT_AT_MOVEMENT_GRANULARITY;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_NEXT_HTML_ELEMENT;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_PAGE_DOWN;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_PAGE_LEFT;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_PAGE_RIGHT;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_PAGE_UP;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_PASTE;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_PREVIOUS_AT_MOVEMENT_GRANULARITY;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_PREVIOUS_HTML_ELEMENT;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_SCROLL_BACKWARD;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_SCROLL_DOWN;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_SCROLL_FORWARD;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_SCROLL_LEFT;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_SCROLL_RIGHT;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_SCROLL_UP;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_SET_EXTENDED_SELECTION;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_SET_PROGRESS;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_SET_SELECTION;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_SET_TEXT;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_SHOW_ON_SCREEN;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_SHOW_TOOLTIP;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.EXTRA_DATA_TEXT_CHARACTER_LOCATION_ARG_LENGTH;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.EXTRA_DATA_TEXT_CHARACTER_LOCATION_ARG_START_INDEX;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.EXTRA_DATA_TEXT_CHARACTER_LOCATION_IN_WINDOW_KEY;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.EXTRA_DATA_TEXT_CHARACTER_LOCATION_KEY;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.MOVEMENT_GRANULARITY_CHARACTER;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.MOVEMENT_GRANULARITY_LINE;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.MOVEMENT_GRANULARITY_PARAGRAPH;
import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.MOVEMENT_GRANULARITY_WORD;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.content.browser.accessibility.AccessibilityNodeInfoBuilder.EXTRAS_DATA_REQUEST_IMAGE_DATA_KEY;
import static org.chromium.content.browser.accessibility.AccessibilityNodeInfoBuilder.EXTRAS_KEY_REQUEST_LAYOUT_BASED_ACTIONS;
import static org.chromium.content.browser.accessibility.AccessibilityNodeInfoBuilder.EXTRAS_KEY_URL;
import static org.chromium.content.browser.accessibility.AccessibilityNodeInfoBuilder.EXTRA_SELECTION_END_OFFSET_TYPE;
import static org.chromium.content.browser.accessibility.AccessibilityNodeInfoBuilder.EXTRA_SELECTION_START_OFFSET_TYPE;
import static org.chromium.content.browser.accessibility.AccessibilityNodeInfoBuilder.OFFSET_TYPE_TEXT;
import static org.chromium.content_public.browser.ContentFeatureList.ACCESSIBILITY_MANAGE_BROADCAST_RECEIVER_ON_BACKGROUND;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.app.Application;
import android.app.Application.ActivityLifecycleCallbacks;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.ReceiverCallNotAllowedException;
import android.graphics.Rect;
import android.graphics.RectF;
import android.os.Build;
import android.os.Bundle;
import android.os.Parcel;
import android.util.LongSparseArray;
import android.util.SparseArray;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewParent;
import android.view.ViewStructure;
import android.view.accessibility.AccessibilityEvent;
import android.view.accessibility.AccessibilityNodeInfo;
import android.view.accessibility.AccessibilityNodeInfo.Selection;
import android.view.accessibility.AccessibilityNodeProvider;
import android.view.autofill.AutofillManager;
import android.view.inputmethod.EditorInfo;

import androidx.annotation.RequiresApi;
import androidx.annotation.VisibleForTesting;
import androidx.core.view.accessibility.AccessibilityNodeInfoCompat;
import androidx.core.view.accessibility.AccessibilityNodeProviderCompat;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.ax.mojom.Action;
import org.chromium.base.ActivityLifecycleCallbacksAdapter;
import org.chromium.base.CommandLine;
import org.chromium.base.ContextUtils;
import org.chromium.base.Log;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.StrictModeContext;
import org.chromium.base.TraceEvent;
import org.chromium.base.UserData;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskRunner;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.BuildConfig;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.content.browser.WindowEventObserver;
import org.chromium.content.browser.WindowEventObserverManager;
import org.chromium.content.browser.accessibility.AccessibilityActionAndEventTracker.WindowContentChangedSubtype;
import org.chromium.content.browser.accessibility.AccessibilityDelegate.AccessibilityCoordinates;
import org.chromium.content.browser.accessibility.AccessibilityNodeInfoBuilder.BuilderDelegate;
import org.chromium.content.browser.accessibility.AutoDisableAccessibilityHandler.Client;
import org.chromium.content.browser.accessibility.captioning.CaptioningController;
import org.chromium.content.browser.input.ImeAdapterImpl;
import org.chromium.content.browser.webcontents.WebContentsImpl;
import org.chromium.content_public.browser.ContentFeatureList;
import org.chromium.content_public.browser.ContentFeatureMap;
import org.chromium.content_public.browser.Page;
import org.chromium.content_public.browser.Visibility;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.WebContents.UserDataFactory;
import org.chromium.content_public.browser.WebContentsAccessibility;
import org.chromium.content_public.browser.WebContentsObserver;
import org.chromium.content_public.common.ContentFeatures;
import org.chromium.ui.accessibility.AccessibilityFeatures;
import org.chromium.ui.accessibility.AccessibilityFeaturesMap;
import org.chromium.ui.accessibility.AccessibilityState;
import org.chromium.ui.accessibility.AccessibilitySwitches;
import org.chromium.ui.accessibility.NativeAXTreeUpdate;
import org.chromium.ui.base.ViewAndroidDelegate;
import org.chromium.ui.base.WindowAndroid;

import java.lang.ref.WeakReference;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;

/**
 * Implementation of {@link WebContentsAccessibility} interface. Native accessibility for a {@link
 * WebContents}. Actual native instance is created lazily upon the first request from Android
 * framework on {@link AccessibilityNodeProvider}, and shares the lifetime with {@link WebContents}.
 * Internally this class uses the {@link AccessibilityNodeProviderCompat} interface, and uses the
 * {@link AccessibilityNodeInfoCompat} object for the virtual tree, but will unwrap and surface the
 * non-Compat versions of these for any clients.
 */
@JNINamespace("content")
@NullMarked
public class WebContentsAccessibilityImpl extends AccessibilityNodeProviderCompat
        implements WebContentsAccessibility,
                WindowEventObserver,
                UserData,
                AccessibilityState.Listener,
                ViewAndroidDelegate.ContainerViewObserver {
    private static final String TAG = "A11yImpl";

    // Constant for paragraph predicate key from web_contents_accessibility_helper.cc
    private static final String PARAGRAPH_ELEMENT_TYPE = "PARAGRAPH";

    // Constant for no granularity selected.
    private static final int NO_GRANULARITY_SELECTED = 0;

    // Delay times for throttling of successive AccessibilityEvents in milliseconds.
    private static final int ACCESSIBILITY_EVENT_DELAY_DEFAULT = 100;
    private static final int ACCESSIBILITY_EVENT_DELAY_HOVER = 50;

    // Delay time for disabling renderer accessibility when no services are enabled. Used to prevent
    // churn if an accessibility service is quickly disabled then re-enabled.
    private static final int NO_ACCESSIBILITY_SERVICES_ENABLED_DELAY_MS = 5 * 1000;

    // Maximum number of times that the auto-disable feature can affect |this|.
    private static final int AUTO_DISABLE_SINGLE_INSTANCE_TOGGLE_LIMIT = 3;

    // Extended selection indices
    public static final int EXT_SEL_START_NODE = 0;
    public static final int EXT_SEL_START_OFFSET = 1;
    public static final int EXT_SEL_START_OFFSET_TYPE = 2;
    public static final int EXT_SEL_END_NODE = 3;
    public static final int EXT_SEL_END_OFFSET = 4;
    public static final int EXT_SEL_END_OFFSET_TYPE = 5;

    // Selection range as text offsets indices
    private static final int SEL_START_OFFSET = 0;
    private static final int SEL_END_OFFSET = 1;

    // Accessibility extras key for absolute drawing order (paint order among all
    // nodes in tree). Used to compute occlusion.
    // TODO(419600429): Update to retrieve this string from AccessibilityNodeInfo when possible.
    @VisibleForTesting(otherwise = VisibleForTesting.PRIVATE)
    public static final String EXTRA_DATA_ABSOLUTE_DRAWING_ORDER_KEY =
            "android.view.accessibility.extra.ABSOLUTE_DRAWING_ORDER";

    private final AccessibilityDelegate mDelegate;
    private final boolean mHasNativeAxTree;
    protected Context mContext;
    private final @Nullable String mProductVersion;
    protected long mNativeObj;
    private boolean mIsHovering;
    private int mLastHoverId = View.NO_ID;
    private int mCurrentRootId;
    protected View mView;
    private boolean mPendingScrollToMakeNodeVisible;
    private boolean mNotifyFrameInfoInitializedCalled;
    private boolean mAccessibilityEnabledOverride;
    private int mSelectionGranularity;
    private int mAccessibilityFocusId;
    private int mLastAccessibilityFocusId = View.NO_ID;
    private @Nullable View mAutofillPopupView;
    private @Nullable CaptioningController mCaptioningController;
    private @Nullable String mSupportedHtmlElementTypes;
    private final AccessibilityNodeInfoBuilder mAccessibilityNodeInfoBuilder;
    private boolean mHasFinishedLatestAccessibilitySnapshot;
    private boolean mPendingSetSequentialFocus;
    private boolean mDidSendAnyEvent;
    private int mPendingLoadCompleteId = View.NO_ID;
    private static boolean sSuppressLoadCompleteEventForTesting;

    /**
     * Tells if a movement at granularity action (ACTION_PREVIOUS/NEXT_AT_MOVEMENT_GRANULARITY) with
     * ACTION_ARGUMENT_EXTEND_SELECTION_BOOLEAN set to true has been running. The value is reset
     * when accessibility focus is changed or another movement at granularity action is received
     * with the argument set to false.
     */
    private boolean mIsCurrentlyExtendingSelection;

    /** This value should match the one in android.view.accessibility.AccessibilityNodeInfo. */
    private static final int UNDEFINED_SELECTION_INDEX = -1;

    /**
     * Start index of movement at granularity. When accessibility focus is changed and there is an
     * existing extended selection that ends at the accessibility focus node, this variable is
     * initialized to the selection end offset; otherwise UNDEFINED_SELECTION_INDEX. The value is
     * also reset whenever the text or selection in the editable node changes independently of
     * granularity movement. The value is updated before and after movement at granularity actions.
     */
    private int mMovementAtGranularityIndex = UNDEFINED_SELECTION_INDEX;

    /**
     * Selection start index for movement at granularity actions when
     * ACTION_ARGUMENT_EXTEND_SELECTION_BOOLEAN is set to true. This value is set at the first such
     * action and maintained in the next ones. The value is only used for updating selection on
     * editable nodes.
     */
    private int mSelectionStartIndex;

    // Observer for WebContents, used to update state when |this| is shown/hidden.
    private @Nullable WebContentsObserver mWebContentsObserver;

    // Tracker for all actions performed and events sent by this instance, used for testing.
    private @Nullable AccessibilityActionAndEventTracker mTracker;

    // Helper object to track and record values relevant to histograms.
    private final AccessibilityHistogramRecorder mHistogramRecorder;

    // Whether accessibility focus should be set to the page when it finishes loading.
    // This only applies if an accessibility service like TalkBack is running.
    // This is desirable behavior for a browser window, but not for an embedded
    // WebView.
    private boolean mShouldFocusOnPageLoad;

    // True if this instance is a candidate to have the image descriptions feature enabled. The
    // feature is dependent on embedder behavior and screen reader state. Default false.
    private boolean mIsImageDescriptionsCandidate;

    // If true, the web contents are obscured by another view and we will return a null
    // AccessibilityNodeProvider, and will not process touch exploration events or calls to
    // performAction. If false, all accessibility requests will be honored. When null, treat the
    // value as false, this is to differentiate between an initial value and a value set by a
    // client, since we assert the value is changed with each call to the setter. (Default: null).
    private @Nullable Boolean mIsObscuredByAnotherView;

    // This array maps a given virtualViewId to an |AccessibilityNodeInfoCompat| for that view. We
    // use this to update a node quickly rather than building from one scratch each time.
    private final SparseArray<AccessibilityNodeInfoCompat> mNodeInfoCache = new SparseArray<>();
    private final SparseArray<Rect> mOccludingRects = new SparseArray<>();

    // This handles the dispatching of accessibility events. It acts as an intermediary where we can
    // apply throttling rules, delay event construction, etc.
    private final AccessibilityEventDispatcher mEventDispatcher;
    private volatile @Nullable String mSystemLanguageTag;
    private final BroadcastReceiver mBroadcastReceiver =
            new BroadcastReceiver() {
                @Override
                public void onReceive(Context context, Intent intent) {
                    mSystemLanguageTag = Locale.getDefault().toLanguageTag();
                }
            };

    // Only un-register the broadcast receiver if this is true, otherwise it would result in a
    // crash.
    private volatile boolean mIsBroadcastReceiverRegistered;

    // Set of all nodes that have received a request to populate image data. The request only needs
    // to be run once per node, and it completes asynchronously. We track which nodes have already
    // started the async request so that if downstream apps request the same node multiple times
    // we can avoid doing the extra work.
    private final Set<Integer> mImageDataRequestedNodes = new HashSet<Integer>();

    // Handler for the "Auto Disable" accessibility feature and related state variables.
    private final AutoDisableAccessibilityHandler mAutoDisableAccessibilityHandler;
    private boolean mIsCurrentlyAutoDisabled;
    private int mAutoDisableUsageCounter;
    private boolean mIsAutoDisableAccessibilityCandidate;

    // To avoid any potential synchronization issues we post all broadcast receiver registration
    // actions to the same sequence to be run serially.
    private static final TaskRunner sSequencedTaskRunner =
            PostTask.createSequencedTaskRunner(TaskTraits.BEST_EFFORT_MAY_BLOCK);

    // Fake android framework's cache for testing.
    private @Nullable FakeAndroidCache mFakeAndroidCache;

    // A map of native helper objects to their Java counterparts allows unlimited scaling in number
    // of tabs.
    private static final LongSparseArray<WeakReference<WebContentsAccessibilityImpl>>
            sNativeHelperMap = new LongSparseArray<>();

    @CalledByNative
    private static @Nullable WebContentsAccessibilityImpl get(long nativeObj) {
        WeakReference<WebContentsAccessibilityImpl> managerRef = sNativeHelperMap.get(nativeObj);
        return managerRef != null ? managerRef.get() : null;
    }

    /** Create a WebContentsAccessibilityImpl object. */
    private static class Factory implements UserDataFactory<WebContentsAccessibilityImpl> {
        @Override
        public WebContentsAccessibilityImpl create(WebContents webContents) {
            return createForDelegate(new WebContentsAccessibilityDelegate(webContents));
        }
    }

    private static final class UserDataFactoryLazyHolder {
        private static final UserDataFactory<WebContentsAccessibilityImpl> INSTANCE = new Factory();
    }

    private static @Nullable UserDataFactory<WebContentsAccessibilityImpl> sFactoryForTesting;
    private static @Nullable Boolean sHasEnabledAutofillServices;
    private static @Nullable ActivityLifecycleCallbacks sActivityLifecycleCallbacks;

    /**
     * Overrides the factory that {@link #fromWebContents} uses to create the instance for a
     * WebContents, so that a test can supply its own instance (e.g. a Mockito mock) from the very
     * first creation, instead of replacing a real instance after it has been created.
     */
    public static void setFactoryForTesting(
            @Nullable UserDataFactory<WebContentsAccessibilityImpl> factory) {
        sFactoryForTesting = factory;
        ResettersForTesting.register(() -> sFactoryForTesting = null);
    }

    /**
     * Returns whether an Autofill service is enabled via {@code autofillManager}. When an {@link
     * Application} is available and {@link ContentFeatureList#sClankStartupOptimizations} is
     * enabled, caches the result across instances and clears the cache on {@link Activity} pause or
     * resume.
     */
    @VisibleForTesting
    static boolean hasEnabledAutofillServices(AutofillManager autofillManager) {
        Application application = getApplication();
        if (application == null || !ContentFeatureList.sClankStartupOptimizations.isEnabled()) {
            return autofillManager.hasEnabledAutofillServices();
        }
        if (sHasEnabledAutofillServices != null) {
            return sHasEnabledAutofillServices;
        }
        boolean hasEnabledServices = autofillManager.hasEnabledAutofillServices();
        registerAutofillCacheInvalidation(application);
        sHasEnabledAutofillServices = hasEnabledServices;
        return hasEnabledServices;
    }

    private static void registerAutofillCacheInvalidation(Application application) {
        if (sActivityLifecycleCallbacks != null) return;
        sActivityLifecycleCallbacks =
                new ActivityLifecycleCallbacksAdapter() {
                    @Override
                    public void onActivityPaused(Activity activity) {
                        sHasEnabledAutofillServices = null;
                    }

                    @Override
                    public void onActivityResumed(Activity activity) {
                        sHasEnabledAutofillServices = null;
                    }
                };
        application.registerActivityLifecycleCallbacks(sActivityLifecycleCallbacks);
        ResettersForTesting.register(
                WebContentsAccessibilityImpl::resetHasEnabledAutofillServicesForTesting);
    }

    private static @Nullable Application getApplication() {
        Context context = ContextUtils.getApplicationContext();
        while (context instanceof ContextWrapper wrapper) {
            if (context instanceof Application application) {
                return application;
            }
            context = wrapper.getBaseContext();
        }
        return null;
    }

    /** Resets the cached Autofill service state and unregisters lifecycle callbacks. */
    static void resetHasEnabledAutofillServicesForTesting() {
        sHasEnabledAutofillServices = null;
        if (sActivityLifecycleCallbacks != null) {
            Application application = getApplication();
            if (application != null) {
                application.unregisterActivityLifecycleCallbacks(sActivityLifecycleCallbacks);
            }
            sActivityLifecycleCallbacks = null;
        }
    }

    public static @Nullable WebContentsAccessibilityImpl fromWebContents(WebContents webContents) {
        return webContents.getOrSetUserData(
                WebContentsAccessibilityImpl.class,
                sFactoryForTesting != null
                        ? sFactoryForTesting
                        : UserDataFactoryLazyHolder.INSTANCE);
    }

    public static WebContentsAccessibilityImpl fromDelegate(AccessibilityDelegate delegate) {
        // If WebContents exists, {@link #fromWebContents} should be used.
        assert delegate.getWebContents() == null;
        return createForDelegate(delegate);
    }

    private static WebContentsAccessibilityImpl createForDelegate(AccessibilityDelegate delegate) {
        return new WebContentsAccessibilityImpl(delegate);
    }

    protected WebContentsAccessibilityImpl(AccessibilityDelegate delegate) {
        TraceEvent.begin("WebContentsAccessibilityImpl.ctor");
        mDelegate = delegate;
        mView = mDelegate.getContainerView();
        mContext = mView.getContext();
        mProductVersion = mDelegate.getProductVersion();

        // Need to be initialized before AXTreeUpdate initialization because updateMaxNodesInCache
        // gets called then. Also needs to be initialized before the WindowEventObserver is added,
        // which may call #onAttachedToWindow (or detached) if that is the current state.
        mHistogramRecorder = new AccessibilityHistogramRecorder();

        if (ContentFeatureMap.isEnabled(
                        ContentFeatures.ACCESSIBILITY_REQUEST_SCOPED_CONTENT_CHANGED_EVENTS)
                && AccessibilityState.isAccessibilityToolPresent()
                && Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            mFakeAndroidCache = new FakeAndroidCache(this, mHistogramRecorder);
        }

        WebContents webContents = mDelegate.getWebContents();
        if (webContents != null) {
            mCaptioningController = CaptioningController.fromWebContents(webContents);
            WindowEventObserverManager.from(webContents).addObserver(this);
            assumeNonNull(webContents.getViewAndroidDelegate()).addObserver(this);
        }
        mDelegate.setOnScrollPositionChangedCallback(
                () -> {
                    handleScrollPositionChanged(mAccessibilityFocusId);
                    moveAccessibilityFocusToId(mAccessibilityFocusId);
                });

        AccessibilityState.addListener(this);

        mAccessibilityNodeInfoBuilder =
                new AccessibilityNodeInfoBuilder(
                        new BuilderDelegate() {
                            @Override
                            public View getView() {
                                return mView;
                            }

                            @Override
                            public Context getContext() {
                                return mContext;
                            }

                            @Override
                            public int currentRootId() {
                                return mCurrentRootId;
                            }

                            @Override
                            public int currentAccessibilityFocusId() {
                                return mAccessibilityFocusId;
                            }

                            @Override
                            public @Nullable String getLanguageTag() {
                                return mSystemLanguageTag;
                            }

                            @Override
                            public @Nullable String getSupportedHtmlTags() {
                                return mSupportedHtmlElementTypes;
                            }

                            @Override
                            public AccessibilityCoordinates getAccessibilityCoordinates() {
                                return mDelegate.getAccessibilityCoordinates();
                            }

                            @Override
                            public SparseArray<Rect> getOccludingRects() {
                                return mOccludingRects;
                            }
                        });

        mAutoDisableAccessibilityHandler =
                new AutoDisableAccessibilityHandler(
                        new Client() {
                            @Override
                            public View getView() {
                                return mView;
                            }

                            @Override
                            public void onDisabled() {
                                assert mNativeObj != 0
                                        : "Native code is not initialized, but disable was called.";
                                TraceEvent.begin(
                                        "WebContentsAccessibilityImpl."
                                                + "AutoDisableAccessibilityHandler.onDisabled");
                                mHistogramRecorder.onDisableCalled(mAutoDisableUsageCounter == 0);
                                // If the Auto-disable timer has expired, begin disabling the
                                // renderer, and clearing the Java-side caches. Changing AXModes
                                // must be done on the main thread.
                                WebContentsAccessibilityImplJni.get()
                                        .disableRendererAccessibility(mNativeObj);
                                mEventDispatcher.clearQueue();
                                mNodeInfoCache.clear();
                                mIsCurrentlyAutoDisabled = true;
                                TraceEvent.end(
                                        "WebContentsAccessibilityImpl."
                                                + "AutoDisableAccessibilityHandler.onDisabled");
                            }
                        });

        // Define our delays on a per event type basis.
        Map<Integer, Integer> eventThrottleDelays = new HashMap<Integer, Integer>();
        eventThrottleDelays.put(
                AccessibilityEvent.TYPE_VIEW_SCROLLED, ACCESSIBILITY_EVENT_DELAY_DEFAULT);
        eventThrottleDelays.put(
                AccessibilityEvent.TYPE_WINDOW_CONTENT_CHANGED, ACCESSIBILITY_EVENT_DELAY_DEFAULT);
        eventThrottleDelays.put(
                AccessibilityEvent.TYPE_VIEW_HOVER_ENTER, ACCESSIBILITY_EVENT_DELAY_HOVER);

        // Define events to throttle without regard for |virtualViewId|.
        Set<Integer> viewIndependentEvents = new HashSet<Integer>();
        viewIndependentEvents.add(AccessibilityEvent.TYPE_VIEW_HOVER_ENTER);

        AccessibilityEventDispatcher.Client client =
                new AccessibilityEventDispatcher.Client() {
                    @Override
                    public void postRunnable(Runnable toPost, long delayInMilliseconds) {
                        mView.postDelayed(toPost, delayInMilliseconds);
                    }

                    @Override
                    public void removeRunnable(@Nullable Runnable toRemove) {
                        mView.removeCallbacks(toRemove);
                    }

                    @Override
                    public boolean dispatchEvent(
                            int virtualViewId, int eventType, boolean setSubtreeChanged) {
                        AccessibilityEvent event =
                                buildAccessibilityEvent(
                                        virtualViewId, eventType, setSubtreeChanged);
                        if (event == null) return false;

                        // Invalidate cached state for the node that has changed.
                        clearNodeInfoCacheForGivenId(virtualViewId);

                        requestSendAccessibilityEvent(
                                event, WindowContentChangedSubtype.NONE, virtualViewId);

                        // Always send the ENTER and then the EXIT event, to match a
                        // standard Android View.
                        if (eventType == AccessibilityEvent.TYPE_VIEW_HOVER_ENTER) {
                            AccessibilityEvent exitEvent =
                                    buildAccessibilityEvent(
                                            mLastHoverId, AccessibilityEvent.TYPE_VIEW_HOVER_EXIT);
                            if (exitEvent != null) {
                                requestSendAccessibilityEvent(exitEvent);
                                mLastHoverId = virtualViewId;
                            } else if (virtualViewId != View.NO_ID
                                    && mLastHoverId != virtualViewId) {
                                // If IDs become mismatched, or on first hover, this will
                                // sync the values again so all further hovers have
                                // correct event pairing.
                                mLastHoverId = virtualViewId;
                            }
                        }

                        return true;
                    }
                };
        mEventDispatcher =
                new AccessibilityEventDispatcher(
                        client, eventThrottleDelays, viewIndependentEvents, new HashSet<Integer>());

        JniPtr<NativeAXTreeUpdate> nativeAxTree = mDelegate.getNativeAXTree();
        mHasNativeAxTree = nativeAxTree != null;
        if (nativeAxTree != null) {
            initializeNativeWithAXTreeUpdate(nativeAxTree);
        }
        // If the AXTree is not provided, native is initialized lazily, when node provider is
        // actually requested.

        if (!BuildConfig.IS_FOR_TEST) {
            // The system service call for AutofillManager can timeout and throws an Exception.
            // This is treated differently in each version of Android, so we must catch a
            // generic Exception. (refer to crbug.com/1186406 or AutofillManagerWrapper ctor).
            try {
                AutofillManager autofillManager = mContext.getSystemService(AutofillManager.class);
                if (autofillManager != null
                        && autofillManager.isEnabled()
                        && hasEnabledAutofillServices(autofillManager)) {
                    // Native accessibility is usually initialized when getAccessibilityNodeProvider
                    // is called, but the Autofill compatibility bridge only calls that method after
                    // it has received the first accessibility events. To solve the chicken-and-egg
                    // problem, always initialize the native parts when the user has an Autofill
                    // service enabled.
                    getAccessibilityNodeProvider();
                }
            } catch (Exception e) {
                Log.e(TAG, "AutofillManager did not resolve before time limit.");
            }
        }

        TraceEvent.end("WebContentsAccessibilityImpl.ctor");
    }

    /**
     * Called after the native a11y part is initialized. Overridable by subclasses to do
     * initialization that is not required until the native is set up.
     */
    protected void onNativeInit() {
        TraceEvent.begin("WebContentsAccessibilityImpl.onNativeInit");
        mHistogramRecorder.updateTimeOfNativeInitialization();
        mAccessibilityFocusId = View.NO_ID;
        mLastAccessibilityFocusId = View.NO_ID;
        mIsHovering = false;
        mCurrentRootId = View.NO_ID;
        mDidSendAnyEvent = false;

        mSupportedHtmlElementTypes =
                WebContentsAccessibilityImplJni.get().getSupportedHtmlElementTypes(mNativeObj);

        // Register a broadcast receiver for locale change.
        if (mView.isAttachedToWindow()) {
            if (ContentFeatureMap.isEnabled(
                    ACCESSIBILITY_MANAGE_BROADCAST_RECEIVER_ON_BACKGROUND)) {
                // To prevent having empty languageTag until this background task runs.
                mSystemLanguageTag = Locale.getDefault().toLanguageTag();
                sSequencedTaskRunner.execute(this::registerLocaleChangeReceiver);
            } else {
                registerLocaleChangeReceiver();
            }
        }

        // Define a set of relevant AccessibilityEvents.
        Runnable serviceMaskRunnable =
                () -> {
                    mEventDispatcher.updateRelevantEventTypes(
                            AccessibilityState.relevantEventTypesForCurrentServices());
                };
        mView.post(serviceMaskRunnable);

        // Send state values set by embedders to native-side objects.
        refreshNativeState();

        // Finally, also see if we need to fire a load complete event.
        handleInitialLoadComplete(mPendingLoadCompleteId);

        TraceEvent.end("WebContentsAccessibilityImpl.onNativeInit");
    }

    @CalledByNative
    protected void onNativeObjectDestroyed() {
        if (mNativeObj == 0) return;
        WeakReference<WebContentsAccessibilityImpl> oldValue = sNativeHelperMap.get(mNativeObj);
        sNativeHelperMap.remove(mNativeObj);
        assert oldValue != null;
        assert oldValue.get() == this;
        mNativeObj = 0;
    }

    @Override
    public boolean isNativeInitialized() {
        return mNativeObj != 0;
    }

    @Override
    @Nullable
    public AccessibilityNodeInfoCompat findFocus(int focus) {
        if (!isAccessibilityEnabled()) return null;

        if (focus == AccessibilityNodeInfoCompat.FOCUS_ACCESSIBILITY) {
            if (mAccessibilityFocusId != View.NO_ID) {
                return createAccessibilityNodeInfo(mAccessibilityFocusId);
            }
        } else if (focus == AccessibilityNodeInfoCompat.FOCUS_INPUT) {
            int id = WebContentsAccessibilityImplJni.get().getFocus(mNativeObj);
            if (id != 0) {
                return createAccessibilityNodeInfo(id);
            }
        }

        return null;
    }

    private boolean isRootManagerConnected() {
        return isNativeInitialized()
                && WebContentsAccessibilityImplJni.get().isRootManagerConnected(mNativeObj);
    }

    public boolean isAccessibilityEnabled() {
        return isNativeInitialized()
                && WebContentsAccessibilityImplJni.get().isAXModeChangeAllowed(mNativeObj)
                && (mAccessibilityEnabledOverride
                        // The following two checks are both required. Due to previous experiences
                        // with possible races, either being true should be sufficient for us to
                        // enable accessibility.
                        || AccessibilityState.isAccessibilityManagerEnabled()
                        || AccessibilityState.isAnyAccessibilityServiceEnabled());
    }

    public void addSpellingErrorForTesting(int virtualViewId, int startOffset, int endOffset) {
        WebContentsAccessibilityImplJni.get()
                .addSpellingErrorForTesting(mNativeObj, virtualViewId, startOffset, endOffset);
    }

    public void setMaxContentChangedEventsToFireForTesting(int maxEvents) {
        WebContentsAccessibilityImplJni.get()
                .setMaxContentChangedEventsToFireForTesting(mNativeObj, maxEvents);
    }

    public SparseArray<Rect> getOccludingRectsForTesting() {
        return mOccludingRects;
    }

    public int @Nullable [] getChildIdsForTesting(int virtualViewId) {
        if (!isNativeInitialized()) return null;
        assert isRootManagerConnected()
                : "Accessibility root manager should be connected when the native object is"
                + " initialized.";
        return WebContentsAccessibilityImplJni.get()
                .getChildIdsForTesting(mNativeObj, virtualViewId);
    }

    // TODO(crbug.com/485227837): Rename experiment's methods
    public int @Nullable [] getChildIdsForExperiment(int virtualViewId) {
        if (!isRootManagerConnected()) return null;
        return WebContentsAccessibilityImplJni.get()
                .getChildIdsForExperiment(mNativeObj, virtualViewId);
    }

    public int getParentIdForTesting(int virtualViewId) {
        if (!isNativeInitialized()) return View.NO_ID;
        assert isRootManagerConnected()
                : "Accessibility root manager should be connected when the native object is"
                        + " initialized.";
        return WebContentsAccessibilityImplJni.get()
                .getParentIdForTesting(mNativeObj, virtualViewId); // IN-TEST
    }

    public int @Nullable [] getLabeledByNodeIdsForTesting(int virtualViewId) {
        if (!isNativeInitialized()) return null;
        assert isRootManagerConnected()
                : "Accessibility root manager should be connected when the native object is"
                        + " initialized.";
        return WebContentsAccessibilityImplJni.get()
                .getLabeledByNodeIdsForTesting(mNativeObj, virtualViewId); // IN-TEST
    }

    public int getRootIdForTesting() {
        assert isNativeInitialized() : "native object is not initialized";
        assert isRootManagerConnected()
                : "Accessibility root manager should be connected when the native object is"
                + " initialized.";
        return WebContentsAccessibilityImplJni.get().getRootId(mNativeObj);
    }

    public int getMaxContentChangedEventsToFireForTesting() {
        return WebContentsAccessibilityImplJni.get()
                .getMaxContentChangedEventsToFireForTesting(mNativeObj);
    }

    public void forceAutoDisableAccessibilityForTesting() {
        mAutoDisableAccessibilityHandler.notifyDisable();
    }

    public void setAccessibilityTrackerForTesting(AccessibilityActionAndEventTracker tracker) {
        mHistogramRecorder.updateTimeOfFirstShown();
        var oldValue = mTracker;
        mTracker = tracker;
        mTracker.setWebContentsAccessibilityImpl(this);
        ResettersForTesting.register(() -> mTracker = oldValue);
    }

    public float getScrollYForTesting() {
        return mDelegate.getAccessibilityCoordinates().getScrollY();
    }

    public void setIsAutoDisableAccessibilityCandidateForTesting(
            boolean isAutoDisableAccessibilityCandidate) {
        mIsAutoDisableAccessibilityCandidate = isAutoDisableAccessibilityCandidate;
    }

    public static void suppressLoadCompleteEventForTesting(boolean suppress) {
        sSuppressLoadCompleteEventForTesting = suppress;
    }

    public void setThrottleDelayForTesting(Map<Integer, Integer> eventThrottleDelays) {
        mEventDispatcher.setEventThrottleDelays(eventThrottleDelays);
    }

    public boolean hasAnyPendingTimersForTesting() {
        return mAutoDisableAccessibilityHandler.hasPendingTimer();
    }

    public boolean hasScopedAXModeForTesting() {
        return WebContentsAccessibilityImplJni.get()
                .hasScopedAXModeForTesting(mNativeObj); // IN-TEST
    }

    public void signalEndOfTestForTesting() {
        WebContentsAccessibilityImplJni.get().signalEndOfTestForTesting(mNativeObj);
    }

    /**
     * Returns whether all expected child accessibility trees (e.g., for iframes) are attached and
     * finished loading.
     */
    public boolean areAllChildTreesLoadedForTesting() {
        if (!isNativeInitialized()) return false;
        return WebContentsAccessibilityImplJni.get()
                .areAllChildTreesLoadedForTesting(mNativeObj); // IN-TEST
    }

    public void resetEventStateForTesting() {
        mEventDispatcher.resetForTesting();
        mHistogramRecorder.resetForTesting();
    }

    public void forceRecordUMAHistogramsForTesting() {
        mHistogramRecorder.recordEventsHistograms();
    }

    public void forceRecordCacheUMAHistogramsForTesting() {
        mHistogramRecorder.recordCacheHistograms();
    }

    public void forceRecordUsageUMAHistogramsForTesting() {
        mHistogramRecorder.recordAccessibilityUsageHistograms();
    }

    public void forceRecordCreateAccessibilityNodeInfoTotalTimeHistogramsForTesting() {
        mHistogramRecorder.recordTotalTimeCreateAccessibilityNodeInfoHistogram();
    }

    public void forceRecordFakeCacheHistogramsForTesting() {
        if (mFakeAndroidCache != null) {
            mFakeAndroidCache.validateAccessibilityForExperiment();
        }
    }

    public boolean hasFinishedLatestAccessibilitySnapshotForTesting() {
        return mHasFinishedLatestAccessibilitySnapshot;
    }

    public Object @Nullable [] getExtendedSelection(int virtualViewId) {
        if (!isNativeInitialized()) return null;
        int[] selection =
                WebContentsAccessibilityImplJni.get()
                        .getExtendedSelection(mNativeObj, virtualViewId);

        if (selection == null) return null;

        AccessibilityNodeInfoCompat startNode =
                createAccessibilityNodeInfo(selection[EXT_SEL_START_NODE]);
        int startOffset = selection[EXT_SEL_START_OFFSET];
        int startOffsetType = selection[EXT_SEL_START_OFFSET_TYPE];
        AccessibilityNodeInfoCompat endNode =
                createAccessibilityNodeInfo(selection[EXT_SEL_END_NODE]);
        int endOffset = selection[EXT_SEL_END_OFFSET];
        int endOffsetType = selection[EXT_SEL_END_OFFSET_TYPE];

        return new Object[] {
            startNode, startOffset, startOffsetType, endNode, endOffset, endOffsetType
        };
    }


    @CalledByNative
    public void handleEndOfTestSignal() {
        // We have received a signal that we have reached the end of a unit test. If we have a
        // tracker listening, set the test is complete.
        if (mTracker != null) {
            mTracker.signalEndOfTest();
        }
    }

    /** Should the AccessibilityNodeInfo cache be cleared on cross-document navigation? */
    private boolean doClearNodeInfoCacheOnCrossDocumentNav() {
        // Constant-time, zero-JNI check to avoid enrolling non-accessibility or cache-disabled
        // clients in the Finch study.
        if (!isNativeInitialized() || mIsCurrentlyAutoDisabled || !isNodeInfoCacheEnabled()) {
            return false;
        }

        return AccessibilityFeaturesMap.sClearCacheOnCrossDocumentNav.isEnabled();
    }

    // WebContentsObserver

    private void registerWebContentsObserver(WebContents webContents) {
        if (mWebContentsObserver != null) return;

        mWebContentsObserver =
                new WebContentsObserver(webContents) {
                    @Override
                    public void primaryPageChanged(Page page) {
                        // Clear obsolete virtual nodes when a new primary page commits.
                        if (doClearNodeInfoCacheOnCrossDocumentNav()) {
                            clearNodeInfoCache();
                        }
                    }

                    @Override
                    public void onVisibilityChanged(@Visibility int visibility) {
                        if (visibility == Visibility.VISIBLE) {
                            // The Tab holding |this| instance was shown, e.g. the user brings
                            // Chrome back to the foreground, switches to this Tab, etc.
                            mHistogramRecorder.updateTimeOfFirstShown();

                            // Accessibility state may have changed while |this| was not shown, so
                            // refresh.
                            refreshNativeState();
                            if (isNativeInitialized()) {
                                // When we are in an initialized state, accessibility may be
                                // disabled. In that case, we should not update the time of native
                                // initialization, and instead only update the time of the last
                                // disabled call so we don't count any time while this instance was
                                // hidden/backgrounded.
                                if (mIsCurrentlyAutoDisabled) {
                                    mHistogramRecorder.showAutoDisabledInstance();
                                } else {
                                    mHistogramRecorder.updateTimeOfNativeInitialization();
                                }
                            }
                        } else {
                            // The Tab holding |this| instance was hidden or occluded, e.g. a new
                            // Tab was opened, user has backgrounded Chrome, opened Settings, etc.
                            // Record usage times and reset state.
                            mHistogramRecorder.recordAccessibilityUsageHistograms();

                            // When the native code was initialized, also record performance
                            // metrics.
                            if (isNativeInitialized()) {
                                mHistogramRecorder.recordAccessibilityPerformanceHistograms();
                                // When we are in an initialized state, accessibility may be
                                // disabled. In that case, we should keep an on-going sum of the
                                // time spent disabled (without counting time while
                                // hidden/backgrounded).
                                if (mIsCurrentlyAutoDisabled) {
                                    mHistogramRecorder.hideAutoDisabledInstance();
                                }
                                mAutoDisableAccessibilityHandler.cancelDisableTimer();
                            }
                        }
                    }
                };
    }

    private void maybeUnregisterReceiver() {
        Runnable doUnregister =
                () -> {
                    if (mIsBroadcastReceiverRegistered) {
                        mIsBroadcastReceiverRegistered = false;
                        ContextUtils.getApplicationContext().unregisterReceiver(mBroadcastReceiver);
                    }
                };

        if (ContentFeatureMap.isEnabled(ACCESSIBILITY_MANAGE_BROADCAST_RECEIVER_ON_BACKGROUND)) {
            // We must always enqueue in case there is already a register task in the queue.
            sSequencedTaskRunner.execute(doUnregister);
        } else {
            doUnregister.run();
        }
    }

    // WindowEventObserver

    @Override
    public void onDetachedFromWindow() {
        assumeNonNull(mCaptioningController);
        try (TraceEvent te =
                TraceEvent.scoped("WebContentsAccessibilityImpl.onDetachedFromWindow")) {
            mCaptioningController.stopListening();

            // Destroy the WebContentsObserver if |this| is no longer attached to a Window, but
            // first record whatever data we have collected since
            // onVisibilityChanged(Visibility.HIDDEN) may not have been called, for example when
            // opening the Tab Switcher. Timers will restart during the next onAttach.
            if (mWebContentsObserver != null) {
                mHistogramRecorder.recordAccessibilityUsageHistograms();
                mWebContentsObserver.observe(null);
                mWebContentsObserver = null;
            }

            // When the native code was initialized, also record performance metrics unregister
            // our broadcast receiver.
            if (isNativeInitialized()) {
                maybeUnregisterReceiver();
                mHistogramRecorder.recordAccessibilityPerformanceHistograms();
                // When we are in an initialized state, accessibility may be disabled. In that
                // case, we should keep an on-going sum of the time spent disabled (without
                // counting time while hidden/backgrounded).
                if (mIsCurrentlyAutoDisabled) {
                    mHistogramRecorder.hideAutoDisabledInstance();
                }
                mAutoDisableAccessibilityHandler.cancelDisableTimer();
            }
        }
    }

    @Override
    public void onAttachedToWindow() {
        assumeNonNull(mCaptioningController);
        assumeNonNull(mWebContentsObserver);
        TraceEvent.begin("WebContentsAccessibilityImpl.onAttachedToWindow");

        // When webContents is non-null (e.g. not a Paint Preview), we will track usage stats.
        if (mDelegate.getWebContents() != null) {
            registerWebContentsObserver(mDelegate.getWebContents());
            mWebContentsObserver.onVisibilityChanged(Visibility.VISIBLE);

            assumeNonNull(mDelegate.getWebContents().getViewAndroidDelegate()).addObserver(this);
            ViewGroup newContainer =
                    (ViewGroup)
                            mDelegate.getWebContents().getViewAndroidDelegate().getContainerView();
            if (mView != newContainer) {
                updateContainerViewInternal(newContainer);
            }
        }

        refreshNativeState();

        // Some devices (e.g. OnePlus) are enforcing a Strict Mode Violation in code outside Chrome,
        // which can result a crash when the listener starts.
        try (StrictModeContext ignored = StrictModeContext.allowDiskWrites()) {
            mCaptioningController.startListening();
        }

        if (isNativeInitialized()) {
            if (ContentFeatureMap.isEnabled(
                    ACCESSIBILITY_MANAGE_BROADCAST_RECEIVER_ON_BACKGROUND)) {
                // To prevent having empty languageTag until this background task runs.
                mSystemLanguageTag = Locale.getDefault().toLanguageTag();
                sSequencedTaskRunner.execute(this::registerLocaleChangeReceiver);
            } else {
                registerLocaleChangeReceiver();
            }
        }
        TraceEvent.end("WebContentsAccessibilityImpl.onAttachedToWindow");
    }

    private void registerLocaleChangeReceiver() {
        try {
            IntentFilter filter = new IntentFilter(Intent.ACTION_LOCALE_CHANGED);
            ContextUtils.registerProtectedBroadcastReceiver(
                    ContextUtils.getApplicationContext(), mBroadcastReceiver, filter);
            mIsBroadcastReceiverRegistered = true;
        } catch (ReceiverCallNotAllowedException e) {
            // WebView may be running inside a BroadcastReceiver, in which case registerReceiver is
            // not allowed.
        }
        mSystemLanguageTag = Locale.getDefault().toLanguageTag();
    }

    @Override
    public void onWindowAndroidChanged(@Nullable WindowAndroid windowAndroid) {
        TraceEvent.begin("WebContentsAccessibilityImpl.onWindowAndroidChanged");
        // When the WindowAndroid changes, we must update our Context reference to the new value.
        // We also need to remove all references to the previous context, which in this case would
        // be the reference in any existing SuggestionSpans. To remove these, clear our cache to
        // recycle all nodes. Any other AccessibilityNodeInfo objects that were created would have
        // been passed to the Framework, which can handle clean-up on its end. We do not want to
        // delete |this| because the object is (largely) not WindowAndroid dependent.
        mNodeInfoCache.clear();
        Context newContext = windowAndroid != null ? windowAndroid.getContext().get() : null;
        mContext = newContext != null ? newContext : ContextUtils.getApplicationContext();

        TraceEvent.end("WebContentsAccessibilityImpl.onWindowAndroidChanged");
    }

    @Override
    public void onViewFocusChanged(boolean gainFocus, boolean hideKeyboardOnBlur) {
        if (!isNativeInitialized()) {
            return;
        }
        if (!ContentFeatureMap.isEnabled(
                ContentFeatures.ACCESSIBILITY_SYNC_FOCUS_ON_VIEW_FOCUS_GAIN)) {
            return;
        }
        if (!gainFocus || sSuppressLoadCompleteEventForTesting) {
            return;
        }
        if (mShouldFocusOnPageLoad) {
            return;
        }

        int focusedId = WebContentsAccessibilityImplJni.get().getFocus(mNativeObj);
        if (focusedId == View.NO_ID || focusedId == 0) return;

        if (mAccessibilityFocusId == View.NO_ID) {
            // TODO(crbug.com/520514823): Remove this workaround once TalkBack
            // automatically syncs accessibility focus to system focus on WebView focus gain.
            moveAccessibilityFocusToId(focusedId);
        }
    }

    @Override
    public void onUpdateContainerView(@Nullable ViewGroup view) {
        updateContainerViewInternal(view);
    }

    private void updateContainerViewInternal(@Nullable ViewGroup view) {
        // When the ContainerView is updated, we must update the |mView| variable and remove all
        // previous references to it. We clear the AccessibilityEventDispatcher queue, which may
        // have posted Runnable(s) to the old view. We also clear the AccessibilityNodeInfo cache
        // since some objects may still be referencing the old view as their parent or source. We
        // do not want to delete |this| because the object is (largely) not ContainerView dependent.
        mEventDispatcher.clearQueue();
        mNodeInfoCache.clear();
        assumeNonNull(view);
        mView = view;
    }

    @Override
    public void destroy() {
        TraceEvent.begin("WebContentsAccessibilityImpl.destroy");
        mNodeInfoCache.clear();
        mEventDispatcher.clearQueue();
        mAutoDisableAccessibilityHandler.cancelDisableTimer();
        maybeUnregisterReceiver();
        WebContents webContents = mDelegate.getWebContents();
        if (webContents == null) {
            deleteEarly();
        } else {
            if (mWebContentsObserver != null) mWebContentsObserver.observe(null);
            // If the WebContents is destroyed user data will already be cleared so don't worry
            // about clearing it from either of these locations.
            if (!webContents.isDestroyed()) {
                WindowEventObserverManager.from(webContents).removeObserver(this);
                webContents.removeUserData(WebContentsAccessibilityImpl.class);
            }
            assumeNonNull(webContents.getViewAndroidDelegate()).removeObserver(this);
        }
        TraceEvent.end("WebContentsAccessibilityImpl.destroy");
    }

    protected void deleteEarly() {
        if (mNativeObj != 0) {
            TraceEvent.begin("WebContentsAccessibilityImpl.deleteEarly");
            WebContentsAccessibilityImplJni.get().deleteEarly(mNativeObj);
            assert mNativeObj == 0;
            TraceEvent.end("WebContentsAccessibilityImpl.deleteEarly");
        }
    }

    /** Updates the browser-level AXMode based on running applications. */
    private void updateBrowserAXMode() {
        WebContentsAccessibilityImplJni.get()
                .setBrowserAXMode(
                        mNativeObj,
                        AccessibilityState.isKnownScreenReaderEnabled(),
                        AccessibilityState.isComplexUserInteractionServiceEnabled(),
                        AccessibilityState.isOnlyPasswordManagersEnabled(),
                        AccessibilityState.getNumberOfRunningServices() == 1,
                        AccessibilityState.isAnyAccessibilityServiceEnabled(),
                        mIsAutoDisableAccessibilityCandidate);
    }

    private void refreshNativeState() {
        try (TraceEvent te = TraceEvent.scoped("WebContentsAccessibilityImpl.refreshNativeState")) {
            if (!isNativeInitialized()) return;

            // Do not update the browser AXMode while auto-disabled; it will be restored when
            // getAccessibilityNodeProviderCompat() re-enables renderer accessibility.
            if (!mIsCurrentlyAutoDisabled) {
                updateBrowserAXMode();
            }

            // Update the state of enabling/disabling the image descriptions feature. To enable the
            // feature, this instance must be a candidate and a screen reader must be enabled.
            WebContentsAccessibilityImplJni.get()
                    .setAllowImageDescriptions(
                            mNativeObj,
                            mIsImageDescriptionsCandidate
                                    && AccessibilityState.isKnownScreenReaderEnabled());

            // Update the list of events we dispatch to enabled services.
            mEventDispatcher.updateRelevantEventTypes(
                    AccessibilityState.relevantEventTypesForCurrentServices());

            // If we are disabling the cache for assistive technology users, clear the cache when
            // an AT is activated.
            if (!isNodeInfoCacheEnabled()) {
                mNodeInfoCache.clear();
            }

            // When no accessibility services are running, disable renderer accessibility and tear
            // down objects. If we have disabled then re-enabled the renderer accessibility multiple
            // times for this instance, return early and keep enabled to prevent further churn.
            if (mAutoDisableUsageCounter >= AUTO_DISABLE_SINGLE_INSTANCE_TOGGLE_LIMIT
                    || !mIsAutoDisableAccessibilityCandidate) {
                mAutoDisableAccessibilityHandler.cancelDisableTimer();
                return;
            }

            // The C++ and Java instances are not fully connected until the root manager has
            // been connected, which will happen asynchronously. Accessibility cannot be auto
            // disabled and re-enabled when there is no root manager. See note in
            // {@link web_contents_accessibility_helper.h}.
            if (!isRootManagerConnected()) return;

            // If accessibility was auto-disabled, then we do not want to restart a new timer.
            if (mIsCurrentlyAutoDisabled) return;

            if (!AccessibilityState.isAnyAccessibilityServiceEnabled()
                    && !isForceRendererAccessibilityEnabled()) {
                mAutoDisableAccessibilityHandler.cancelDisableTimer();
                mAutoDisableAccessibilityHandler.startDisableTimer(
                        NO_ACCESSIBILITY_SERVICES_ENABLED_DELAY_MS);
            } else {
                mAutoDisableAccessibilityHandler.cancelDisableTimer();
            }
        }
    }

    // AccessibilityNodeProvider

    @Override
    public @Nullable AccessibilityNodeProvider getAccessibilityNodeProvider() {
        // The |WebContentsAccessibilityImpl| class will rely on the Compat library, but we will
        // not require other parts of Chrome to do the same for simplicity, so unwrap the
        // |AccessibilityNodeProvider| object before returning.
        AccessibilityNodeProviderCompat anpc = getAccessibilityNodeProviderCompat();
        if (anpc == null) return null;

        return (AccessibilityNodeProvider) anpc.getProvider();
    }

    /**
     * Allows clients to get an |AccessibilityNodeProviderCompat| instance if they do not want
     * the unwrapped version that is available with getAccessibilityNodeProvider above.
     *
     * @return AccessibilityNodeProviderCompat (this)
     */
    public @Nullable AccessibilityNodeProviderCompat getAccessibilityNodeProviderCompat() {
        if (shouldPreventNativeEngineUse()) return null;

        // On auto-disable candidates, do not initialize or re-enable renderer accessibility when
        // neither an accessibility service, a password manager, nor --force-renderer-accessibility
        // is enabled (e.g. only UiAutomation is connected).
        //
        // Note: isOnlyPasswordManagersEnabled() must be called first because it populates
        // AccessibilityState's internal State via updateAccessibilityServices() when uninitialized,
        // whereas isAnyAccessibilityServiceEnabled() falls back to AccessibilityManager#isEnabled()
        // (which is true when UiAutomation is connected) if State has not been populated yet.
        if (mIsAutoDisableAccessibilityCandidate
                && !AccessibilityState.isOnlyPasswordManagersEnabled()
                && !AccessibilityState.isAnyAccessibilityServiceEnabled()
                && !isForceRendererAccessibilityEnabled()) {
            return null;
        }

        // If the Auto-Disable feature is on, and accessibility has been disabled, when the
        // Android Framework calls this method, it is a signal to re-enable renderer accessibility.
        // This must be done before we try to verify/reconnect the root manager, since doing so
        // requires a reference to the webContents.
        if (mIsCurrentlyAutoDisabled) {
            TraceEvent.begin("WebContentsAccessibilityImpl.reEnableRendererAccessibility");
            mHistogramRecorder.onReEnableCalled(mAutoDisableUsageCounter == 0);
            WebContentsAccessibilityImplJni.get()
                    .reEnableRendererAccessibility(mNativeObj, mDelegate.getWebContents());
            mIsCurrentlyAutoDisabled = false;
            mAutoDisableUsageCounter++;
            // Per the native contract, re-enable must be followed by SetBrowserAXMode.
            updateBrowserAXMode();
            TraceEvent.end("WebContentsAccessibilityImpl.reEnableRendererAccessibility");
        }

        if (!isNativeInitialized()) {
            assert mDelegate.getWebContents() != null
                    : "WebContentsAccessibility with no webContents should not be initialized, or"
                            + " it should be initialized during constructor with an AXTreeUpdate.";

            mNativeObj = WebContentsAccessibilityImplJni.get().init(mDelegate.getWebContents());
            sNativeHelperMap.put(mNativeObj, new WeakReference<>(this));
            onNativeInit();
        }

        if (!isRootManagerConnected()) {
            WebContentsAccessibilityImplJni.get().connectInstanceToRootManager(mNativeObj);
            return null;
        }

        return this;
    }

    private static boolean isForceRendererAccessibilityEnabled() {
        CommandLine commandLine = CommandLine.getInstance();
        return commandLine.hasSwitch(AccessibilitySwitches.FORCE_RENDERER_ACCESSIBILITY)
                && !commandLine.hasSwitch(AccessibilitySwitches.DISABLE_RENDERER_ACCESSIBILITY);
    }

    protected void initializeNativeWithAXTreeUpdate(JniPtr<NativeAXTreeUpdate> nativeAxTree) {
        assert !isNativeInitialized();

        mNativeObj = WebContentsAccessibilityImplJni.get().initWithAXTree(nativeAxTree);
        sNativeHelperMap.put(mNativeObj, new WeakReference<>(this));
        onNativeInit();
    }

    @CalledByNative
    private AccessibilityNodeInfoBuilder getAccessibilityNodeInfoBuilder() {
        return mAccessibilityNodeInfoBuilder;
    }

    @CalledByNative
    private @Nullable FakeAndroidCache getFakeAndroidCache() {
        return mFakeAndroidCache;
    }

    @CalledByNative
    public @JniType("std::u16string") String generateAccessibilityNodeInfoString(
            int virtualViewId) {
        // If accessibility isn't enabled, all the AccessibilityNodeInfoCompat objects will be null,
        // so temporarily set the |mAccessibilityEnabledOverride| flag to true, then disable it.
        mAccessibilityEnabledOverride = true;
        String returnString =
                AccessibilityNodeInfoUtils.toString(
                        this, createAccessibilityNodeInfo(virtualViewId), true);
        mAccessibilityEnabledOverride = false;
        return returnString;
    }

    @CalledByNative
    public void updateMaxNodesInCache() {
        mHistogramRecorder.updateMaxNodesInCache(mNodeInfoCache.size());
    }

    /** Clears the entire `AccessibilityNodeInfoCompat` cache. */
    public void clearNodeInfoCache() {
        mNodeInfoCache.clear();
    }

    @CalledByNative
    public void clearNodeInfoCacheForGivenId(int virtualViewId) {
        // Recycle and remove the element in our cache for this |virtualViewId|.
        AccessibilityNodeInfoCompat nodeInfo = mNodeInfoCache.get(virtualViewId);
        if (nodeInfo != null) {
            nodeInfo.recycle();
            mNodeInfoCache.remove(virtualViewId);
        }
        // Remove this node from requested image data nodes in case data changed with update.
        mImageDataRequestedNodes.remove(virtualViewId);
    }

    /** Returns whether the `AccessibilityNodeInfoCompat` cache is enabled. */
    public boolean isNodeInfoCacheEnabled() {
        return !ContentFeatureList.sAccessibilityDeprecateJavaNodeCacheDisableCache.getValue()
                || !AccessibilityState.isAccessibilityToolPresent();
    }

    /**
     * Builds a fresh node for comparison with a cached node.
     *
     * <p>Note: This is a temporary method to validate the accessibility node cache.
     *
     * @param virtualViewId The virtual view id of the node to build.
     * @return The fresh node or null if the node is not valid.
     */
    public @Nullable AccessibilityNodeInfoCompat buildFreshAccessibilityNodeInfo(
            int virtualViewId) {
        if (!isAccessibilityEnabled()
                || !isFrameInfoInitialized()
                || !WebContentsAccessibilityImplJni.get().isNodeValid(mNativeObj, virtualViewId)) {
            return null;
        }
        final AccessibilityNodeInfoCompat info = AccessibilityNodeInfoCompat.obtain(mView);
        info.setPackageName(mContext.getPackageName());
        info.setSource(mView, virtualViewId);

        if (virtualViewId == mCurrentRootId) {
            info.setParent(mView);
        }

        if (WebContentsAccessibilityImplJni.get()
                .populateAccessibilityNodeInfo(mNativeObj, info, virtualViewId)) {
            return info;
        } else {
            info.recycle();
            return null;
        }
    }

    /**
     * Deep equality check of two {@link AccessibilityNodeInfoCompat} nodes.
     *
     * <p>Requires API level 33 (Tiramisu) for deprecation of {@link
     * AccessibilityNodeInfo#recycle()}, prior to which the serialization used by this check was
     * destructive.
     *
     * @return true if both are null or both are non-null and have all fields equal.
     */
    @RequiresApi(Build.VERSION_CODES.TIRAMISU)
    private boolean nodesAreEqual(
            @Nullable AccessibilityNodeInfoCompat a, @Nullable AccessibilityNodeInfoCompat b) {
        if (a == null && b == null) return true;
        if (a == null || b == null) return false;

        // Checks only ANICompat fields not stored in ANI or Extras bundle
        if (!a.equals(b)) return false;

        // Parcel serialization gets all fields, including IDs for parent, child, labeled-by, and
        // traversal before & after nodes which would otherwise only be accessible on sealed nodes
        // and which create unnecessary AccessibilityNodeInfoCompat objects in their public
        // accessors. In particular, the Extras bundle where ANICompat stores fields not in the base
        // ANI object is also serialized by ANI.writeToParcel(), and the relevant fields of the
        // wrapper types AccessibilityActionCompat, CollectionInfoCompat, CollectionItemInfoCompat,
        // RangeInfoCompat, and TouchDelegateInfoCompat are also serialized.
        //
        // Though the AccessibilityNodeInfo parcel format is not guaranteed to be stable, it should
        // be consistently-ordered within a single run of the same build of Chrome (some fields are
        // ArrayMaps of objects, but ArrayMap is sorted by hash code, and hash codes of equal
        // objects should be equal in the same program run).
        Parcel aParcel = Parcel.obtain();
        Parcel bParcel = Parcel.obtain();
        try {
            a.unwrap().writeToParcel(aParcel, 0);
            b.unwrap().writeToParcel(bParcel, 0);
            return Arrays.equals(aParcel.marshall(), bParcel.marshall());
        } finally {
            bParcel.recycle();
            aParcel.recycle();
        }
    }

    // TODO(crbug.com/485227837): Remove experiment's methods
    public int getCurrentRootIdForExperiment() {
        return mCurrentRootId;
    }

    @Override
    public @Nullable AccessibilityNodeInfoCompat createAccessibilityNodeInfo(int virtualViewId) {
        if (!isAccessibilityEnabled()) {
            return null;
        }

        mHistogramRecorder.beginAccessibilityNodeInfoConstruction();

        // This was previously behind a check `mCurrentRootId == View.NO_ID`, but this was causing
        // issues in navigation. The reason for the check was to reduce JNI calls per node created,
        // but caching this value Java-side may not be necessary.
        // TODO(mschillaci): Revisit the need for this member variable, see: crbug.com/396447488.
        mCurrentRootId = WebContentsAccessibilityImplJni.get().getRootId(mNativeObj);

        if (virtualViewId == View.NO_ID) {
            AccessibilityNodeInfoCompat rootNode = createNodeForHost(mCurrentRootId);
            if (mFakeAndroidCache != null) {
                mFakeAndroidCache.addNode(mCurrentRootId, rootNode);
            }
            return rootNode;
        }

        if (!isFrameInfoInitialized()) {
            mHistogramRecorder.endAccessibilityNodeInfoConstruction();
            return null;
        }

        // We need to create an |AccessibilityNodeInfoCompat| object for this |virtualViewId|. If we
        // have one in our cache, then communicate this so web_contents_accessibility_helper.cc
        // will update a fraction of the object and for the rest leverage what is already there.
        if (mNodeInfoCache.get(virtualViewId) != null) {
            AccessibilityNodeInfoCompat cachedNode =
                    AccessibilityNodeInfoCompat.obtain(mNodeInfoCache.get(virtualViewId));

            // Always update the source node id to prevent potential infinite loop in framework.
            cachedNode.setSource(mView, virtualViewId);

            if (WebContentsAccessibilityImplJni.get()
                    .updateCachedAccessibilityNodeInfo(mNativeObj, cachedNode, virtualViewId)) {
                // After successfully re-populating this cached node, update the accessibility
                // focus since this would not be included in the update call, and set the
                // available actions accordingly, then return result.
                cachedNode.setAccessibilityFocused(mAccessibilityFocusId == virtualViewId);

                if (mAccessibilityFocusId == virtualViewId) {
                    cachedNode.addAction(ACTION_CLEAR_ACCESSIBILITY_FOCUS);
                    cachedNode.removeAction(ACTION_ACCESSIBILITY_FOCUS);
                } else {
                    cachedNode.removeAction(ACTION_CLEAR_ACCESSIBILITY_FOCUS);
                    cachedNode.addAction(ACTION_ACCESSIBILITY_FOCUS);
                }

                mHistogramRecorder.incrementNodeWasReturnedFromCache();
                mHistogramRecorder.endAccessibilityNodeInfoConstruction();

                // Check cache freshness by drawing from C++ (Finch experiment).
                if (ContentFeatureList.enabledAccessibilityCheckJavaNodeCacheFreshness()) {
                    final AccessibilityNodeInfoCompat freshNode =
                            buildFreshAccessibilityNodeInfo(virtualViewId);
                    if (freshNode != null && nodesAreEqual(cachedNode, freshNode)) {
                        mHistogramRecorder.incrementNodeWasFreshInCache();
                    } // If node is still in the cache when it's not in C++, treat as stale
                }
                if (mFakeAndroidCache != null) {
                    mFakeAndroidCache.addNode(virtualViewId, cachedNode);
                }
                return cachedNode;
            } else {
                // If the node is no longer valid, wipe it from the cache and return null
                AccessibilityNodeInfoCompat nodeInfo = mNodeInfoCache.get(virtualViewId);
                assumeNonNull(nodeInfo).recycle();
                mNodeInfoCache.remove(virtualViewId);
                mHistogramRecorder.endAccessibilityNodeInfoConstruction();
                return null;
            }

        } else {
            // If we have no copy of this node in our cache, build a new one from scratch.
            final AccessibilityNodeInfoCompat info = AccessibilityNodeInfoCompat.obtain(mView);
            info.setPackageName(mContext.getPackageName());
            info.setSource(mView, virtualViewId);

            if (virtualViewId == mCurrentRootId) {
                info.setParent(mView);
            }

            if (WebContentsAccessibilityImplJni.get()
                    .populateAccessibilityNodeInfo(mNativeObj, info, virtualViewId)) {
                // After successfully populating this node, add it to our cache then return.
                // Cache is only disabled when accessibility tools are present, to preserve
                // performance for the less correctness-oriented general user population.
                if (isNodeInfoCacheEnabled()) {
                    mNodeInfoCache.put(virtualViewId, AccessibilityNodeInfoCompat.obtain(info));
                }
                mHistogramRecorder.incrementNodeWasCreatedFromScratch();
                mHistogramRecorder.endAccessibilityNodeInfoConstruction();
                if (mFakeAndroidCache != null) {
                    mFakeAndroidCache.addNode(virtualViewId, info);
                }
                return info;
            } else {
                info.recycle();
                mHistogramRecorder.endAccessibilityNodeInfoConstruction();
                return null;
            }
        }
    }

    @Override
    public List<AccessibilityNodeInfoCompat> findAccessibilityNodeInfosByText(
            String text, int virtualViewId) {
        return new ArrayList<AccessibilityNodeInfoCompat>();
    }

    private static boolean isValidMovementGranularity(int granularity) {
        switch (granularity) {
            case MOVEMENT_GRANULARITY_CHARACTER:
            case MOVEMENT_GRANULARITY_WORD:
            case MOVEMENT_GRANULARITY_LINE:
            case MOVEMENT_GRANULARITY_PARAGRAPH:
                return true;
        }
        return false;
    }

    // BrowserAccessibilityStateListener

    @Override
    public void onAccessibilityStateChanged(
            AccessibilityState.State oldAccessibilityState,
            AccessibilityState.State newAccessibilityState) {
        refreshNativeState();
    }

    // WebContentsAccessibility

    @Override
    public void setObscuredByAnotherView(boolean isObscured) {
        assert mIsObscuredByAnotherView == null || isObscured != mIsObscuredByAnotherView
                : "Two clients are both trying to obscure web contents accessibility. These are "
                        + "duplicate requests, or prone to error.";
        boolean wasObscured = Boolean.TRUE.equals(mIsObscuredByAnotherView);
        mIsObscuredByAnotherView = isObscured;
        if (isObscured) {
            mAccessibilityFocusId = View.NO_ID;
        }
        sendWindowContentChangedEvent(View.NO_ID, /* setSubtreeChanged= */ true);

        if (wasObscured && !isObscured) {
            restoreAccessibilityFocusOnUnobscured();
        }
    }

    private void restoreAccessibilityFocusOnUnobscured() {
        if (mView == null) return;
        mView.post(
                () -> {
                    if (!isAccessibilityEnabled()) return;
                    if (shouldPreventNativeEngineUse()) return;
                    if (mAccessibilityFocusId == View.NO_ID
                            && mLastAccessibilityFocusId != View.NO_ID
                            && WebContentsAccessibilityImplJni.get()
                                    .isNodeValid(mNativeObj, mLastAccessibilityFocusId)) {
                        if (ContentFeatureList.sAccessibilityDeprecateJavaNodeCacheOptimizeScroll
                                .getValue()) {
                            scrollToMakeNodeVisible(mLastAccessibilityFocusId);
                            moveAccessibilityFocusToId(mLastAccessibilityFocusId);
                        } else {
                            moveAccessibilityFocusToId(mLastAccessibilityFocusId);
                            scrollToMakeNodeVisible(mLastAccessibilityFocusId);
                        }
                    }
                });
    }

    @Override
    public void setOccludingRect(@Nullable Rect rect, int viewId) {
        if (rect != null) {
            mOccludingRects.put(viewId, rect);
        } else {
            mOccludingRects.remove(viewId);
        }
        sendWindowContentChangedEvent(View.NO_ID, /* setSubtreeChanged= */ true);
    }

    private boolean shouldPreventNativeEngineUse() {
        return (mIsObscuredByAnotherView != null && mIsObscuredByAnotherView)
                || (isNativeInitialized()
                        && !WebContentsAccessibilityImplJni.get()
                                .isAXModeChangeAllowed(mNativeObj));
    }

    @Override
    public void setShouldFocusOnPageLoad(boolean on) {
        mShouldFocusOnPageLoad = on;
    }

    @Override
    public void setIsImageDescriptionsCandidate(boolean isImageDescriptionsCandidate) {
        mIsImageDescriptionsCandidate = isImageDescriptionsCandidate;
    }

    @Override
    public void setIsAutoDisableAccessibilityCandidate(
            boolean isAutoDisableAccessibilityCandidate) {
        mIsAutoDisableAccessibilityCandidate = isAutoDisableAccessibilityCandidate;
    }

    @Override
    public void onProvideVirtualStructure(
            final ViewStructure structure, final boolean ignoreScrollOffset) {
        // Do not collect accessibility tree in incognito mode
        if (mDelegate.isIncognito()) {
            structure.setChildCount(0);
            return;
        }
        structure.setChildCount(1);
        final ViewStructure viewRoot = structure.asyncNewChild(0);
        viewRoot.setClassName("");
        viewRoot.setHint(mProductVersion);

        WebContents webContents = mDelegate.getWebContents();
        if (webContents != null && !webContents.isDestroyed()) {
            Bundle extras = viewRoot.getExtras();
            extras.putCharSequence(EXTRAS_KEY_URL, webContents.getVisibleUrl().getSpec());
        }

        mHasFinishedLatestAccessibilitySnapshot = false;
        mDelegate.requestAccessibilitySnapshot(viewRoot, () -> onSnapshotDoneCallback(viewRoot));
    }

    private void onSnapshotDoneCallback(ViewStructure viewRoot) {
        viewRoot.asyncCommit();
        mHasFinishedLatestAccessibilitySnapshot = true;
    }

    @Override
    public boolean performAction(int virtualViewId, int action, @Nullable Bundle arguments) {
        // We don't support any actions on the host view or nodes
        // that are not (any longer) in the tree.
        if (!isAccessibilityEnabled()
                || shouldPreventNativeEngineUse()
                || virtualViewId == View.NO_ID) {
            return false;
        }

        // Handle hiding tooltips before `isNodeValid()` so an active tooltip can still be hidden
        // when the node is ignored or removed from the tree.
        if (action == ACTION_HIDE_TOOLTIP.getId()) {
            boolean handled =
                    WebContentsAccessibilityImplJni.get().hideTooltip(mNativeObj, virtualViewId);
            if (handled && mTracker != null) mTracker.addAction(action, arguments);
            return handled;
        }

        if (!WebContentsAccessibilityImplJni.get().isNodeValid(mNativeObj, virtualViewId)) {
            return false;
        }

        if (mTracker != null) mTracker.addAction(action, arguments);

        // Constant expressions are required for switches. To avoid duplicating aspects of the
        // framework, or adding an enum or IntDef to the codebase, we opt for an if/else-if
        // approach. The benefits of using the Compat library makes up for the messier code.
        if (action == ACTION_ACCESSIBILITY_FOCUS.getId()) {
            if (!moveAccessibilityFocusToId(virtualViewId)) return true;
            initializeMovementAtGranularityOnSetAccessibilityFocus();
            if (!mIsHovering) {
                scrollToMakeNodeVisible(mAccessibilityFocusId);
            } else {
                mPendingScrollToMakeNodeVisible = true;
            }
            return true;
        } else if (action == ACTION_CLEAR_ACCESSIBILITY_FOCUS.getId()) {
            // ALWAYS respond with TYPE_VIEW_ACCESSIBILITY_FOCUS_CLEARED whether we thought
            // it had focus or not, so that the Android framework cache is correct.
            sendAccessibilityEvent(
                    virtualViewId, AccessibilityEvent.TYPE_VIEW_ACCESSIBILITY_FOCUS_CLEARED);
            if (mAccessibilityFocusId == virtualViewId) {
                WebContentsAccessibilityImplJni.get()
                        .moveAccessibilityFocus(mNativeObj, mAccessibilityFocusId, View.NO_ID);
                mAccessibilityFocusId = View.NO_ID;
            }
            if (mLastHoverId == virtualViewId) {
                sendAccessibilityEvent(mLastHoverId, AccessibilityEvent.TYPE_VIEW_HOVER_EXIT);
                mLastHoverId = View.NO_ID;
            }
            return true;
        } else if (action == ACTION_CLICK.getId()) {
            if (!mView.hasFocus()) mView.requestFocus();
            return performClick(virtualViewId);
        } else if (action == ACTION_FOCUS.getId()) {
            if (!mView.hasFocus()) mView.requestFocus();
            return WebContentsAccessibilityImplJni.get().focus(mNativeObj, virtualViewId);
        } else if (action == ACTION_CLEAR_FOCUS.getId()) {
            if (ContentFeatureMap.isEnabled(ContentFeatureList.ACCESSIBILITY_SEQUENTIAL_FOCUS)
                    && mAccessibilityFocusId != View.NO_ID) {
                mPendingSetSequentialFocus = true;
                return WebContentsAccessibilityImplJni.get()
                        .setSequentialFocusStartingPoint(mNativeObj, mAccessibilityFocusId);
            } else {
                return WebContentsAccessibilityImplJni.get().blur(mNativeObj);
            }
        } else if (action == ACTION_NEXT_HTML_ELEMENT.getId()) {
            if (arguments == null) return false;
            String elementType = arguments.getString(ACTION_ARGUMENT_HTML_ELEMENT_STRING);
            if (elementType == null) return false;
            elementType = elementType.toUpperCase(Locale.US);
            return jumpToElementType(
                    virtualViewId,
                    elementType,
                    /* forwards= */ true,
                    /* canWrap= */ false,
                    /* setSequentialFocus= */ true);
        } else if (action == ACTION_PREVIOUS_HTML_ELEMENT.getId()) {
            if (arguments == null) return false;
            String elementType = arguments.getString(ACTION_ARGUMENT_HTML_ELEMENT_STRING);
            if (elementType == null) return false;
            elementType = elementType.toUpperCase(Locale.US);
            return jumpToElementType(
                    virtualViewId,
                    elementType,
                    /* forwards= */ false,
                    /* canWrap= */ virtualViewId == mCurrentRootId,
                    /* setSequentialFocus= */ true);
        } else if (action == ACTION_SET_TEXT.getId()) {
            if (!WebContentsAccessibilityImplJni.get().isEditableText(mNativeObj, virtualViewId)) {
                return false;
            }
            if (arguments == null) return false;
            CharSequence bundleText =
                    arguments.getCharSequence(ACTION_ARGUMENT_SET_TEXT_CHARSEQUENCE);
            if (bundleText == null) return false;
            String newText = bundleText.toString();
            if (!WebContentsAccessibilityImplJni.get()
                    .setTextFieldValue(mNativeObj, virtualViewId, newText)) {
                return false;
            }
            // Match Android framework and set the cursor to the end of the text field.
            return WebContentsAccessibilityImplJni.get()
                    .setSelection(mNativeObj, virtualViewId, newText.length(), newText.length());
        } else if (action == ACTION_SET_SELECTION.getId()) {
            if (!WebContentsAccessibilityImplJni.get().isEditableText(mNativeObj, virtualViewId)) {
                return false;
            }
            int selectionStart = 0;
            int selectionEnd = 0;
            if (arguments != null) {
                selectionStart = arguments.getInt(ACTION_ARGUMENT_SELECTION_START_INT);
                selectionEnd = arguments.getInt(ACTION_ARGUMENT_SELECTION_END_INT);
            }
            return WebContentsAccessibilityImplJni.get()
                    .setSelection(mNativeObj, virtualViewId, selectionStart, selectionEnd);
        } else if (action == ACTION_NEXT_AT_MOVEMENT_GRANULARITY.getId()) {
            if (arguments == null) return false;
            int granularity = arguments.getInt(ACTION_ARGUMENT_MOVEMENT_GRANULARITY_INT);
            boolean extend = arguments.getBoolean(ACTION_ARGUMENT_EXTEND_SELECTION_BOOLEAN);
            if (!isValidMovementGranularity(granularity)) {
                return false;
                // ATs view paragraphs as a granularity rather than an element type to jump between.
                // As a stopgap until we implement an actual paragraph granularity, we can send
                // these movements to jumpToElementType instead to allow AT users to at least
                // navigate backward and forward by paragraph
                // TODO(jacklynch): Implement paragraph granularity and remove this block
            } else if (granularity == MOVEMENT_GRANULARITY_PARAGRAPH) {
                return jumpToElementType(
                        virtualViewId,
                        PARAGRAPH_ELEMENT_TYPE,
                        /* forwards= */ true,
                        /* canWrap= */ false,
                        /* setSequentialFocus= */ false);
            }
            return moveAtGranularity(granularity, extend, virtualViewId, /* forwards= */ true);
        } else if (action == ACTION_PREVIOUS_AT_MOVEMENT_GRANULARITY.getId()) {
            if (arguments == null) return false;
            int granularity = arguments.getInt(ACTION_ARGUMENT_MOVEMENT_GRANULARITY_INT);
            boolean extend = arguments.getBoolean(ACTION_ARGUMENT_EXTEND_SELECTION_BOOLEAN);
            if (!isValidMovementGranularity(granularity)) {
                return false;
                // ATs view paragraphs as a granularity rather than an element type to jump between.
                // As a stopgap until we implement an actual paragraph granularity, we can send
                // these movements to jumpToElementType instead to allow AT users to at least
                // navigate backward and forward by paragraph
                // TODO(jacklynch): Implement paragraph granularity and remove this block
            } else if (granularity == MOVEMENT_GRANULARITY_PARAGRAPH) {
                return jumpToElementType(
                        virtualViewId,
                        PARAGRAPH_ELEMENT_TYPE,
                        /* forwards= */ false,
                        /* canWrap= */ virtualViewId == mCurrentRootId,
                        /* setSequentialFocus= */ false);
            }
            return moveAtGranularity(granularity, extend, virtualViewId, /* forwards= */ false);
        } else if (action == ACTION_SCROLL_FORWARD.getId()) {
            return scrollForward(virtualViewId);
        } else if (action == ACTION_SCROLL_BACKWARD.getId()) {
            return scrollBackward(virtualViewId);
        } else if (action == ACTION_CUT.getId()
                || action == ACTION_COPY.getId()
                || action == ACTION_PASTE.getId()) {
            return performEditAction(action, virtualViewId);
        } else if (action == ACTION_EXPAND.getId()) {
            return WebContentsAccessibilityImplJni.get().expand(mNativeObj, virtualViewId);
        } else if (action == ACTION_COLLAPSE.getId()) {
            return WebContentsAccessibilityImplJni.get().collapse(mNativeObj, virtualViewId);
        } else if (action == ACTION_SHOW_ON_SCREEN.getId()) {
            return scrollToMakeNodeVisible(virtualViewId);
        } else if (action == ACTION_CONTEXT_CLICK.getId() || action == ACTION_LONG_CLICK.getId()) {
            return WebContentsAccessibilityImplJni.get().showContextMenu(mNativeObj, virtualViewId);
        } else if (action == ACTION_SCROLL_UP.getId() || action == ACTION_PAGE_UP.getId()) {
            return WebContentsAccessibilityImplJni.get()
                    .scroll(
                            mNativeObj,
                            virtualViewId,
                            ScrollDirection.UP,
                            action == ACTION_PAGE_UP.getId());
        } else if (action == ACTION_SCROLL_DOWN.getId() || action == ACTION_PAGE_DOWN.getId()) {
            return WebContentsAccessibilityImplJni.get()
                    .scroll(
                            mNativeObj,
                            virtualViewId,
                            ScrollDirection.DOWN,
                            action == ACTION_PAGE_DOWN.getId());
        } else if (action == ACTION_SCROLL_LEFT.getId() || action == ACTION_PAGE_LEFT.getId()) {
            return WebContentsAccessibilityImplJni.get()
                    .scroll(
                            mNativeObj,
                            virtualViewId,
                            ScrollDirection.LEFT,
                            action == ACTION_PAGE_LEFT.getId());
        } else if (action == ACTION_SCROLL_RIGHT.getId() || action == ACTION_PAGE_RIGHT.getId()) {
            return WebContentsAccessibilityImplJni.get()
                    .scroll(
                            mNativeObj,
                            virtualViewId,
                            ScrollDirection.RIGHT,
                            action == ACTION_PAGE_RIGHT.getId());
        } else if (action == ACTION_SET_PROGRESS.getId()) {
            if (arguments == null) return false;
            if (!arguments.containsKey(ACTION_ARGUMENT_PROGRESS_VALUE)) return false;
            return WebContentsAccessibilityImplJni.get()
                    .setRangeValue(
                            mNativeObj,
                            virtualViewId,
                            arguments.getFloat(ACTION_ARGUMENT_PROGRESS_VALUE));
        } else if (action == ACTION_IME_ENTER.getId()) {
            WebContents webContents = mDelegate.getWebContents();
            if (webContents != null) {
                ImeAdapterImpl adapter = ImeAdapterImpl.fromWebContents(webContents);
                if (adapter != null && adapter.isValid()) {
                    if (WebContentsAccessibilityImplJni.get()
                            .performEditAction(mNativeObj, virtualViewId, Action.IME_ENTER)) {
                        return true;
                    }
                    // We send an unspecified action to ensure Enter key is hit
                    return adapter.performEditorAction(EditorInfo.IME_ACTION_UNSPECIFIED);
                }
            }
            return false;
        } else if (action == ACTION_SET_EXTENDED_SELECTION.getId()) {
            if (Build.VERSION.SDK_INT < Build.VERSION_CODES.CINNAMON_BUN) {
                return false;
            }
            if (arguments == null) {
                // Per API specification, clear selection if no argument is provided.
                return WebContentsAccessibilityImplJni.get()
                        .clearExtendedSelection(mNativeObj, virtualViewId);
            }

            // Since `delegate.isActionSetExtendedSelectionSupported()` is true, extended
            // selection should be readable and hence a null value for start node means
            // that `node.getSelection()` has returned null.
            Selection selection =
                    arguments.getParcelable(
                            AccessibilityNodeInfo.ACTION_ARGUMENT_SELECTION_PARCELABLE,
                            Selection.class);
            if (selection == null) {
                return WebContentsAccessibilityImplJni.get()
                        .clearExtendedSelection(mNativeObj, virtualViewId);
            }

            // Get the offset type for the start and end of the selection.
            int startOffsetType =
                    arguments.getInt(EXTRA_SELECTION_START_OFFSET_TYPE, OFFSET_TYPE_TEXT);
            int endOffsetType =
                    arguments.getInt(EXTRA_SELECTION_END_OFFSET_TYPE, OFFSET_TYPE_TEXT);

            var selectionStart = selection.getStart();
            var selectionEnd = selection.getEnd();
            return WebContentsAccessibilityImplJni.get()
                    .setExtendedSelection(
                            mNativeObj,
                            virtualViewId,
                            /* startNodeId= */ selectionStart.getVirtualDescendantId(),
                            /* startNodeOffset= */ selectionStart.getOffset(),
                            /* startOffsetType= */ startOffsetType,
                            /* endNodeId= */ selectionEnd.getVirtualDescendantId(),
                            /* endNodeOffset= */ selectionEnd.getOffset(),
                            /* endOffsetType= */ endOffsetType);
        } else if (action == ACTION_SHOW_TOOLTIP.getId()) {
            return WebContentsAccessibilityImplJni.get().showTooltip(mNativeObj, virtualViewId);
        } else {
            // This should never be hit, so do the equivalent of NOTREACHED;
            assert false : "AccessibilityNodeProvider called performAction with unexpected action.";

            return false;
        }
    }

    private boolean performEditAction(int action, int virtualViewId) {
        WebContentsImpl webContents = (WebContentsImpl) mDelegate.getWebContents();
        if (webContents == null) return false;
        int axAction;
        if (action == ACTION_CUT.getId()) {
            axAction = Action.CUT;
        } else if (action == ACTION_COPY.getId()) {
            axAction = Action.COPY;
        } else {
            axAction = Action.PASTE;
        }
        if (WebContentsAccessibilityImplJni.get()
                .performEditAction(mNativeObj, virtualViewId, axAction)) {
            return true;
        }
        if (action == ACTION_CUT.getId()) {
            webContents.cut();
        } else if (action == ACTION_COPY.getId()) {
            webContents.copy();
        } else {
            webContents.paste();
        }
        return true;
    }

    @Override
    public void onAutofillPopupDisplayed(View autofillPopupView) {
        if (isAccessibilityEnabled()) {
            mAutofillPopupView = autofillPopupView;
            WebContentsAccessibilityImplJni.get().onAutofillPopupDisplayed(mNativeObj);
        }
    }

    @Override
    public void onAutofillPopupDismissed() {
        if (isAccessibilityEnabled()) {
            WebContentsAccessibilityImplJni.get().onAutofillPopupDismissed(mNativeObj);
            mAutofillPopupView = null;
        }
    }

    @Override
    public void onAutofillPopupAccessibilityFocusCleared() {
        if (isAccessibilityEnabled()) {
            int id =
                    WebContentsAccessibilityImplJni.get()
                            .getIdForElementAfterElementHostingAutofillPopup(mNativeObj);
            if (id == 0) return;
            if (ContentFeatureList.sAccessibilityDeprecateJavaNodeCacheOptimizeScroll.getValue()) {
                scrollToMakeNodeVisible(id);
                moveAccessibilityFocusToId(id);
            } else {
                moveAccessibilityFocusToId(id);
                scrollToMakeNodeVisible(id);
            }
        }
    }

    // Returns true if the hover event is to be consumed by accessibility feature.
    @CalledByNative
    @VisibleForTesting
    boolean onHoverEvent(int action) {
        // Only handle hover events when accessibility is enabled and either:
        // - AccessibilityState has not registered system-settings observers (in order to avoid
        //   reading stale values from AccessibilityState such as when the
        //   WebViewObserveAccessibilityState feature is disabled on Android WebView; see
        //   https://crbug.com/576895008)
        // OR
        // - A currently active accessibility technology is interested in hover events AND touch
        //   exploration is enabled.
        if (!isAccessibilityEnabled()
                || (AccessibilityState.isInitialized()
                        && (!AccessibilityState.isTouchExplorationEnabled()
                                || !AccessibilityState.isEventTypeRelevant(
                                        AccessibilityEvent.TYPE_VIEW_HOVER_ENTER)))) {
            mIsHovering = false;
            return false;
        }

        if (action == MotionEvent.ACTION_HOVER_EXIT) {
            mIsHovering = false;
            return true;
        }

        mIsHovering = true;
        return true;
    }

    @Override
    public boolean onHoverEventNoRenderer(MotionEvent event) {
        if (!onHoverEvent(event.getAction())) return false;

        float x = event.getX() + mDelegate.getAccessibilityCoordinates().getScrollX();
        float y = event.getY() + mDelegate.getAccessibilityCoordinates().getScrollY();
        return WebContentsAccessibilityImplJni.get().onHoverEventNoRenderer(mNativeObj, x, y);
    }

    @Override
    public void resetFocus() {
        if (mNativeObj == 0) return;

        // Reset accessibility focus.
        WebContentsAccessibilityImplJni.get()
                .moveAccessibilityFocus(mNativeObj, mAccessibilityFocusId, View.NO_ID);
        mAccessibilityFocusId = View.NO_ID;

        sendAccessibilityEvent(mLastHoverId, AccessibilityEvent.TYPE_VIEW_HOVER_EXIT);
        mLastHoverId = View.NO_ID;
    }

    @Override
    public void restoreFocus() {
        if (isAccessibilityEnabled() && mLastAccessibilityFocusId != View.NO_ID) {
            if (ContentFeatureList.sAccessibilityDeprecateJavaNodeCacheOptimizeScroll.getValue()) {
                scrollToMakeNodeVisible(mLastAccessibilityFocusId);
                moveAccessibilityFocusToId(mLastAccessibilityFocusId);
            } else {
                moveAccessibilityFocusToId(mLastAccessibilityFocusId);
                scrollToMakeNodeVisible(mLastAccessibilityFocusId);
            }
        }
    }

    /**
     * Notify us when the frame info is initialized,
     * the first time, since until that point, we can't use AccessibilityCoordinates to transform
     * web coordinates to screen coordinates.
     */
    @CalledByNative
    private void notifyFrameInfoInitialized() {
        if (mNotifyFrameInfoInitializedCalled) return;

        mNotifyFrameInfoInitializedCalled = true;

        // Invalidate the container view, since the chrome accessibility tree is now
        // ready and listed as the child of the container view.
        sendWindowContentChangedEvent(View.NO_ID, /* setSubtreeChanged= */ true);

        // Also, notify the web contents possibly on load.
        handleInitialLoadComplete(mPendingLoadCompleteId);

        // (Re-) focus focused element, since we weren't able to create an
        // AccessibilityNodeInfoCompat for this element before.
        if (!mShouldFocusOnPageLoad) return;
        if (mAccessibilityFocusId != View.NO_ID) {
            moveAccessibilityFocusToId(mAccessibilityFocusId);
        }
    }

    private boolean jumpToElementType(
            int virtualViewId,
            String elementType,
            boolean forwards,
            boolean canWrap,
            boolean setSequentialFocus) {
        int id =
                WebContentsAccessibilityImplJni.get()
                        .findElementType(
                                mNativeObj,
                                virtualViewId,
                                elementType,
                                forwards,
                                canWrap,
                                elementType.isEmpty(),
                                AccessibilityState.isKnownScreenReaderEnabled(),
                                AccessibilityState.getNumberOfRunningServices() == 1);
        if (id == 0) return false;

        // The old, proactive focus setting logic. Only run if the new feature is disabled.
        if (setSequentialFocus
                && !ContentFeatureMap.isEnabled(
                        ContentFeatureList.ACCESSIBILITY_SEQUENTIAL_FOCUS)) {
            mPendingSetSequentialFocus = true;
            WebContentsAccessibilityImplJni.get().setSequentialFocusStartingPoint(mNativeObj, id);
        }

        if (ContentFeatureList.sAccessibilityDeprecateJavaNodeCacheOptimizeScroll.getValue()) {
            scrollToMakeNodeVisible(id);
            moveAccessibilityFocusToId(id);
        } else {
            moveAccessibilityFocusToId(id);
            scrollToMakeNodeVisible(mAccessibilityFocusId);
        }
        return true;
    }

    private void initializeGranularityAndSelection(int granularity, Boolean forwards) {
        mSelectionGranularity = granularity;

        // `mMovementAtGranularityIndex` is reset to UNDEFINED_SELECTION_INDEX when focus changes
        // and should be initialized before performing the first movement at granularity action
        // after that.
        if (mMovementAtGranularityIndex != UNDEFINED_SELECTION_INDEX) {
            return;
        }

        if (updateMovementAtGranularityFromSelection()) {
            return;
        }

        // For forward moves, use the beginning of the text as start index, and
        // for backward moves use the end of the text as the start index.
        mMovementAtGranularityIndex =
                forwards
                        ? 0
                        : WebContentsAccessibilityImplJni.get()
                                .getTextLength(mNativeObj, mAccessibilityFocusId);
    }

    private boolean moveAtGranularity(
            int granularity, boolean extendSelection, int virtualViewId, boolean forwards) {
        if (virtualViewId != mAccessibilityFocusId) return false;
        initializeGranularityAndSelection(granularity, forwards);

        // This calls finishGranularityMove when it's done.
        return WebContentsAccessibilityImplJni.get()
                .moveAtGranularity(
                        mNativeObj,
                        mSelectionGranularity,
                        extendSelection,
                        virtualViewId,
                        mMovementAtGranularityIndex,
                        forwards);
    }

    @CalledByNative
    private void finishGranularityMove(
            @JniType("std::u16string") String text,
            boolean extendSelection,
            int itemStartIndex,
            int itemEndIndex,
            boolean forwards) {
        // Prepare to send a traversal event, and update selection if selection is not extended.
        AccessibilityEvent traverseEvent =
                buildAccessibilityEvent(
                        mAccessibilityFocusId,
                        AccessibilityEvent.TYPE_VIEW_TEXT_TRAVERSED_AT_MOVEMENT_GRANULARITY);
        if (traverseEvent == null) {
            return;
        }

        // The next move will be from the destination of the granularity move.
        mMovementAtGranularityIndex = forwards ? itemEndIndex : itemStartIndex;
        int selectionFromIndex = -1;

        // Set selection start dependent on whether user is extending selection or not.
        if (extendSelection) {
            // User started selecting, set the selection start (only set once per selection).
            if (!mIsCurrentlyExtendingSelection) {
                mIsCurrentlyExtendingSelection = true;
                mSelectionStartIndex = forwards ? itemStartIndex : itemEndIndex;
            }

            selectionFromIndex = mSelectionStartIndex;
        } else {
            // User is no longer selecting, or wasn't originally, reset values
            mIsCurrentlyExtendingSelection = false;

            // Set selection to/from indices to new cursor position.
            selectionFromIndex = mMovementAtGranularityIndex;
        }

        // Call back to native code to update selection. This will result in updating
        // selection only if the selection is on a focused editable text. In such cases, a
        // TYPE_VIEW_TEXT_SELECTION_CHANGED event will eventually be sent to the platform.
        // Note that when `extendSelection` is false, this is called to move the cursor by
        // setting a collapsed selection.
        setSelection(selectionFromIndex, mMovementAtGranularityIndex);

        // Build traverse event, set appropriate action
        traverseEvent.setFromIndex(itemStartIndex);
        traverseEvent.setToIndex(itemEndIndex);
        traverseEvent.setItemCount(text.length());
        traverseEvent.setMovementGranularity(mSelectionGranularity);
        traverseEvent.setContentDescription(text);
        traverseEvent.setAction(
                forwards
                        ? ACTION_NEXT_AT_MOVEMENT_GRANULARITY.getId()
                        : ACTION_PREVIOUS_AT_MOVEMENT_GRANULARITY.getId());

        requestSendAccessibilityEvent(
                traverseEvent, WindowContentChangedSubtype.NONE, mAccessibilityFocusId);
    }

    private boolean scrollToMakeNodeVisible(int virtualViewId) {
        if (mHasNativeAxTree) {
            return mDelegate.scrollToMakeNodeVisible(getAbsolutePositionForNode(virtualViewId));
        } else {
            mPendingScrollToMakeNodeVisible = true;
            return WebContentsAccessibilityImplJni.get()
                    .scrollToMakeNodeVisible(mNativeObj, virtualViewId);
        }
    }

    private boolean performClick(int virtualViewId) {
        if (mHasNativeAxTree) {
            return mDelegate.performClick(getAbsolutePositionForNode(virtualViewId));
        } else {
            return WebContentsAccessibilityImplJni.get().click(mNativeObj, virtualViewId);
        }
    }

    private void setSelection(int selectionFromIndex, int selectionToIndex) {
        if (WebContentsAccessibilityImplJni.get().isEditableText(mNativeObj, mAccessibilityFocusId)
                && WebContentsAccessibilityImplJni.get()
                        .isFocused(mNativeObj, mAccessibilityFocusId)) {
            WebContentsAccessibilityImplJni.get()
                    .setSelection(
                            mNativeObj,
                            mAccessibilityFocusId,
                            selectionFromIndex,
                            selectionToIndex);
        }
    }

    private boolean scrollForward(int virtualViewId) {
        if (WebContentsAccessibilityImplJni.get().isSlider(mNativeObj, virtualViewId)) {
            return WebContentsAccessibilityImplJni.get()
                    .adjustSlider(mNativeObj, virtualViewId, true);
        } else {
            return WebContentsAccessibilityImplJni.get()
                    .scroll(mNativeObj, virtualViewId, ScrollDirection.FORWARD, false);
        }
    }

    private boolean scrollBackward(int virtualViewId) {
        if (WebContentsAccessibilityImplJni.get().isSlider(mNativeObj, virtualViewId)) {
            return WebContentsAccessibilityImplJni.get()
                    .adjustSlider(mNativeObj, virtualViewId, false);
        } else {
            return WebContentsAccessibilityImplJni.get()
                    .scroll(mNativeObj, virtualViewId, ScrollDirection.BACKWARD, false);
        }
    }

    private boolean moveAccessibilityFocusToId(int newAccessibilityFocusId) {
        if (newAccessibilityFocusId == mAccessibilityFocusId) return false;

        boolean isRestoringFocus = false;

        if (newAccessibilityFocusId != View.NO_ID) {
            if (mLastAccessibilityFocusId == newAccessibilityFocusId) {
                // If focus was set to NO_ID, then set back to the last focus id, it indicates that
                // Chrome has lost and regained focus.
                isRestoringFocus = (mAccessibilityFocusId == View.NO_ID);
            } else {
                mLastAccessibilityFocusId = newAccessibilityFocusId;
            }
        }

        WebContentsAccessibilityImplJni.get()
                .moveAccessibilityFocus(mNativeObj, mAccessibilityFocusId, newAccessibilityFocusId);

        // Some properties like text formatting spans are populated depending on accessibility
        // focus, so we clear the cache to have them repopulated.
        clearNodeInfoCacheForGivenId(newAccessibilityFocusId);

        mAccessibilityFocusId = newAccessibilityFocusId;
        // Reset selection state only if focus is not being restored to a previous node.
        if (!isRestoringFocus) {
            mSelectionGranularity = NO_GRANULARITY_SELECTED;
            resetMovementAtGranularityState();
        }

        if (WebContentsAccessibilityImplJni.get()
                .isAutofillPopupNode(mNativeObj, mAccessibilityFocusId)) {
            assumeNonNull(mAutofillPopupView);
            mAutofillPopupView.requestFocus();
        }

        // Android has a bug that can lead to the a11y focus not being rendered: b/264356970
        // The reason is that this event alone is not enough to rerender, this line works it
        // around by adding the rerender trigger via the underlying view.
        // TODO(b/264356970): Remove when all supported platforms have this bug fixed.
        mView.invalidate();

        sendAccessibilityEvent(
                mAccessibilityFocusId, AccessibilityEvent.TYPE_VIEW_ACCESSIBILITY_FOCUSED);
        return true;
    }

    private void resetMovementAtGranularityState() {
        mMovementAtGranularityIndex = UNDEFINED_SELECTION_INDEX;
        mIsCurrentlyExtendingSelection = false;
    }

    /**
     * Synchronizes granularity movement indices and selection tracking from the current selection
     * range for the accessibility focused node.
     *
     * @return true if granularity movement state was updated from an active selection ending on the
     *     focused node; false otherwise.
     */
    private boolean updateMovementAtGranularityFromSelection() {
        if (mAccessibilityFocusId == View.NO_ID) {
            return false;
        }

        // Get selection flattened to text offsets. This function prioritizes the internal selection
        // properties for editable nodes, and converts selection range to text offsets for
        // non-editable nodes if they are selected by child offsets.
        int[] selection =
                WebContentsAccessibilityImplJni.get()
                        .getSelectionAsTextOffsetsForNode(mNativeObj, mAccessibilityFocusId);
        if (selection != null) {
            int startOffset = selection[SEL_START_OFFSET];
            int endOffset = selection[SEL_END_OFFSET];

            if (endOffset != UNDEFINED_SELECTION_INDEX) {
                mMovementAtGranularityIndex = endOffset;
                if (startOffset != UNDEFINED_SELECTION_INDEX) {
                    mSelectionStartIndex = startOffset;
                    mIsCurrentlyExtendingSelection = (startOffset != endOffset);
                } else {
                    mIsCurrentlyExtendingSelection = false;
                }
                return true;
            }
        }
        return false;
    }

    // If there is an existing extended selection ending at focus node, use its offset to
    // initialize the start index for movement at granularity.
    private void initializeMovementAtGranularityOnSetAccessibilityFocus() {
        // If focus is restored to a previous node, `mMovementAtGranularityIndex` doesn't get
        // reset and re-initialization should not happen.
        if (mMovementAtGranularityIndex != UNDEFINED_SELECTION_INDEX) {
            return;
        }

        updateMovementAtGranularityFromSelection();
    }

    /** Gets the ID of the current accessibility focused node. */
    @CalledByNative
    private int getAccessibilityFocusId() {
        return mAccessibilityFocusId;
    }

    /**
     * Send a WINDOW_CONTENT_CHANGED event after a short delay. This helps throttle such events from
     * firing too quickly during animations or zoom, for example. Invalidate the entire cache since
     * the web contents changed, and if an element has accessibility focus, also notify Android so
     * its bounds are updated.
     */
    @CalledByNative
    void sendDelayedWindowContentChangedEvent() {
        if (isNodeInfoCacheEnabled()) {
            clearNodeInfoCache();
        }
        sendWindowContentChangedEvent(View.NO_ID, /* setSubtreeChanged= */ true);
        if (mAccessibilityFocusId != View.NO_ID) {
            sendWindowContentChangedEvent(mAccessibilityFocusId, /* setSubtreeChanged= */ true);
        }
    }

    @VisibleForTesting
    protected void sendAccessibilityEvent(int virtualViewId, int eventType) {
        mDidSendAnyEvent = true;

        // The container view is indicated by a virtualViewId of NO_ID; post these events directly
        // since there's no web-specific information to attach.
        if (virtualViewId == View.NO_ID) {
            if (eventType == AccessibilityEvent.TYPE_VIEW_ACCESSIBILITY_FOCUSED) {
                mHistogramRecorder.recordTimeToFirstAccessibilityFocus();
            }
            mView.sendAccessibilityEvent(eventType);
            return;
        }

        mHistogramRecorder.incrementEnqueuedEvents();
        mEventDispatcher.enqueueEvent(virtualViewId, eventType, /* setSubtreeChanged= */ false);
    }

    private void sendWindowContentChangedEvent(int virtualViewId, boolean setSubtreeChanged) {
        mHistogramRecorder.recordContentChangedSubtreeHistogram(setSubtreeChanged);
        // The container view is indicated by a virtualViewId of
        // NO_ID; post these events directly
        // since there's no web-specific information to attach.
        if (virtualViewId == View.NO_ID) {
            mView.sendAccessibilityEvent(AccessibilityEvent.TYPE_WINDOW_CONTENT_CHANGED);
            return;
        }

        mHistogramRecorder.incrementEnqueuedEvents();
        mEventDispatcher.enqueueEvent(
                virtualViewId, AccessibilityEvent.TYPE_WINDOW_CONTENT_CHANGED, setSubtreeChanged);
    }

    private @Nullable AccessibilityEvent buildAccessibilityEvent(int virtualViewId, int eventType) {
        return buildAccessibilityEvent(virtualViewId, eventType, /* setSubtreeChanged= */ true);
    }

    private @Nullable AccessibilityEvent buildAccessibilityEvent(
            int virtualViewId, int eventType, boolean setSubtreeChanged) {
        // If accessibility is disabled, node is invalid, or we don't have any frame info,
        // then the virtual hierarchy doesn't exist in the view of the Android framework,
        // so should never send any events.
        if (!isAccessibilityEnabled()
                || !isFrameInfoInitialized()
                || !WebContentsAccessibilityImplJni.get().isNodeValid(mNativeObj, virtualViewId)) {
            return null;
        }

        final AccessibilityEvent event = AccessibilityEvent.obtain(eventType);
        event.setPackageName(mContext.getPackageName());
        event.setSource(mView, virtualViewId);
        if (eventType == AccessibilityEvent.TYPE_WINDOW_CONTENT_CHANGED && setSubtreeChanged) {
            event.setContentChangeTypes(AccessibilityEvent.CONTENT_CHANGE_TYPE_SUBTREE);
        }
        if (!WebContentsAccessibilityImplJni.get()
                .populateAccessibilityEvent(mNativeObj, event, virtualViewId, eventType)) {
            event.recycle();
            return null;
        }
        return event;
    }

    private AccessibilityNodeInfoCompat createNodeForHost(int rootId) {
        // Since we don't want the parent to be focusable, but we can't remove
        // actions from a node, copy over the necessary fields.
        final AccessibilityNodeInfoCompat result = AccessibilityNodeInfoCompat.obtain(mView);
        // mView requires an |AccessibilityNodeInfo| object here, so we keep the |source| as the
        // non-Compat type rather than unwrapping an |AccessibilityNodeInfoCompat| object.
        final AccessibilityNodeInfo source = AccessibilityNodeInfo.obtain(mView);
        mView.onInitializeAccessibilityNodeInfo(source);

        // Copy over parent and screen bounds.
        Rect rect = new Rect();
        source.getBoundsInParent(rect);
        result.setBoundsInParent(rect);
        source.getBoundsInScreen(rect);
        result.setBoundsInScreen(rect);

        // Set up the parent view, if applicable.
        final ViewParent parent = mView.getParentForAccessibility();
        if (parent instanceof View) {
            result.setParent((View) parent);
        }

        // Populate the minimum required fields.
        result.setVisibleToUser(source.isVisibleToUser());
        result.setEnabled(source.isEnabled());
        result.setPackageName(source.getPackageName());
        result.setClassName(source.getClassName());

        // Add the Chrome root node.
        if (isFrameInfoInitialized()) {
            result.addChild(mView, rootId);
        }

        mHistogramRecorder.endAccessibilityNodeInfoConstruction();
        return result;
    }

    /**
     * Returns whether or not the frame info is initialized, meaning we can safely
     * convert web coordinates to screen coordinates. When this is first initialized,
     * notifyFrameInfoInitialized is called - but we shouldn't check whether or not
     * that method was called as a way to determine if frame info is valid because
     * notifyFrameInfoInitialized might not be called at all if AccessibilityCoordinates
     * gets initialized first.
     */
    private boolean isFrameInfoInitialized() {
        if (mDelegate.getWebContents() == null && mNativeObj == 0) {
            // We already got frame info since WebContents finished its lifecycle.
            return true;
        }

        AccessibilityCoordinates ac = mDelegate.getAccessibilityCoordinates();
        return ac.getContentWidthCss() != 0.0 || ac.getContentHeightCss() != 0.0;
    }

    @CalledByNative
    protected void handleInitialLoadComplete(int rootId) {
        if (mDidSendAnyEvent || sSuppressLoadCompleteEventForTesting || rootId == View.NO_ID) {
            return;
        }

        if (!isNativeInitialized() || !mNotifyFrameInfoInitializedCalled) {
            mPendingLoadCompleteId = rootId;
            return;
        }

        handleContentChanged(rootId, true);
        mPendingLoadCompleteId = View.NO_ID;
    }

    @CalledByNative
    private void handleFocusChanged(int id, boolean isRootOrFrameRoot) {
        // If |mShouldFocusOnPageLoad| is false, that means this is a WebView and
        // we should avoid moving accessibility focus when the page loads, but more
        // generally we should avoid moving accessibility focus whenever it's not
        // already within this WebView.
        if (!mShouldFocusOnPageLoad && mAccessibilityFocusId == View.NO_ID) return;

        if (mPendingSetSequentialFocus) {
            mPendingSetSequentialFocus = false;

            // Ignore focuses on the root. Setting sequential focus can
            // result in a blur aka focus on the root. This interferes
            // with some accessibility services that move accessibility
            // focus along with input focus.
            if (isRootOrFrameRoot) {
                return;
            }
        }

        // If focus changed to the root or frame root (e.g. because an element became
        // disabled or blurred), do not reset virtual accessibility focus to the root if a
        // web element currently has accessibility focus and that node is still valid in the
        // AX tree. This prevents TalkBack from jumping all the way back to the top of the web
        // content. If the element was removed from the DOM or is no longer valid, we must allow
        // accessibility focus to move to the root.
        if (isRootOrFrameRoot
                && mAccessibilityFocusId != View.NO_ID
                && WebContentsAccessibilityImplJni.get()
                        .isNodeValid(mNativeObj, mAccessibilityFocusId)) {
            return;
        }

        sendAccessibilityEvent(id, AccessibilityEvent.TYPE_VIEW_FOCUSED);
        moveAccessibilityFocusToId(id);
    }

    @CalledByNative
    private void handleCheckStateChanged(int id) {
        // If the node has accessibility focus, fire TYPE_VIEW_CLICKED event. This check ensures
        // only necessary announcements are made (e.g. changing a radio group selection
        // would erroneously announce "checked not checked" without this check)
        if (mAccessibilityFocusId == id) {
            sendAccessibilityEvent(id, AccessibilityEvent.TYPE_VIEW_CLICKED);
        }

        if (isAccessibilityEnabled()) {
            AccessibilityEvent event =
                    AccessibilityEvent.obtain(AccessibilityEvent.TYPE_WINDOW_CONTENT_CHANGED);
            if (event == null) return;

            event.setContentChangeTypes(AccessibilityEvent.CONTENT_CHANGE_TYPE_CHECKED);
            event.setSource(mView, id);
            requestSendAccessibilityEvent(event, WindowContentChangedSubtype.NONE, id);
        }
    }

    @CalledByNative
    private void handleWindowContentChange(int id, int subType) {
        if (isAccessibilityEnabled()) {
            AccessibilityEvent event =
                    AccessibilityEvent.obtain(AccessibilityEvent.TYPE_WINDOW_CONTENT_CHANGED);
            // Accessibility event can be null if accessibility services are disabled or if
            // the object pool fails to provide an event.
            if (event == null) {
                return;
            }
            if (subType != AccessibilityEvent.CONTENT_CHANGE_TYPE_UNDEFINED)
            {
                event.setContentChangeTypes(subType);
            }
            event.setSource(mView, id);
            requestSendAccessibilityEvent(event, WindowContentChangedSubtype.NONE, id);
        }
    }

    @CalledByNative
    private void handleClicked(int id) {
        sendAccessibilityEvent(id, AccessibilityEvent.TYPE_VIEW_CLICKED);
    }

    @CalledByNative
    private void handleTextSelectionChanged(int id) {
        // Ignore selection changes on unrelated nodes.
        if (id == mCurrentRootId || id == mAccessibilityFocusId) {
            if (!updateMovementAtGranularityFromSelection()) {
                // If selection was cleared or the focused node is not the selection end, reset
                // granularity movement state.
                resetMovementAtGranularityState();
            }
        }
        sendAccessibilityEvent(id, AccessibilityEvent.TYPE_VIEW_TEXT_SELECTION_CHANGED);
    }

    @CalledByNative
    private void handleEditableTextChanged(int id, int subType) {
        if (id == mAccessibilityFocusId) {
            // Reset granularity movement state when text content changes, so that subsequent
            // movements start from the updated text position.
            // Note that in this case `mIsCurrentlyExtendingSelection` is reset as well, since the
            // text is changed and nothing is selected in the editable anymore, hence selection
            // should restart from the cursor position.
            resetMovementAtGranularityState();
        }
        AccessibilityEvent event =
                buildAccessibilityEvent(id, AccessibilityEvent.TYPE_VIEW_TEXT_CHANGED);
        if (event == null) return;
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.CINNAMON_BUN) {
            event.setTextChangeTypes(subType);
        }
        requestSendAccessibilityEvent(event, WindowContentChangedSubtype.NONE, id);
    }

    @CalledByNative
    private void handleSliderChanged(int id) {
        // If the node has accessibility focus, fire TYPE_VIEW_SELECTED, which triggers
        // TalkBack to announce the change. If not, fire TYPE_VIEW_SCROLLED, which
        // does not trigger an immediate announcement but still ensures some event is fired.
        if (mAccessibilityFocusId == id) {
            sendAccessibilityEvent(id, AccessibilityEvent.TYPE_VIEW_SELECTED);
        } else {
            sendAccessibilityEvent(id, AccessibilityEvent.TYPE_VIEW_SCROLLED);
        }
    }

    @CalledByNative
    private void handleContentChanged(int id, boolean setSubtreeChanged) {
        sendWindowContentChangedEvent(id, setSubtreeChanged);
    }

    @CalledByNative
    @SuppressLint("WrongConstant")
    protected void handleMenuOpened(int virtualViewId) {
        if (isAccessibilityEnabled()) {
            AccessibilityEvent event =
                    AccessibilityEvent.obtain(AccessibilityEvent.TYPE_WINDOW_STATE_CHANGED);
            if (event == null) return;

            event.setContentChangeTypes(AccessibilityEvent.CONTENT_CHANGE_TYPE_SUBTREE);
            event.setSource(mView, virtualViewId);
            requestSendAccessibilityEvent(event, WindowContentChangedSubtype.NONE, virtualViewId);
        }
    }

    @CalledByNative
    private void handleNavigate(int newRootId) {
        // Clear previous page virtual nodes upon navigation commit.
        if (doClearNodeInfoCacheOnCrossDocumentNav()) {
            clearNodeInfoCache();
        }
        mAccessibilityFocusId = View.NO_ID;
        mLastAccessibilityFocusId = View.NO_ID;
        mCurrentRootId = newRootId;
        // Invalidate the host, since its child is now gone.
        sendWindowContentChangedEvent(View.NO_ID, /* setSubtreeChanged= */ true);
        mDidSendAnyEvent = false;
    }

    @CalledByNative
    protected void handleScrollPositionChanged(int id) {
        sendAccessibilityEvent(id, AccessibilityEvent.TYPE_VIEW_SCROLLED);
        if (mPendingScrollToMakeNodeVisible) {
            sendWindowContentChangedEvent(id, /* setSubtreeChanged= */ true);
            mPendingScrollToMakeNodeVisible = false;
        }
    }

    @CalledByNative
    private void handleMoveAccessibilityFocus(int id) {
        moveAccessibilityFocusToId(id);
    }

    @CalledByNative
    @SuppressLint("WrongConstant")
    protected void handleSortDirectionChanged(int id) {
        AccessibilityEvent event =
                buildAccessibilityEvent(
                        id,
                        AccessibilityEvent.TYPE_WINDOW_CONTENT_CHANGED,
                        /* setSubtreeChanged= */ true);
        if (event == null) return;

        event.setContentChangeTypes(CONTENT_CHANGE_TYPE_SORT_DIRECTION);

        requestSendAccessibilityEvent(event, WindowContentChangedSubtype.NONE, id);
    }

    @CalledByNative
    protected void handleHover(int id) {
        if (mLastHoverId == id) return;
        if (!mIsHovering) return;

        if (AccessibilityFeaturesMap.isEnabled(
                AccessibilityFeatures.ACCESSIBILITY_HANDLE_OCCLUDING_VIEWS)) {
            Rect rect = getAbsolutePositionForNode(id);
            if (rect != null) {
                AccessibilityNodeInfoBuilder.convertWebRectToAndroidCoordinates(
                        rect,
                        /* extras= */ null,
                        mDelegate.getAccessibilityCoordinates(),
                        mView,
                        /* isScreenCoordinates= */ true);
                if (AccessibilityNodeInfoUtils.computeUnoccludedRect(rect, mOccludingRects)
                        == null) {
                    return;
                }
            }
        }

        sendAccessibilityEvent(id, AccessibilityEvent.TYPE_VIEW_HOVER_ENTER);
        // The above call doesn't work reliably for nodes that weren't in the viewport when
        // using an AXTree that was cached.
        if (mHasNativeAxTree) {
            // As a workaround force the node into focus when a paint preview is showing.
            moveAccessibilityFocusToId(id);
        }
    }

    @CalledByNative
    protected void handlePaneOpened(int virtualViewId) {
        if (isAccessibilityEnabled()) {
            AccessibilityEvent event =
                    AccessibilityEvent.obtain(AccessibilityEvent.TYPE_WINDOW_STATE_CHANGED);
            if (event == null) {
                return;
            }

            event.setContentChangeTypes(AccessibilityEvent.CONTENT_CHANGE_TYPE_PANE_APPEARED);
            event.setSource(mView, virtualViewId);
            requestSendAccessibilityEvent(event, WindowContentChangedSubtype.NONE, virtualViewId);
        }
    }

    @CalledByNative
    protected void handlePaneClosed(int virtualViewId) {
        if (isAccessibilityEnabled()) {
            AccessibilityEvent event =
                    AccessibilityEvent.obtain(AccessibilityEvent.TYPE_WINDOW_STATE_CHANGED);
            if (event == null) {
                return;
            }

            event.setContentChangeTypes(AccessibilityEvent.CONTENT_CHANGE_TYPE_PANE_DISAPPEARED);
            event.setSource(mView, virtualViewId);
            requestSendAccessibilityEvent(event, WindowContentChangedSubtype.NONE, virtualViewId);
        }
    }

    @CalledByNative
    private void handleLiveRegionNodeChanged(int id) {
        if (isAccessibilityEnabled()) {
            AccessibilityEvent event =
                    buildAccessibilityEvent(id, AccessibilityEvent.TYPE_WINDOW_CONTENT_CHANGED);
            if (event == null) return;
            // If the event is LIVE_REGION_NODE_CHANGED, we want the
            // Android system to know about every single node that was affected. Therefore, we
            // do not queue these events, but instead send them right away.
            requestSendAccessibilityEvent(
                    event, WindowContentChangedSubtype.LIVE_REGION_NODE_CHANGED, id);
        }
    }

    @CalledByNative
    private void handleDefaultActionVerbChanged(int virtualViewId) {
        if (isAccessibilityEnabled()) {
            AccessibilityEvent event =
                    AccessibilityEvent.obtain(AccessibilityEvent.TYPE_WINDOW_CONTENT_CHANGED);
            if (event == null) {
                return;
            }
            event.setSource(mView, virtualViewId);
            event.setContentChangeTypes(AccessibilityEvent.CONTENT_CHANGE_TYPE_UNDEFINED);
            requestSendAccessibilityEvent(event, WindowContentChangedSubtype.NONE, virtualViewId);
        }
    }

    protected boolean areInlineTextBoxesLoaded(int virtualViewId) {
        return WebContentsAccessibilityImplJni.get()
                .areInlineTextBoxesLoaded(mNativeObj, virtualViewId);
    }

    protected void loadInlineTextBoxes(int virtualViewId) {
        WebContentsAccessibilityImplJni.get().loadInlineTextBoxes(mNativeObj, virtualViewId);
    }

    protected int[] getCharacterBoundingBoxes(
            int virtualViewId, int positionInfoStartIndex, int positionInfoLength) {
        return WebContentsAccessibilityImplJni.get()
                .getCharacterBoundingBoxes(
                        mNativeObj, virtualViewId, positionInfoStartIndex, positionInfoLength);
    }

    // Most calls to requestSendAccessibilityEvent() do not require a WindowContentChangedSubtype or
    // the virtualViewId to be specified. This information is only used for testing.
    protected void requestSendAccessibilityEvent(AccessibilityEvent event) {
        requestSendAccessibilityEvent(event, WindowContentChangedSubtype.NONE);
    }

    protected void requestSendAccessibilityEvent(
            AccessibilityEvent event, @WindowContentChangedSubtype int subtype) {
        requestSendAccessibilityEvent(event, subtype, View.NO_ID);
    }

    protected void requestSendAccessibilityEvent(
            AccessibilityEvent event, @WindowContentChangedSubtype int subtype, int virtualViewId) {
        // If there is no parent, then the event can be ignored. In general the parent is only
        // transiently null (such as during teardown, switching tabs...). Also ensure that
        // accessibility is still enabled, throttling may result in events sent late.
        if (mView.getParent() != null && isAccessibilityEnabled()) {
            mHistogramRecorder.incrementDispatchedEvents();
            if (event.getEventType() == AccessibilityEvent.TYPE_VIEW_ACCESSIBILITY_FOCUSED) {
                mHistogramRecorder.recordTimeToFirstAccessibilityFocus();
            }
            if (mTracker != null) mTracker.addEvent(event, subtype, virtualViewId);
            try {
                mView.getParent().requestSendAccessibilityEvent(mView, event);
                if (mFakeAndroidCache != null) {
                    mFakeAndroidCache.clearNodeOnEvent(event, virtualViewId);
                }
                mDidSendAnyEvent = true;
            } catch (IllegalStateException ignored) {
                // During boot-up of some content shell tests, events will erroneously be sent even
                // though the AccessibilityManager is not enabled, resulting in a crash.
                // TODO(mschillaci): Address flakiness to remove this try/catch, crbug.com/1186376.
            }
        }
    }

    private @Nullable Rect getAbsolutePositionForNode(int virtualViewId) {
        int[] coords =
                WebContentsAccessibilityImplJni.get()
                        .getAbsolutePositionForNode(mNativeObj, virtualViewId);
        if (coords == null) return null;

        return new Rect(coords[0], coords[1], coords[2], coords[3]);
    }

    @CalledByNative
    private void setAccessibilityEventBaseAttributes(
            AccessibilityEvent event,
            boolean checked,
            boolean enabled,
            boolean password,
            boolean scrollable,
            int currentItemIndex,
            int itemCount,
            int scrollX,
            int scrollY,
            int maxScrollX,
            int maxScrollY,
            String className) {
        event.setChecked(checked);
        event.setEnabled(enabled);
        event.setPassword(password);
        event.setScrollable(scrollable);
        event.setCurrentItemIndex(currentItemIndex);
        event.setItemCount(itemCount);
        event.setScrollX(scrollX);
        event.setScrollY(scrollY);
        event.setMaxScrollX(maxScrollX);
        event.setMaxScrollY(maxScrollY);
        event.setClassName(className);
    }

    @CalledByNative
    private void setAccessibilityEventTextChangedAttrs(
            AccessibilityEvent event,
            int fromIndex,
            int addedCount,
            int removedCount,
            @JniType("std::u16string") String beforeText,
            @JniType("std::u16string") String text) {
        event.setFromIndex(fromIndex);
        event.setAddedCount(addedCount);
        event.setRemovedCount(removedCount);
        event.setBeforeText(beforeText);
        event.getText().add(text);
    }

    @CalledByNative
    private void setAccessibilityEventSelectionAttrs(
            AccessibilityEvent event,
            int fromIndex,
            int toIndex,
            int itemCount,
            @JniType("std::u16string") String text) {
        event.setFromIndex(fromIndex);
        event.setToIndex(toIndex);
        event.setItemCount(itemCount);
        event.getText().add(text);
    }

    @Override
    public void addExtraDataToAccessibilityNodeInfo(
            int virtualViewId,
            AccessibilityNodeInfoCompat info,
            String extraDataKey,
            @Nullable Bundle arguments) {
        switch (extraDataKey) {
            case EXTRA_DATA_TEXT_CHARACTER_LOCATION_KEY:
                getExtraDataTextCharacterLocations(
                        virtualViewId, info, arguments, /* isScreenCoordinates= */ true);
                break;
            case EXTRA_DATA_TEXT_CHARACTER_LOCATION_IN_WINDOW_KEY:
                getExtraDataTextCharacterLocations(
                        virtualViewId, info, arguments, /* isScreenCoordinates= */ false);
                break;
            case EXTRAS_DATA_REQUEST_IMAGE_DATA_KEY:
                getImageData(virtualViewId, info);
                break;
            case EXTRA_DATA_ABSOLUTE_DRAWING_ORDER_KEY:
                getPaintOrder(virtualViewId, info);
                break;
            case EXTRAS_KEY_REQUEST_LAYOUT_BASED_ACTIONS:
                requestLayoutBasedActions(virtualViewId, info);
                break;
        }
    }

    private void getExtraDataTextCharacterLocations(
            int virtualViewId,
            AccessibilityNodeInfoCompat info,
            @Nullable Bundle arguments,
            boolean isScreenCoordinates) {
        // Arguments must be provided, but some debug tools may not so guard against this.
        if (arguments == null) return;

        if (!areInlineTextBoxesLoaded(virtualViewId)) {
            mHistogramRecorder.recordInlineTextBoxesDuplicateRequestHistogram(false);
            loadInlineTextBoxes(virtualViewId);
        } else {
            mHistogramRecorder.recordInlineTextBoxesDuplicateRequestHistogram(true);
        }

        int positionInfoStartIndex =
                arguments.getInt(EXTRA_DATA_TEXT_CHARACTER_LOCATION_ARG_START_INDEX, -1);
        int positionInfoLength =
                arguments.getInt(EXTRA_DATA_TEXT_CHARACTER_LOCATION_ARG_LENGTH, -1);
        if (positionInfoLength <= 0 || positionInfoStartIndex < 0) return;

        int[] coords =
                getCharacterBoundingBoxes(
                        virtualViewId, positionInfoStartIndex, positionInfoLength);
        if (coords == null) return;
        assert coords.length == positionInfoLength * 4;

        RectF[] boundingRects = new RectF[positionInfoLength];
        for (int i = 0; i < positionInfoLength; i++) {
            Rect rect =
                    new Rect(
                            coords[4 * i + 0],
                            coords[4 * i + 1],
                            coords[4 * i + 2],
                            coords[4 * i + 3]);
            AccessibilityNodeInfoBuilder.convertWebRectToAndroidCoordinates(
                    rect,
                    info.getExtras(),
                    mDelegate.getAccessibilityCoordinates(),
                    mView,
                    isScreenCoordinates);
            if (AccessibilityFeaturesMap.isEnabled(
                    AccessibilityFeatures.ACCESSIBILITY_HANDLE_OCCLUDING_VIEWS)) {
                Rect resizedRect =
                        AccessibilityNodeInfoUtils.computeUnoccludedRect(rect, mOccludingRects);
                if (resizedRect != null) {
                    boundingRects[i] = new RectF(resizedRect);
                } else {
                    boundingRects[i] = new RectF();
                }
            } else {
                boundingRects[i] = new RectF(rect);
            }
        }

        info.getExtras()
                .putParcelableArray(
                        isScreenCoordinates
                                ? EXTRA_DATA_TEXT_CHARACTER_LOCATION_KEY
                                : EXTRA_DATA_TEXT_CHARACTER_LOCATION_IN_WINDOW_KEY,
                        boundingRects);
    }

    private void getImageData(int virtualViewId, AccessibilityNodeInfoCompat info) {
        boolean hasSentPreviousRequest = mImageDataRequestedNodes.contains(virtualViewId);
        // If the below call returns true, then image data has been set on the node.
        if (!WebContentsAccessibilityImplJni.get()
                .getImageData(mNativeObj, info, virtualViewId, hasSentPreviousRequest)) {
            // If the above call returns false, then the data was missing. The native-side code
            // will have started the asynchronous process to populate the image data if no previous
            // request has been sent. Add this |virtualViewId| to the list of requested nodes.
            mImageDataRequestedNodes.add(virtualViewId);
        }
    }

    private void getPaintOrder(int virtualViewId, AccessibilityNodeInfoCompat info) {
        int paintOrder =
                WebContentsAccessibilityImplJni.get().getPaintOrder(mNativeObj, virtualViewId);
        info.getExtras().putInt(EXTRA_DATA_ABSOLUTE_DRAWING_ORDER_KEY, paintOrder);
    }

    private void requestLayoutBasedActions(int virtualViewId, AccessibilityNodeInfoCompat info) {
        WebContentsAccessibilityImplJni.get()
                .requestLayoutBasedActions(mNativeObj, virtualViewId, info);
    }

    @NativeMethods
    interface Natives {
        long init(WebContents webContents);

        long initWithAXTree(JniPtr<NativeAXTreeUpdate> axTree);

        void connectInstanceToRootManager(long nativeWebContentsAccessibilityHelper);

        boolean isAXModeChangeAllowed(long nativeWebContentsAccessibilityHelper);

        void setBrowserAXMode(
                long nativeWebContentsAccessibilityHelper,
                boolean isKnownScreenReaderEnabled,
                boolean isComplexAccessibilityServiceEnabled,
                boolean isFormControlsCandidate,
                boolean isOnScreenModeCandidate,
                boolean isAnyAccessibilityServiceEnabled,
                boolean isAutoDisableCandidate);

        void disableRendererAccessibility(long nativeWebContentsAccessibilityHelper);

        void reEnableRendererAccessibility(
                long nativeWebContentsAccessibilityHelper, @Nullable WebContents webContents);

        void deleteEarly(long nativeWebContentsAccessibilityHelper);

        void onAutofillPopupDisplayed(long nativeWebContentsAccessibilityHelper);

        void onAutofillPopupDismissed(long nativeWebContentsAccessibilityHelper);

        int getIdForElementAfterElementHostingAutofillPopup(
                long nativeWebContentsAccessibilityHelper);

        int getRootId(long nativeWebContentsAccessibilityHelper);

        boolean isNodeValid(long nativeWebContentsAccessibilityHelper, int id);

        boolean isAutofillPopupNode(long nativeWebContentsAccessibilityHelper, int id);

        boolean isEditableText(long nativeWebContentsAccessibilityHelper, int id);

        boolean isFocused(long nativeWebContentsAccessibilityHelper, int id);

        boolean isTextSelectable(long nativeWebContentsAccessibilityHelper, int id);

        int[] getAbsolutePositionForNode(long nativeWebContentsAccessibilityHelper, int id);

        boolean updateCachedAccessibilityNodeInfo(
                long nativeWebContentsAccessibilityHelper,
                AccessibilityNodeInfoCompat info,
                int id);

        boolean populateAccessibilityNodeInfo(
                long nativeWebContentsAccessibilityHelper,
                AccessibilityNodeInfoCompat info,
                int id);

        boolean populateAccessibilityEvent(
                long nativeWebContentsAccessibilityHelper,
                AccessibilityEvent event,
                int id,
                int eventType);

        boolean click(long nativeWebContentsAccessibilityHelper, int id);

        boolean focus(long nativeWebContentsAccessibilityHelper, int id);

        boolean blur(long nativeWebContentsAccessibilityHelper);

        int getFocus(long nativeWebContentsAccessibilityHelper);

        boolean scrollToMakeNodeVisible(long nativeWebContentsAccessibilityHelper, int id);

        int findElementType(
                long nativeWebContentsAccessibilityHelper,
                int startId,
                String elementType,
                boolean forwards,
                boolean canWrapToLastElement,
                boolean useDefaultPredicate,
                boolean isTalkbackEnabled,
                boolean isOnlyTalkbackEnabled);

        boolean setTextFieldValue(
                long nativeWebContentsAccessibilityHelper,
                int id,
                @JniType("std::string") String newValue);

        boolean setSelection(long nativeWebContentsAccessibilityHelper, int id, int start, int end);

        boolean setExtendedSelection(
                long nativeWebContentsAccessibilityHelper,
                int id,
                int startNodeId,
                int startNodeOffset,
                int startOffsetType,
                int endNodeId,
                int endNodeOffset,
                int endOffsetType);

        boolean clearExtendedSelection(long nativeWebContentsAccessibilityHelper, int id);

        boolean performEditAction(long nativeWebContentsAccessibilityHelper, int id, int action);

        boolean moveAtGranularity(
                long nativeWebContentsAccessibilityHelper,
                int selectionGranularity,
                boolean extendSelection,
                int id,
                int cursorIndex,
                boolean forwards);

        boolean adjustSlider(long nativeWebContentsAccessibilityHelper, int id, boolean increment);

        void moveAccessibilityFocus(
                long nativeWebContentsAccessibilityHelper, int oldId, int newId);

        boolean setSequentialFocusStartingPoint(long nativeWebContentsAccessibilityHelper, int id);

        boolean isSlider(long nativeWebContentsAccessibilityHelper, int id);

        boolean scroll(
                long nativeWebContentsAccessibilityHelper,
                int id,
                int direction,
                boolean pageScroll);

        boolean setRangeValue(long nativeWebContentsAccessibilityHelper, int id, float value);

        String getSupportedHtmlElementTypes(long nativeWebContentsAccessibilityHelper);

        boolean expand(long nativeWebContentsAccessibilityHelper, int id);

        boolean collapse(long nativeWebContentsAccessibilityHelper, int id);

        boolean showContextMenu(long nativeWebContentsAccessibilityHelper, int id);

        boolean showTooltip(long nativeWebContentsAccessibilityHelper, int id);

        boolean hideTooltip(long nativeWebContentsAccessibilityHelper, int id);

        boolean isRootManagerConnected(long nativeWebContentsAccessibilityHelper);

        boolean areInlineTextBoxesLoaded(long nativeWebContentsAccessibilityHelper, int id);

        void loadInlineTextBoxes(long nativeWebContentsAccessibilityHelper, int id);

        int[] getCharacterBoundingBoxes(
                long nativeWebContentsAccessibilityHelper, int id, int start, int len);

        int[] getChildIdsForTesting(long nativeWebContentsAccessibilityHelper, int virtualViewId);

        int[] getChildIdsForExperiment(
                long nativeWebContentsAccessibilityHelper, int virtualViewId);

        int @Nullable [] getExtendedSelection(
                long nativeWebContentsAccessibilityHelper, int virtualViewId);

        int @Nullable [] getSelectionAsTextOffsetsForNode(
                long nativeWebContentsAccessibilityHelper, int id);

        int[] getLabeledByNodeIdsForTesting( // IN-TEST
                long nativeWebContentsAccessibilityHelper, int virtualViewId);

        int getParentIdForTesting( // IN-TEST
                long nativeWebContentsAccessibilityHelper, int virtualViewId);

        int getTextLength(long nativeWebContentsAccessibilityHelper, int id);

        void addSpellingErrorForTesting(
                long nativeWebContentsAccessibilityHelper, int id, int startOffset, int endOffset);

        void setMaxContentChangedEventsToFireForTesting(
                long nativeWebContentsAccessibilityHelper, int maxEvents);

        int getMaxContentChangedEventsToFireForTesting(long nativeWebContentsAccessibilityHelper);

        void signalEndOfTestForTesting(long nativeWebContentsAccessibilityHelper);

        boolean hasScopedAXModeForTesting( // IN-TEST
                long nativeWebContentsAccessibilityHelper);

        boolean areAllChildTreesLoadedForTesting( // IN-TEST
                long nativeWebContentsAccessibilityHelper);

        void setAllowImageDescriptions(
                long nativeWebContentsAccessibilityHelper, boolean allowImageDescriptions);

        boolean onHoverEventNoRenderer(long nativeWebContentsAccessibilityHelper, float x, float y);

        boolean getImageData(
                long nativeWebContentsAccessibilityHelper,
                AccessibilityNodeInfoCompat info,
                int id,
                boolean hasSentPreviousRequest);

        int getPaintOrder(long nativeWebContentsAccessibilityHelper, int id);

        void requestLayoutBasedActions(
                long nativeWebContentsAccessibilityHelper,
                int id,
                AccessibilityNodeInfoCompat info);
    }
}
