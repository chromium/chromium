// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.fullscreen;

import static android.view.Display.INVALID_DISPLAY;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.app.ActivityManager;
import android.content.Context;
import android.graphics.Rect;
import android.hardware.display.DisplayManager;
import android.os.Build;
import android.os.Handler;
import android.os.Message;
import android.os.OutcomeReceiver;
import android.util.Pair;
import android.view.Display;
import android.view.View;
import android.view.View.OnLayoutChangeListener;
import android.view.Window;
import android.view.WindowManager;

import androidx.annotation.ChecksSdkIntAtLeast;
import androidx.annotation.RequiresApi;
import androidx.annotation.VisibleForTesting;
import androidx.core.util.ObjectsCompat;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ApplicationStatus.ActivityStateListener;
import org.chromium.base.ApplicationStatus.WindowFocusChangedListener;
import org.chromium.base.CallbackController;
import org.chromium.base.DeviceInfo;
import org.chromium.base.ObserverList;
import org.chromium.base.Promise;
import org.chromium.base.TimeUtils;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.NullUnmarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.cc.input.BrowserControlsState;
import org.chromium.chrome.browser.ActivityTabProvider;
import org.chromium.chrome.browser.ActivityTabProvider.ActivityTabTabObserver;
import org.chromium.chrome.browser.device.DeviceClassManager;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.chrome.browser.fullscreen.ImmersiveModeMetrics.ImmersiveModeExitReason;
import org.chromium.chrome.browser.fullscreen.ImmersiveModeMetrics.ImmersiveModeExitSnackbarShown;
import org.chromium.chrome.browser.multiwindow.MultiWindowModeStateDispatcher;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabAttributeKeys;
import org.chromium.chrome.browser.tab.TabAttributes;
import org.chromium.chrome.browser.tab.TabBrowserControlsConstraintsHelper;
import org.chromium.chrome.browser.tab.TabHidingType;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorTabObserver;
import org.chromium.chrome.browser.util.AndroidTaskUtils;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.embedder_support.view.ContentView;
import org.chromium.content_public.browser.GestureListenerManager;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.selection.SelectionPopupController;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.ui.util.TokenHolder;

import java.lang.ref.WeakReference;

/** Handles updating the UI based on requests to the HTML Fullscreen API. */
@NullMarked
public abstract class FullscreenHtmlApiHandlerBase
        implements ActivityStateListener, WindowFocusChangedListener, FullscreenManager {
    private static final boolean DEBUG_LOGS = false;

    protected static final int MSG_ID_SET_VISIBILITY_FOR_SYSTEM_BARS = 1;
    protected static final int MSG_ID_UNSET_FULLSCREEN_LAYOUT = 2;

    // The time we allow the Android notification bar to be shown when it is requested temporarily
    // by the Android system (this value is additive on top of the show duration imposed by
    // Android).
    protected static final long ANDROID_CONTROLS_SHOW_DURATION_MS = 200;
    // Delay to allow a frame to render between getting the fullscreen layout update and leaving
    // layout fullscreen mode.
    private static final long CLEAR_LAYOUT_FULLSCREEN_DELAY_MS = 20;

    protected final Activity mActivity;
    protected final Handler mHandler;
    private final SettableNonNullObservableSupplier<Boolean> mPersistentModeSupplier =
            ObservableSuppliers.createNonNull(false);

    private final NonNullObservableSupplier<Boolean> mAreControlsHidden;
    private final boolean mExitFullscreenOnStop;
    private final ObserverList<FullscreenManager.Observer> mObservers = new ObserverList<>();

    // We need to cache WebContents/ContentView since we are setting fullscreen UI state on
    // the WebContents's container view, and a Tab can change to have null web contents/
    // content view, i.e., if you navigate to a native page.
    private @Nullable WebContents mWebContentsInFullscreen;
    private @Nullable View mContentViewInFullscreen;

    // Source of truth for whether Chrome is in HTML5 fullscreen mode and which tab owns the
    // fullscreen session. When non-null, Chrome is in fullscreen for this tab. We actively drive
    // Android system insets and status/navigation bars to align with this state. If a discrepancy
    // occurs (e.g. uninitialized insets or transient swipe overlays), this field remains the
    // authoritative state rather than raw insets.
    protected @Nullable Tab mTabInFullscreen;
    private @Nullable FullscreenOptions mFullscreenOptions;

    private @Nullable OnLayoutChangeListener mFullscreenOnLayoutChangeListener;

    private @Nullable FullscreenOptions mPendingFullscreenOptions;

    private @Nullable ActivityTabTabObserver mActiveTabObserver;
    private @Nullable TabModelSelectorTabObserver mTabFullscreenObserver;
    private @Nullable Tab mTab;

    // The tab a same-display fullscreen request was accepted for, until that tab becomes
    // mTabInFullscreen, an exit clears it, or the tab is destroyed. The request wrote
    // FULLSCREEN_OPTIONS on this tab, so an exit-all can clear it even if the active tab changed
    // while the request was parked or deferred. Not set for a cross-display request until its move
    // completes: the move may recreate the activity, and the tab's attributes must survive that.
    private @Nullable Tab mTabPendingFullscreen;

    // The task move that the latest cross-display request is waiting for. While it is set, stopping
    // the activity does not exit fullscreen, as the move may be recreating the activity.
    private @Nullable Promise<Pair<Integer, Rect>> mPendingDisplayMove;
    private final CallbackController mCallbackController = new CallbackController();

    private boolean mDisplayEdgeToEdgeFullscreenToBeExited;
    private boolean mIsInMultiWindowMode;

    private boolean mNotifyOnNextExit;

    // Session state for Browser immersive mode metrics (NavigationsPerSession,
    // TabSwitchesPerSession, ExitReason, SessionDuration, and ExitSnackbarShown in
    // ImmersiveModeMetrics).
    private boolean mIsBrowserImmersiveSessionActive;
    private long mBrowserImmersiveEnterTimeMs;
    private int mImmersiveNavigationsCount;
    private int mImmersiveTabSwitchesCount;
    private @Nullable @ImmersiveModeExitReason Integer mPendingImmersiveExitReason;
    private boolean mHasShownInitialImmersiveSnackbar;

    // Current ContentView. Updates when active tab is switched or WebContents is swapped
    // in the current Tab.
    private @Nullable ContentView mContentView;

    private FullscreenManagerDelegate mFullscreenManagerDelegate;

    // Held while this handler keeps the status bar hidden for fullscreen, so that the window's
    // InsetObserver does not take the hidden status bar for another window's doing when this
    // window is unfocused. Keeps the observer the token was acquired from, so that it is released
    // there.
    private @Nullable InsetObserver mStatusBarHiddenInsetObserver;
    private int mStatusBarHiddenToken = TokenHolder.INVALID_TOKEN;

    protected @Nullable ContentView getContentView() {
        return mContentView;
    }

    /**
     * Update the current content view that can be shown in fullscreen mode, e.g. when the active
     * tab is switched or when web contents are swapped in the current Tab.
     *
     * @param contentView The new content view.
     */
    protected void setContentView(@Nullable ContentView contentView) {
        mContentView = contentView;
    }

    // This static inner class holds a WeakReference to the outer object, to avoid triggering the
    // lint HandlerLeak warning.
    private static class FullscreenHandler extends Handler {
        private final WeakReference<FullscreenHtmlApiHandlerBase> mFullscreenHtmlApiHandler;

        public FullscreenHandler(FullscreenHtmlApiHandlerBase fullscreenHtmlApiHandlerBase) {
            mFullscreenHtmlApiHandler = new WeakReference<>(fullscreenHtmlApiHandlerBase);
        }

        @Override
        public void handleMessage(Message msg) {
            if (msg == null) return;
            FullscreenHtmlApiHandlerBase fullscreenHtmlApiHandlerBase =
                    mFullscreenHtmlApiHandler.get();
            if (fullscreenHtmlApiHandlerBase == null) return;

            final WebContents webContents = fullscreenHtmlApiHandlerBase.mWebContentsInFullscreen;
            if (webContents == null) return;

            final View contentView = fullscreenHtmlApiHandlerBase.mContentViewInFullscreen;
            if (contentView == null) return;

            switch (msg.what) {
                case MSG_ID_SET_VISIBILITY_FOR_SYSTEM_BARS:
                    {
                        assert fullscreenHtmlApiHandlerBase.getPersistentFullscreenMode()
                                : "Calling after we exited fullscreen";
                        assert fullscreenHtmlApiHandlerBase.mFullscreenOptions != null;

                        if (!fullscreenHtmlApiHandlerBase.hasDesiredStateForSystemBars(
                                contentView, fullscreenHtmlApiHandlerBase.mFullscreenOptions)) {
                            fullscreenHtmlApiHandlerBase.hideSystemBars(
                                    contentView, fullscreenHtmlApiHandlerBase.mFullscreenOptions);
                            if (DEBUG_LOGS) {
                                fullscreenHtmlApiHandlerBase.logHandleMessageHideSystemBars(
                                        contentView);
                            }
                        }

                        if (!fullscreenHtmlApiHandlerBase.isLayoutFullscreen(contentView)) return;

                        // Trigger an update to unset layout fullscreen mode once the view has been
                        // laid out after this system UI update.  Without clearing this flag, the
                        // keyboard appearing will not trigger a relayout of the contents, which
                        // prevents updating the overdraw amount to the renderer.
                        contentView.addOnLayoutChangeListener(
                                new OnLayoutChangeListener() {
                                    @Override
                                    public void onLayoutChange(
                                            View v,
                                            int left,
                                            int top,
                                            int right,
                                            int bottom,
                                            int oldLeft,
                                            int oldTop,
                                            int oldRight,
                                            int oldBottom) {
                                        sendEmptyMessageDelayed(
                                                MSG_ID_UNSET_FULLSCREEN_LAYOUT,
                                                CLEAR_LAYOUT_FULLSCREEN_DELAY_MS);
                                        contentView.removeOnLayoutChangeListener(this);
                                    }
                                });

                        ViewUtils.requestLayout(
                                contentView,
                                "FullscreenHtmlApiHandler.FullscreenHandler.handleMessage");
                        break;
                    }
                case MSG_ID_UNSET_FULLSCREEN_LAYOUT:
                    {
                        // Change this assert to simply ignoring the message to work around
                        // https://crbug.com/41102815
                        // TODO(aberent): Fix bug assert getPersistentFullscreenMode() : "Calling
                        // after we exited fullscreen";
                        if (!fullscreenHtmlApiHandlerBase.getPersistentFullscreenMode()) return;
                        fullscreenHtmlApiHandlerBase.unsetLayoutFullscreen(contentView);
                        if (DEBUG_LOGS) {
                            fullscreenHtmlApiHandlerBase.logHandlerUnsetFullscreenLayout(
                                    contentView);
                        }
                        fullscreenHtmlApiHandlerBase.unsetTranslucentStatusBar();
                        break;
                    }
                default:
                    assert false : "Unexpected message for ID: " + msg.what;
                    break;
            }
        }
    }

    // Activity#requestFullscreenMode() wraps its callback in a binder object that it sends to
    // system_server. That object keeps the callback reachable until system_server releases it,
    // which can be long after the Activity is destroyed. The callbacks below therefore hold the
    // handler, and through it the Activity, only weakly.

    /** Records whether entering the Activity fullscreen mode changed the windowing mode. */
    @RequiresApi(Build.VERSION_CODES.UPSIDE_DOWN_CAKE)
    private static class EnterActivityFullscreenCallback
            implements OutcomeReceiver<@Nullable Void, Throwable> {
        private final WeakReference<FullscreenHtmlApiHandlerBase> mHandler;

        EnterActivityFullscreenCallback(FullscreenHtmlApiHandlerBase handler) {
            mHandler = new WeakReference<>(handler);
        }

        @Override
        public void onResult(@Nullable Void unused) {
            FullscreenHtmlApiHandlerBase handler = mHandler.get();
            if (handler == null) return;
            // Mark that the Window mode was changed during the fullscreen transition. It needs to
            // be reverted on exit.
            handler.mDisplayEdgeToEdgeFullscreenToBeExited = true;
        }

        @Override
        public void onError(Throwable error) {
            FullscreenHtmlApiHandlerBase handler = mHandler.get();
            if (handler == null) return;
            // There is nothing to be done in case of failed transition to fullscreen mode. It can
            // happen when in split screen or already in fullscreen mode.
            handler.mDisplayEdgeToEdgeFullscreenToBeExited = false;
        }
    }

    /** Moves the task back to where it was before a fullscreen request on another display. */
    @RequiresApi(Build.VERSION_CODES.UPSIDE_DOWN_CAKE)
    private static class ReturnToStartPositionCallback
            implements OutcomeReceiver<@Nullable Void, Throwable> {
        private final WeakReference<FullscreenHtmlApiHandlerBase> mHandler;
        private final Pair<Long, @Nullable Rect> mStartPosition;

        ReturnToStartPositionCallback(
                FullscreenHtmlApiHandlerBase handler, Pair<Long, @Nullable Rect> startPosition) {
            mHandler = new WeakReference<>(handler);
            mStartPosition = startPosition;
        }

        @Override
        public void onResult(@Nullable Void unused) {
            FullscreenHtmlApiHandlerBase handler = mHandler.get();
            if (handler == null) return;
            handler.tryToMoveTaskTo(mStartPosition.first, mStartPosition.second);
        }
    }

    class FullscreenMultiWindowModeObserver
            implements MultiWindowModeStateDispatcher.MultiWindowModeObserver {
        @Override
        public void onMultiWindowModeChanged(boolean isInMultiWindowMode) {
            mIsInMultiWindowMode = isInMultiWindowMode;
        }
    }

    /**
     * Constructs the handler that will manage the UI transitions from the HTML fullscreen API.
     *
     * @param activity The activity that supports fullscreen.
     * @param areControlsHidden Supplier of a flag indicating if browser controls are hidden.
     * @param exitFullscreenOnStop Whether fullscreen mode should exit on stop - should be true for
     *     Activities that are not always fullscreen.
     * @param multiWindowDispatcher multi window mode observer allows to exit fullscreen when user
     *     drag the window out of edge-to-edge fullscreen
     */
    public FullscreenHtmlApiHandlerBase(
            Activity activity,
            NonNullObservableSupplier<Boolean> areControlsHidden,
            boolean exitFullscreenOnStop,
            MultiWindowModeStateDispatcher multiWindowDispatcher) {
        mActivity = activity;
        mAreControlsHidden = areControlsHidden;
        mAreControlsHidden.addSyncObserverAndPostIfNonNull(
                this::maybeEnterFullscreenFromPendingState);

        mFullscreenManagerDelegate =
                (@Nullable Tab tab) -> {
                    if (tab == null) {
                        exitPersistentFullscreenMode();
                    } else {
                        FullscreenHtmlApiHandlerBase.this.onExitFullscreen(tab);
                    }
                };

        mHandler = new FullscreenHandler(this);

        mExitFullscreenOnStop = exitFullscreenOnStop;

        FullscreenMultiWindowModeObserver multiWindowModeObserver =
                new FullscreenMultiWindowModeObserver();
        multiWindowDispatcher.addObserver(multiWindowModeObserver);
    }

    /**
     * Initialize the FullscreeHtmlApiHandler.
     *
     * @param activityTabProvider Provider of the current activity tab.
     * @param modelSelector The tab model selector that will be monitored for tab changes.
     */
    void initialize(ActivityTabProvider activityTabProvider, TabModelSelector modelSelector) {
        ApplicationStatus.registerStateListenerForActivity(this, mActivity);

        ApplicationStatus.registerWindowFocusChangedListener(this);
        mActiveTabObserver =
                new ActivityTabTabObserver(activityTabProvider) {
                    @Override
                    protected void onObservingDifferentTab(@Nullable Tab tab) {
                        mTab = tab;
                        setContentView(tab != null ? tab.getContentView() : null);
                        if (tab != null) {
                            updateMultiTouchZoomSupport(!getPersistentFullscreenMode());
                            updateActiveTabForPersistentFullscreen(tab);
                        }
                    }
                };

        mTabFullscreenObserver =
                new TabModelSelectorTabObserver(modelSelector) {
                    @Override
                    public void onContentChanged(Tab tab) {
                        setContentView(tab.getContentView());
                        // Ignore content updates from background tabs.
                        if (tab == mTab) {
                            updateActiveTabForPersistentFullscreen(tab);
                        }
                    }

                    @Override
                    public void onHidden(Tab tab, @TabHidingType int reason) {
                        if (reason == TabHidingType.ACTIVITY_HIDDEN
                                && isPersistentImmersiveModeEnabled()
                                && mActivity.isChangingConfigurations()
                                && mIsBrowserImmersiveSessionActive) {
                            // Keep browser immersive mode intact when ChromeActivity#onStop hides
                            // the tab during a configuration-change Activity recreation without tab
                            // reparenting.
                            return;
                        }
                        mPendingDisplayMove = null;
                        // FullscreenManagerDelegate#onExitFullscreen exits all fullscreen modes
                        // (including browser immersive mode) when given `null`, whereas passing a
                        // non-null `tab` only exits tab-initiated fullscreen for that tab. On tab
                        // switches, pass `tab` so browser immersive mode remains active.
                        boolean isTabSwitch = reason == TabHidingType.CHANGED_TABS;
                        boolean keepBrowserImmersive =
                                isPersistentImmersiveModeEnabled() && isTabSwitch;
                        if (keepBrowserImmersive) {
                            mFullscreenManagerDelegate.onExitFullscreen(tab);
                            // Tab Switches per Session: Count all tab switches
                            // (TabHidingType.CHANGED_TABS) that occur while remaining in a Browser
                            // immersive mode session (does not differentiate between Ctrl + Tab,
                            // Ctrl + T, Ctrl + W, etc.).
                            if (mIsBrowserImmersiveSessionActive
                                    && getPersistentFullscreenMode()
                                    && modelSelector.getCurrentModel().getCount() > 0) {
                                mImmersiveTabSwitchesCount++;
                            }
                        } else {
                            if (reason == TabHidingType.ACTIVITY_HIDDEN) {
                                setPendingBrowserImmersiveExitReasonIfUnset(
                                        ImmersiveModeExitReason.ACTIVITY_HIDDEN_OR_DESTROYED);
                            }
                            mFullscreenManagerDelegate.onExitFullscreen(null);
                            clearPendingBrowserImmersiveExitReason();
                        }
                    }

                    @Override
                    protected void onTabUnregistered(Tab tab) {
                        // A tab that left this window belongs to its new owner: stop tracking it
                        // and keep its display attributes. Drop its deferred enter, though: that
                        // runnable is bound to this handler, and the new window would run it here.
                        setEnterFullscreenRunnable(tab, null);
                        if (tab == mTabPendingFullscreen) mTabPendingFullscreen = null;
                    }

                    @Override
                    public void onDestroyed(Tab tab) {
                        if (tab == mTabPendingFullscreen) mTabPendingFullscreen = null;
                        if (tab == mTabInFullscreen) {
                            mFullscreenManagerDelegate.onExitFullscreen(tab);
                        }
                    }

                    @Override
                    public void onDidFinishNavigationInPrimaryMainFrame(
                            Tab tab, NavigationHandle navigation) {
                        if (!navigation.isSameDocument() && tab == modelSelector.getCurrentTab()) {
                            // The new page did not ask for fullscreen.
                            mPendingDisplayMove = null;
                            mFullscreenManagerDelegate.onExitFullscreen(
                                    isPersistentImmersiveModeEnabled() ? tab : null);
                            if (!isPersistentImmersiveModeEnabled()) return;
                            // Navigations per Session: Count committed cross-document page
                            // navigations that occur while remaining in a Browser immersive mode
                            // session (excluding page reloads via Ctrl + R and New Tab Page loads
                            // such as opening a new tab via Ctrl + T, which is already counted
                            // under TabSwitchesPerSession).
                            if (mIsBrowserImmersiveSessionActive
                                    && getPersistentFullscreenMode()
                                    && navigation.hasCommitted()
                                    && !navigation.isReload()
                                    && !UrlUtilities.isNtpUrl(navigation.getUrl())) {
                                mImmersiveNavigationsCount++;
                            }
                            updateActiveTabForPersistentFullscreen(tab);
                        }
                    }

                    @Override
                    public void onInteractabilityChanged(Tab tab, boolean interactable) {
                        // Compare |tab| with |TabModelSelector#getCurrentTab()| which is a safer
                        // indicator for the active tab than |mTab|, since the invocation order of
                        // ActivityTabTabObserver and TabModelSelectorTabObserver is not explicitly
                        // defined.
                        if (!interactable || tab != modelSelector.getCurrentTab()) return;
                        onTabInteractable(tab);
                    }
                };
    }

    @VisibleForTesting
    void onTabInteractable(Tab tab) {
        Runnable enterFullscreen = getAndClearEnterFullscreenRunnable(tab);
        if (enterFullscreen != null) enterFullscreen.run();
    }

    private static boolean isPersistentImmersiveModeEnabled() {
        return ChromeFeatures.AndroidZoomImmersive.isEnabled();
    }

    private void setTabInFullscreen(@Nullable Tab tab) {
        mTabInFullscreen = tab;
        mWebContentsInFullscreen = tab != null ? tab.getWebContents() : null;
        mContentViewInFullscreen = tab != null ? tab.getContentView() : null;
        // Only stop tracking the pending tab when it is the one that entered.
        if (tab != null && tab == mTabPendingFullscreen) mTabPendingFullscreen = null;
    }

    /**
     * Rebinds the active fullscreen tab references ({@code mTabInFullscreen}, {@code
     * mWebContentsInFullscreen}, and {@code mContentViewInFullscreen}) to the newly active {@code
     * tab} when persistent fullscreen mode stays active across tab switches or navigations.
     */
    private void updateActiveTabForPersistentFullscreen(@Nullable Tab tab) {
        if (!isPersistentImmersiveModeEnabled()) return;
        // If fullscreen entry is still pending (waiting for browser controls to finish hiding),
        // mTabInFullscreen and mFullscreenOptions will still be null even though
        // getPersistentFullscreenMode() is true.
        if (!getPersistentFullscreenMode()
                || mTabInFullscreen == null
                || mFullscreenOptions == null
                || tab == null) {
            return;
        }
        WebContents webContents = tab.getWebContents();
        View contentView = tab.getContentView();
        if (webContents == null || contentView == null) return;

        moveFullscreenStartingPositionAndOptions(mTabInFullscreen, tab, mFullscreenOptions);
        setTabInFullscreen(tab);
        // Re-apply hidden system bars immediately on the newly active tab's ContentView (rather
        // than waiting for the 200ms delayed FullscreenHtmlApiHandlerCompat#onApplyWindowInsets
        // callback) so the desktop caption bar does not briefly appear and trigger a fullscreen
        // exit via AppHeaderCoordinator -> ExclusiveAccessManager#onDesktopWindowingModeChanged.
        if (!hasDesiredStateForSystemBars(contentView, mFullscreenOptions)) {
            hideSystemBars(contentView, mFullscreenOptions);
        }
    }

    @Override
    public void addObserver(FullscreenManager.Observer observer) {
        mObservers.addObserver(observer);
    }

    @Override
    public void removeObserver(FullscreenManager.Observer observer) {
        mObservers.removeObserver(observer);
    }

    @Override
    public void onEnterFullscreen(Tab tab, FullscreenOptions options) {
        if (shouldSkipEnterFullscreenRequest(options)) return;
        boolean sameDisplay = isSameDisplay(options);
        // Record the display for the popup security check. The request may name no display
        // or one it can't move to, so use the window's display rather than the requested one.
        long displayId = sameDisplay ? getCurrentDisplayId() : options.displayId;
        // A new request supersedes a different tab's pending one: clear that tab's attributes so
        // they do not outlive its request, and cancel its deferred enter if it has one. A
        // superseded parked request can still enter; enterFullscreen() then records the display
        // again.
        if (mTabPendingFullscreen != null && mTabPendingFullscreen != tab) {
            clearFullscreenAttributes(mTabPendingFullscreen);
        }
        mTabPendingFullscreen = null;
        mPendingDisplayMove = null;
        setFullscreenOptions(tab, options, displayId);
        if (sameDisplay && displayId != INVALID_DISPLAY && tab != mTabInFullscreen) {
            mTabPendingFullscreen = tab;
        }
        // If enabling fullscreen while the tab is not interactable, fullscreen
        // will be delayed until the tab is interactable.
        Runnable r =
                () -> {
                    enterPersistentFullscreenMode(options);
                    destroySelectActionMode(tab);
                    setEnterFullscreenRunnable(tab, null);
                    for (Observer observer : mObservers) {
                        observer.onEnterFullscreen(tab, options);
                    }
                };

        if (sameDisplay) {
            ensureTaskMovedToFront();
            if (tab.isUserInteractable()) {
                r.run();
            } else {
                setEnterFullscreenRunnable(tab, r);
            }
        } else {
            enterFullscreenOnAnotherDisplay(tab, options);
        }
    }

    private boolean isSameDisplay(FullscreenOptions options) {
        if (isWindowMoveAvailable()) {
            return options.displayId == INVALID_DISPLAY
                    || options.displayId == getCurrentDisplayId();
        }
        return true;
    }

    private long getCurrentDisplayId() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R) {
            return INVALID_DISPLAY;
        }
        Display display = mActivity.getDisplay();
        return display != null ? display.getDisplayId() : INVALID_DISPLAY;
    }

    private void enterFullscreenOnAnotherDisplay(Tab tab, FullscreenOptions options) {
        assert isWindowMoveAvailable()
                : "Trying to enter full screen on another display with not supported feature";

        // Storing the starting position needed for rollback on fullscreen exit.
        storeFullscreenStartingPosition(tab);

        // Activity.moveTaskTo requires valid target boundaries to be set, we are using the target
        // display size.
        DisplayManager displayManager =
                (DisplayManager) mActivity.getSystemService(Context.DISPLAY_SERVICE);
        Display display = displayManager.getDisplay((int) options.displayId);
        Rect targetBounds = new Rect();
        display.getRectSize(targetBounds);

        Promise<Pair<Integer, Rect>> move = tryToMoveTaskTo(options.displayId, targetBounds);
        mPendingDisplayMove = move;
        move.then(
                mCallbackController.makeCancelable(_ -> onTaskMoved(move, tab, options)),
                mCallbackController.makeCancelable(
                        _ -> {
                            if (move == mPendingDisplayMove) mPendingDisplayMove = null;
                        }));
    }

    /**
     * Enters fullscreen after the task moved to another display, unless the move recreates the
     * activity, e.g. because the displays differ in density. The new activity enters it then.
     */
    private void onTaskMoved(
            Promise<Pair<Integer, Rect>> move, Tab tab, FullscreenOptions options) {
        if (move != mPendingDisplayMove) return;
        // The activity is being recreated if its tabs are detached. Keep mPendingDisplayMove set
        // then, so that stopping this activity does not exit fullscreen.
        if (tab.isDetachedFromActivity()) return;
        mPendingDisplayMove = null;
        if (tab != mTab) return;
        // The window is on the requested display now, so enter fullscreen where it is.
        onEnterFullscreen(
                tab,
                new FullscreenOptions(
                        options.showNavigationBar, options.showStatusBar, INVALID_DISPLAY));
    }

    private void storeFullscreenStartingPosition(Tab tab) {
        assert isWindowMoveAvailable();
        Rect currentWindowBounds = null;
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            currentWindowBounds =
                    mActivity.getWindowManager().getCurrentWindowMetrics().getBounds();
        }
        Pair<Long, @Nullable Rect> startPosition =
                new Pair<>(getCurrentDisplayId(), currentWindowBounds);
        TabAttributes.from(tab).set(TabAttributeKeys.FULLSCREEN_START_POSITION, startPosition);
    }

    /**
     * Records on the tab the display it is, or is about to be, fullscreen on, which the popup
     * security check reads. Clears the attribute instead if the display is unknown, so that a
     * display from an earlier session is not left behind. Stores a copy of {@code options}, since
     * the handler marks parked options canceled.
     */
    private static void setFullscreenOptions(Tab tab, FullscreenOptions options, long displayId) {
        TabAttributes attrs = TabAttributes.from(tab);
        if (displayId == INVALID_DISPLAY) {
            attrs.clear(TabAttributeKeys.FULLSCREEN_OPTIONS);
            return;
        }
        attrs.set(
                TabAttributeKeys.FULLSCREEN_OPTIONS,
                new FullscreenOptions(options.showNavigationBar, options.showStatusBar, displayId));
    }

    /**
     * Clears the fullscreen state stored on {@code tab}: its start position, its display and its
     * deferred enter, if any.
     */
    private void clearFullscreenAttributes(@Nullable Tab tab) {
        if (tab == null) return; // There is no Tab
        if (tab.isDestroyed()) return; // Tab is already destroyed and we cannot clear it
        TabAttributes attrs = TabAttributes.from(tab);
        attrs.clear(TabAttributeKeys.FULLSCREEN_START_POSITION);
        attrs.clear(TabAttributeKeys.FULLSCREEN_OPTIONS);
        attrs.clear(TabAttributeKeys.ENTER_FULLSCREEN);
    }

    /**
     * Moves the fullscreen attributes to the tab that takes over a persistent fullscreen session,
     * so they stay on the tab an exit will clear. The display is resolved again rather than copied:
     * the session is in this activity's window, whatever {@code from} holds.
     */
    private void moveFullscreenStartingPositionAndOptions(
            Tab from, Tab to, FullscreenOptions sessionOptions) {
        if (from == to || to.isDestroyed()) return;
        setFullscreenOptions(to, sessionOptions, getCurrentDisplayId());
        if (from.isDestroyed()) return;
        Pair<Long, @Nullable Rect> startPosition =
                TabAttributes.from(from).get(TabAttributeKeys.FULLSCREEN_START_POSITION);
        if (startPosition != null) {
            TabAttributes.from(to).set(TabAttributeKeys.FULLSCREEN_START_POSITION, startPosition);
        }
        clearFullscreenAttributes(from);
    }

    private Promise<Pair<Integer, Rect>> tryToMoveTaskTo(long displayId, Rect targetBounds) {
        final ActivityManager.AppTask appTask =
                AndroidTaskUtils.getAppTaskFromId(mActivity, mActivity.getTaskId());
        if (appTask == null) {
            return Promise.rejected();
        }

        // TODO(crbug.com/441031399): Right now we do not handle failed window moves. Maybe we
        // should trace the statistics here.
        return AndroidTaskUtils.moveTaskToWithPromise(appTask, (int) displayId, targetBounds);
    }

    private void ensureTaskMovedToFront() {
        if (!isWindowMoveAvailable()) return;
        // When using Task.moveTaskTo to another display the Task may not keep the focus and as so
        // would not be able to request display edge to edge fullscreen mode on the new display. To
        // work around this issue we are moving the task to the front on the new display.
        // Should do nothing when Task was not moved.
        final ActivityManager.AppTask appTask =
                AndroidTaskUtils.getAppTaskFromId(mActivity, mActivity.getTaskId());
        if (appTask != null) {
            appTask.moveToFront();
        }
    }

    private boolean shouldSkipEnterFullscreenRequest(FullscreenOptions options) {
        // Do not process the request again if we're already in fullscreen mode and the request
        // with the same option (could be in pending state) is received.
        return getPersistentFullscreenMode()
                && (ObjectsCompat.equals(mFullscreenOptions, options)
                        || ObjectsCompat.equals(mPendingFullscreenOptions, options));
    }

    @Override
    public void onExitFullscreen(Tab tab) {
        if (tab != mTab && tab != mTabInFullscreen) {
            // This handler is not tracking the tab, but its fullscreen state must not outlive
            // the exit.
            clearFullscreenAttributes(tab);
            if (tab == mTabPendingFullscreen) mTabPendingFullscreen = null;
            return;
        }
        boolean wasInPersistentFullscreenMode = getPersistentFullscreenMode();
        exitPersistentFullscreenMode();
        if (wasInPersistentFullscreenMode || mNotifyOnNextExit) {
            mNotifyOnNextExit = false;
            for (FullscreenManager.Observer observer : mObservers) {
                observer.onExitFullscreen(tab);
            }
        }
    }

    private boolean isDisplayEdgeToEdgeFullscreenFeatureEnabledOn2DDevice() {
        // Disable edge-to-edge fullscreen on XR devices, as immersive XR screens have no physical
        // edges.
        return ChromeFeatureList.isEnabled(ChromeFeatureList.DISPLAY_EDGE_TO_EDGE_FULLSCREEN)
                && DeviceClassManager.enableFullscreen();
    }

    @ChecksSdkIntAtLeast(api = Build.VERSION_CODES.CINNAMON_BUN)
    private static boolean isWindowMoveAvailable() {
        return ChromeFeatureList.isEnabled(
                        ChromeFeatureList.ENABLE_FULLSCREEN_TO_ANY_SCREEN_ANDROID)
                && Build.VERSION.SDK_INT >= Build.VERSION_CODES.CINNAMON_BUN;
    }

    /**
     * @see GestureListenerManager#updateMultiTouchZoomSupport(boolean).
     */
    @VisibleForTesting
    protected void updateMultiTouchZoomSupport(boolean enable) {
        if (mTab == null || mTab.isHidden()) return;
        WebContents webContents = mTab.getWebContents();
        if (webContents != null) {
            GestureListenerManager manager = GestureListenerManager.fromWebContents(webContents);
            if (manager != null) manager.updateMultiTouchZoomSupport(enable);
        }
    }

    @VisibleForTesting
    SelectionPopupController getSelectionPopupController(WebContents webContents) {
        return SelectionPopupController.fromWebContents(webContents);
    }

    @VisibleForTesting
    /* package */ void destroySelectActionMode(Tab tab) {
        WebContents webContents = tab.getWebContents();
        if (webContents != null) {
            SelectionPopupController controller = getSelectionPopupController(webContents);
            controller.destroySelectActionMode();
            // Defensive guard: dismiss any open web-content popups (e.g., HTML <select> dropdowns)
            // and selection dropdown menus (e.g., right-click text-selection menu) so they cannot
            // remain floating over fullscreen if fullscreen is entered without an outside tap.
            if (ChromeFeatures.AndroidZoomImmersive.isEnabled()) {
                controller.getActionModeCallbackHelper().dismissMenu();
                controller.hidePopupsAndPreserveSelection();
            }
        }
    }

    private void setEnterFullscreenRunnable(@Nullable Tab tab, @Nullable Runnable runnable) {
        if (tab == null || tab.isDestroyed()) return;
        TabAttributes attrs = TabAttributes.from(tab);
        if (runnable == null) {
            attrs.clear(TabAttributeKeys.ENTER_FULLSCREEN);
        } else {
            attrs.set(TabAttributeKeys.ENTER_FULLSCREEN, runnable);
        }
    }

    private @Nullable Runnable getAndClearEnterFullscreenRunnable(Tab tab) {
        Runnable r =
                tab != null ? TabAttributes.from(tab).get(TabAttributeKeys.ENTER_FULLSCREEN) : null;
        if (r != null) setEnterFullscreenRunnable(tab, null);
        return r;
    }

    /**
     * Enters persistent fullscreen mode. In this mode, the browser controls will be permanently
     * hidden until this mode is exited.
     *
     * @param options Options to choose mode of fullscreen.
     */
    private void enterPersistentFullscreenMode(FullscreenOptions options) {
        if (!shouldSkipEnterFullscreenRequest(options)) {
            // Skip requesting Activity fullscreen if mDisplayEdgeToEdgeFullscreenToBeExited was
            // already restored across Activity recreation: the Android window is already
            // fullscreen, so requesting Activity.FULLSCREEN_MODE_REQUEST_ENTER again would fail
            // with onError() and reset mDisplayEdgeToEdgeFullscreenToBeExited back to false.
            if (isDisplayEdgeToEdgeFullscreenFeatureEnabledOn2DDevice()
                    && !mDisplayEdgeToEdgeFullscreenToBeExited) {
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
                    maybeEnterActivityFullscreenMode(new EnterActivityFullscreenCallback(this));
                }
            }
            mPersistentModeSupplier.set(true);
            mNotifyOnNextExit = true;
            if (mAreControlsHidden.get()) {
                // The browser controls are currently hidden.
                assert mTab != null;
                enterFullscreen(mTab, options);
            } else {
                // We should hide browser controls first.
                mPendingFullscreenOptions = options;
            }
        }
        updateMultiTouchZoomSupport(false);
    }

    /**
     * Enter fullscreen if there was a pending request due to browser controls yet to be hidden.
     * @param controlsHidden {@code true} if the controls are now hidden.
     */
    private void maybeEnterFullscreenFromPendingState(boolean controlsHidden) {
        if (!controlsHidden || mTab == null) return;
        if (mPendingFullscreenOptions != null) {
            if (mPendingFullscreenOptions.canceled()) {
                // Restore browser controls if the fullscreen process got canceled.
                TabBrowserControlsConstraintsHelper.update(mTab, BrowserControlsState.SHOWN, true);
            } else {
                enterFullscreen(mTab, mPendingFullscreenOptions);
            }
            mPendingFullscreenOptions = null;
        }
    }

    /**
     * Marks the start of a Browser immersive mode session and resets the per-session navigation,
     * tab-switch, exit-reason, snackbar, and duration state for {@link ImmersiveModeMetrics}.
     */
    @Override
    public void onEnterBrowserImmersiveMode() {
        mIsBrowserImmersiveSessionActive = true;
        mBrowserImmersiveEnterTimeMs = TimeUtils.elapsedRealtimeMillis();
        mImmersiveNavigationsCount = 0;
        mImmersiveTabSwitchesCount = 0;
        mPendingImmersiveExitReason = null;
        mHasShownInitialImmersiveSnackbar = false;
    }

    @Override
    public void setPendingBrowserImmersiveExitReasonIfUnset(
            @ImmersiveModeExitReason int exitReason) {
        if (!mIsBrowserImmersiveSessionActive) return;
        if (mPendingImmersiveExitReason == null) {
            mPendingImmersiveExitReason = exitReason;
        }
    }

    @Override
    public void clearPendingBrowserImmersiveExitReason() {
        mPendingImmersiveExitReason = null;
    }

    @Override
    public void onBrowserFullscreenSnackbarShown() {
        if (!mIsBrowserImmersiveSessionActive) return;
        if (!mHasShownInitialImmersiveSnackbar) {
            mHasShownInitialImmersiveSnackbar = true;
            ImmersiveModeMetrics.recordExitSnackbarShown(
                    ImmersiveModeExitSnackbarShown.INITIAL_ENTRY);
        } else {
            ImmersiveModeMetrics.recordExitSnackbarShown(
                    ImmersiveModeExitSnackbarShown.RETRIGGERED);
        }
    }

    @Override
    public boolean shouldRestoreDesktopWindowOnExit() {
        return mDisplayEdgeToEdgeFullscreenToBeExited;
    }

    @Override
    public void setRestoreDesktopWindowOnExit(boolean restoreOnExit) {
        mDisplayEdgeToEdgeFullscreenToBeExited = restoreOnExit;
    }

    @Override
    public void exitPersistentFullscreenMode() {
        mPendingDisplayMove = null;
        // Return to the original starting position and bounds if the fullscreen was opening on
        // another display.
        returnFromTargetScreenIfNeeded();
        // Clearing all per-tab fullscreen state
        clearFullscreenAttributes(mTabInFullscreen);
        clearFullscreenAttributes(mTab);
        clearFullscreenAttributes(mTabPendingFullscreen);
        mTabPendingFullscreen = null;

        // Exit window edge to edge fullscreen mode only if element fullscreen mode was triggered
        // when the window was in free form mode. This prevent exiting window fullscreen mode when
        // user requested it independently.
        if (mDisplayEdgeToEdgeFullscreenToBeExited) {
            maybeExitActivityFullscreenMode(null);
            mDisplayEdgeToEdgeFullscreenToBeExited = false;
        }

        if (getPersistentFullscreenMode()) {
            mPersistentModeSupplier.set(false);
            // Navigations per Session, Tab Switches per Session, Exit Reason, and Session
            // Duration: Emit session histograms once when exiting a Browser immersive mode
            // session.
            if (mIsBrowserImmersiveSessionActive) {
                long durationMs =
                        Math.max(
                                0,
                                TimeUtils.elapsedRealtimeMillis() - mBrowserImmersiveEnterTimeMs);
                @ImmersiveModeExitReason
                int exitReason =
                        mPendingImmersiveExitReason != null
                                ? mPendingImmersiveExitReason
                                : ImmersiveModeExitReason.OTHER;
                ImmersiveModeMetrics.recordSessionMetrics(
                        mImmersiveNavigationsCount,
                        mImmersiveTabSwitchesCount,
                        durationMs,
                        exitReason);
                mIsBrowserImmersiveSessionActive = false;
                mImmersiveNavigationsCount = 0;
                mImmersiveTabSwitchesCount = 0;
                mPendingImmersiveExitReason = null;
                mHasShownInitialImmersiveSnackbar = false;
            }

            if (mWebContentsInFullscreen != null && mTabInFullscreen != null) {
                // mContentViewInFullscreen is non-null, since mWebContentsInFullscreen is non-null
                assumeNonNull(mContentViewInFullscreen);
                exitFullscreen(mWebContentsInFullscreen, mContentViewInFullscreen);
            } else {
                if (mPendingFullscreenOptions != null) mPendingFullscreenOptions.setCanceled();
                if (mAreControlsHidden.get()) {
                    TabBrowserControlsConstraintsHelper.update(
                            mTab, BrowserControlsState.SHOWN, true);
                }
            }
            setTabInFullscreen(null);
            mFullscreenOptions = null;
        }
        releaseStatusBarHiddenToken();
        updateMultiTouchZoomSupport(true);
    }

    @SuppressWarnings("NewApi")
    private void returnFromTargetScreenIfNeeded() {
        if (mTabInFullscreen == null
                || mTabInFullscreen.isDestroyed()
                || !isWindowMoveAvailable()) {
            return;
        }

        Pair<Long, @Nullable Rect> homeAttrs =
                TabAttributes.from(mTabInFullscreen)
                        .get(TabAttributeKeys.FULLSCREEN_START_POSITION);
        clearFullscreenAttributes(mTabInFullscreen);

        if (homeAttrs != null) {
            // Exiting fullscreen requires window to be focused. When exiting fullscreen as the
            // result of action in another window, e.g. closing Presenter Notes window in Slides,
            // window is not focused, as the last action was performed on another display. To allow
            // fullscreen exit in that scenario, we are moving window to the front.
            ensureTaskMovedToFront();
            maybeExitActivityFullscreenMode(new ReturnToStartPositionCallback(this, homeAttrs));
        }
    }

    @Override
    public boolean getPersistentFullscreenMode() {
        Boolean value = mPersistentModeSupplier.get();
        assert value != null;
        return value;
    }

    /**
     * @return An observable supplier that determines whether the app is in persistent fullscreen
     *     mode.
     */
    @Override
    public NonNullObservableSupplier<Boolean> getPersistentFullscreenModeSupplier() {
        return mPersistentModeSupplier;
    }

    private void exitFullscreen(WebContents webContents, View contentView) {
        mHandler.removeMessages(MSG_ID_SET_VISIBILITY_FOR_SYSTEM_BARS);
        mHandler.removeMessages(MSG_ID_UNSET_FULLSCREEN_LAYOUT);

        unsetTranslucentStatusBar();
        showSystemBars(contentView);
        if (DEBUG_LOGS) logExitFullscreen(contentView);
        resetExitFullscreenLayoutChangeListener(contentView);
        if (webContents != null && !webContents.isDestroyed()) webContents.exitFullscreen();

        // Often - when edge to edge is enabled, or when we are in multi window
        //  mode, or on automotive devices that never hide system bars - onLayoutChange doesn't
        // trigger, which results in not showing the browser controls
        //  when we're supposed to, and also messes up the viewport and toolbar.
        ViewUtils.requestLayout(contentView, "FullscreenHtmlApiHandler.exitFullScreen");
    }

    private void resetExitFullscreenLayoutChangeListener(View contentView) {
        if (mFullscreenOnLayoutChangeListener != null) {
            contentView.removeOnLayoutChangeListener(mFullscreenOnLayoutChangeListener);
        }
        mFullscreenOnLayoutChangeListener =
                (_, _, _, _, _, _, _, _, _) -> {
                    // At this point, browser controls are hidden.
                    TabBrowserControlsConstraintsHelper.update(
                            mTab, BrowserControlsState.SHOWN, true);
                    if (mFullscreenOnLayoutChangeListener != null) {
                        contentView.removeOnLayoutChangeListener(mFullscreenOnLayoutChangeListener);
                    }
                };
        contentView.addOnLayoutChangeListener(mFullscreenOnLayoutChangeListener);
    }

    private boolean isAlreadyInFullscreenOrNavigationHidden(View contentView) {
        return isStatusBarHidden(contentView) || isNavigationBarHidden(contentView);
    }

    private boolean hasDesiredStateForSystemBars(View contentView, FullscreenOptions options) {
        assert options != null;

        boolean shouldDisplayStatusBar = options.showStatusBar;
        boolean shouldDisplayNavigationBar = options.showNavigationBar;

        if (shouldDisplayStatusBar == isStatusBarHidden(contentView)) return false;
        if (shouldDisplayNavigationBar == isNavigationBarHidden(contentView)) return false;

        return true;
    }

    /**
     * Handles hiding the system UI components to allow the content to take up the full screen.
     *
     * @param tab The tab that is entering fullscreen.
     */
    private void enterFullscreen(final Tab tab, FullscreenOptions options) {
        assert !(options.showNavigationBar && options.showStatusBar)
                : "Cannot enter fullscreen with both status and navigation bars visible!";

        if (DEBUG_LOGS) logEnterFullscreenOptions(options);
        WebContents webContents = tab.getWebContents();
        if (webContents == null) return;
        mFullscreenOptions = options;
        // Declare the status bar hidden by Chrome before any of the system bar calls below.
        if (options.showStatusBar) {
            releaseStatusBarHiddenToken();
        } else {
            acquireStatusBarHiddenToken(tab);
        }
        final View contentView = tab.getContentView();
        assert contentView != null;
        if (isAlreadyInFullscreenOrNavigationHidden(contentView)) {
            // mTabInFullscreen is the authoritative source of truth for whether Chrome is in
            // fullscreen mode, and is only set to the current tab at the end of this method.
            // When enterFullscreen is first called from normal browsing (mTabInFullscreen == null),
            // root window insets can be uninitialized and report system bars as hidden/0-height.
            // This causes isAlreadyInFullscreenOrNavigationHidden and hasDesiredStateForSystemBars
            // to return true.
            // If we returned early without checking mTabInFullscreen != null, the fullscreen
            // transition would be aborted: mTabInFullscreen would remain null, system bars would
            // not be requested to hide, and observers/toasts would never trigger.
            // Early return is only valid when already in fullscreen (mTabInFullscreen != null) and
            // the system bars already match the requested options.
            if (hasDesiredStateForSystemBars(contentView, mFullscreenOptions)
                    && mTabInFullscreen != null) {
                return;
            }

            resetEnterFullscreenLayoutChangeListener(contentView);
            adjustSystemBarsInFullscreenMode(contentView, mFullscreenOptions);
        } else if (isLayoutFullscreen(contentView) || isLayoutHidingNavigation(contentView)) {
            resetEnterFullscreenLayoutChangeListener(contentView);
            hideSystemBars(contentView, mFullscreenOptions);
        } else {
            // To avoid a double layout that is caused by the system when just hiding
            // the status bar set the status bar as translucent immediately. This causes
            // it not to take up space so the layout is stable. (See https://crbug.com/40615255).
            // Do not do this in multi-window mode or if the system bars can't be dismissed (i.e.
            // on some automotive devices), since the status bar will be forced to always stay
            // visible.
            if (!mFullscreenOptions.showStatusBar && !mIsInMultiWindowMode) {
                if (!DeviceInfo.isAutomotive()) {
                    setTranslucentStatusBar();
                }
            }

            resetEnterFullscreenLayoutChangeListener(contentView);
            if (!mFullscreenOptions.showNavigationBar) hideNavigationBar(contentView);
            if (!mFullscreenOptions.showStatusBar) setLayoutFullscreen(contentView);
        }

        if (DEBUG_LOGS) logEnterFullscreen(contentView);

        // Request a layout so the updated system visibility takes affect.
        // The flow will continue in the handler of MSG_ID_UNSET_FULLSCREEN_LAYOUT message.
        ViewUtils.requestLayout(contentView, "FullscreenHtmlApiHandler.enterFullScreen");

        // Make sure the entering tab holds the display the popup security check reads. If a
        // different tab's request is pending and not deferred, this is that parked request
        // entering on the now-active tab, so move the attributes here. Otherwise leave the pending
        // tab alone and record the display if this tab has none.
        Tab pendingTab = mTabPendingFullscreen;
        if (pendingTab != tab) {
            boolean pendingIsDeferred =
                    pendingTab != null
                            && !pendingTab.isDestroyed()
                            && TabAttributes.from(pendingTab).get(TabAttributeKeys.ENTER_FULLSCREEN)
                                    != null;
            if (pendingTab != null && !pendingIsDeferred) {
                moveFullscreenStartingPositionAndOptions(pendingTab, tab, options);
                mTabPendingFullscreen = null;
            } else if (TabAttributes.from(tab).get(TabAttributeKeys.FULLSCREEN_OPTIONS) == null) {
                setFullscreenOptions(tab, options, getCurrentDisplayId());
            }
        }
        setTabInFullscreen(tab);
    }

    /**
     * Tells the InsetObserver of {@code tab}'s window that Chrome is hiding the status bar, unless
     * a token is already held.
     */
    private void acquireStatusBarHiddenToken(Tab tab) {
        if (mStatusBarHiddenInsetObserver != null) return;
        WindowAndroid windowAndroid = tab.getWindowAndroid();
        InsetObserver insetObserver =
                windowAndroid != null ? windowAndroid.getInsetObserver() : null;
        if (insetObserver == null) return;
        mStatusBarHiddenInsetObserver = insetObserver;
        mStatusBarHiddenToken = insetObserver.acquireStatusBarsHiddenByAppToken();
    }

    /** Releases the token from {@link #acquireStatusBarHiddenToken(Tab)}, if one is held. */
    private void releaseStatusBarHiddenToken() {
        if (mStatusBarHiddenInsetObserver == null) return;
        mStatusBarHiddenInsetObserver.releaseStatusBarsHiddenByAppToken(mStatusBarHiddenToken);
        mStatusBarHiddenInsetObserver = null;
        mStatusBarHiddenToken = TokenHolder.INVALID_TOKEN;
    }

    private void resetEnterFullscreenLayoutChangeListener(View contentView) {
        if (mFullscreenOnLayoutChangeListener != null) {
            contentView.removeOnLayoutChangeListener(mFullscreenOnLayoutChangeListener);
        }

        mFullscreenOnLayoutChangeListener =
                new OnLayoutChangeListener() {
                    @Override
                    public void onLayoutChange(
                            View v,
                            int left,
                            int top,
                            int right,
                            int bottom,
                            int oldLeft,
                            int oldTop,
                            int oldRight,
                            int oldBottom) {
                        // On certain sites playing embedded video (http://crbug.com/41054315),
                        // setting the layout as fullscreen does not always trigger a view-level
                        // layout with an updated height. To work around this, do not check for an
                        // increased height and always just trigger the next step of the
                        // fullscreen initialization.
                        // Posting the message to set the fullscreen flag because setting it
                        // directly in the onLayoutChange would have no effect.
                        mHandler.sendEmptyMessage(MSG_ID_SET_VISIBILITY_FOR_SYSTEM_BARS);

                        if ((bottom - top) < (oldBottom - oldTop)
                                && (right - left) < (oldRight - oldLeft)) {
                            if (!DeviceInfo.isAutomotive()) {
                                return;
                            }
                        }

                        contentView.removeOnLayoutChangeListener(this);
                    }
                };

        contentView.addOnLayoutChangeListener(mFullscreenOnLayoutChangeListener);
    }

    // ActivityStateListener

    @Override
    public void onActivityStateChange(Activity activity, int newState) {
        if (newState == ActivityState.STOPPED
                && mExitFullscreenOnStop
                && mPendingDisplayMove == null) {
            if (isPersistentImmersiveModeEnabled()
                    && activity.isChangingConfigurations()
                    && mIsBrowserImmersiveSessionActive) {
                // Keep browser immersive mode's window state intact across configuration-change
                // Activity recreation (e.g. dark mode toggle); the recreated Activity
                // restores browser immersive state via ExclusiveAccessManager.
                return;
            }
            // Exit fullscreen in onStop to ensure the system UI flags are set
            // correctly when
            // showing again (on JB MR2+ builds, the omnibox would be covered by the
            // notification bar when this was done in onStart()).
            setPendingBrowserImmersiveExitReasonIfUnset(
                    ImmersiveModeExitReason.ACTIVITY_HIDDEN_OR_DESTROYED);
            mFullscreenManagerDelegate.onExitFullscreen(null);
            clearPendingBrowserImmersiveExitReason();
        } else if (newState == ActivityState.DESTROYED) {
            ApplicationStatus.unregisterActivityStateListener(this);
            ApplicationStatus.unregisterWindowFocusChangedListener(this);
        }
    }

    // WindowFocusChangedListener

    @Override
    public void onWindowFocusChanged(Activity activity, boolean hasWindowFocus) {
        if (mActivity != activity) return;

        mHandler.removeMessages(MSG_ID_SET_VISIBILITY_FOR_SYSTEM_BARS);
        mHandler.removeMessages(MSG_ID_UNSET_FULLSCREEN_LAYOUT);
        if (mTabInFullscreen == null || !getPersistentFullscreenMode() || !hasWindowFocus) return;
        mHandler.sendEmptyMessageDelayed(
                MSG_ID_SET_VISIBILITY_FOR_SYSTEM_BARS, ANDROID_CONTROLS_SHOW_DURATION_MS);
    }

    @Override
    public void setFullscreenManagerDelegate(FullscreenManagerDelegate delegate) {
        mFullscreenManagerDelegate = delegate;
    }

    /*
     * Clears the current window attributes to not contain windowFlags. This
     * is slightly different that Window.clearFlags which then sets a
     * forced window attribute on the Window object that cannot be cleared.
     */
    protected void clearWindowFlags(int windowFlags) {
        Window window = mActivity.getWindow();
        final WindowManager.LayoutParams attrs = window.getAttributes();
        if ((attrs.flags & windowFlags) != 0) {
            attrs.flags &= ~windowFlags;
            window.setAttributes(attrs);
        }
    }

    /*
     * Sets the current window attributes to contain windowFlags. This
     * is slightly different that Window.setFlags which then sets a
     * forced window attribute on the Window object that cannot be cleared.
     */
    protected void setWindowFlags(int windowFlags) {
        Window window = mActivity.getWindow();
        final WindowManager.LayoutParams attrs = window.getAttributes();
        attrs.flags |= windowFlags;
        window.setAttributes(attrs);
    }

    private void maybeEnterActivityFullscreenMode(
            OutcomeReceiver<@Nullable Void, Throwable> callback) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
            runRequestActivityFullscreenMode(callback, Activity.FULLSCREEN_MODE_REQUEST_ENTER);
        }
    }

    private void maybeExitActivityFullscreenMode(
            @Nullable OutcomeReceiver<@Nullable Void, Throwable> callback) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
            runRequestActivityFullscreenMode(callback, Activity.FULLSCREEN_MODE_REQUEST_EXIT);
        }
    }

    private void runRequestActivityFullscreenMode(
            @Nullable OutcomeReceiver<@Nullable Void, Throwable> callback,
            int fullscreenModeRequest) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
            mActivity.requestFullscreenMode(fullscreenModeRequest, callback);
        }
    }

    /** Destroys the FullscreenHtmlApiHandler. */
    public void destroy() {
        releaseStatusBarHiddenToken();
        mTab = null;
        mTabPendingFullscreen = null;
        mCallbackController.destroy();
        setContentView(null);
        mHandler.removeCallbacksAndMessages(null);
        if (mActiveTabObserver != null) mActiveTabObserver.destroy();
        if (mTabFullscreenObserver != null) mTabFullscreenObserver.destroy();
        mObservers.clear();
    }

    void setTabForTesting(Tab tab) {
        mTab = tab;
    }

    @Nullable TabModelSelectorTabObserver getTabFullscreenObserverForTesting() {
        return mTabFullscreenObserver;
    }

    @Nullable Tab getTabInFullscreenForTesting() {
        return mTabInFullscreen;
    }

    ObserverList<FullscreenManager.Observer> getObserversForTesting() {
        return mObservers;
    }

    @NullUnmarked
    FullscreenOptions getPendingFullscreenOptionsForTesting() {
        return mPendingFullscreenOptions;
    }

    /**
     * Hide the system bars (to enter fullscreen mode) based on the fullscreen options.
     *
     * @param contentView The content view being shown or to be shown in fullscreen mode.
     * @param fullscreenOptions The fullscreen options to guide what UI is shown or hidden.
     */
    abstract void hideSystemBars(View contentView, FullscreenOptions fullscreenOptions);

    /**
     * Show the system bars (to exit fullscreen mode).
     * @param contentView The content view being shown or to be shown in fullscreen mode.
     */
    abstract void showSystemBars(View contentView);

    /**
     * Adjust the visibility of system bars while already in fullscreen mode.
     * @param contentView The content view being shown or to be shown in fullscreen mode.
     * @param fullscreenOptions The fullscreen options to guide what UI is shown or hidden.
     */
    abstract void adjustSystemBarsInFullscreenMode(
            View contentView, FullscreenOptions fullscreenOptions);

    /**
     * Whether the status bar is hidden.
     * @param contentView The content view being shown or to be shown in fullscreen mode.
     */
    abstract boolean isStatusBarHidden(View contentView);

    /**
     * Whether the navigation bar is hidden.
     * @param contentView The content view being shown or to be shown in fullscreen mode.
     */
    abstract boolean isNavigationBarHidden(View contentView);

    /**
     * Whether the view layout is laid out as if in fullscreen mode.
     * @param contentView The content view being shown or to be shown in fullscreen mode.
     */
    abstract boolean isLayoutFullscreen(View contentView);

    /**
     * Whether the view layout is laid out as if to hide the navigation bar.
     * @param contentView The content view being shown or to be shown in fullscreen mode.
     */
    abstract boolean isLayoutHidingNavigation(View contentView);

    /**
     * Hide the navigation bar to give more space to display the view.
     * @param contentView The content view being shown or to be shown in fullscreen mode.
     */
    abstract void hideNavigationBar(View contentView);

    /**
     * Request that the view's layout display itself in fullscreen mode.
     * @param contentView The content view being shown or to be shown in fullscreen mode.
     */
    abstract void setLayoutFullscreen(View contentView);

    /**
     * Remove the request to the view's layout to display itself in fullscreen mode.
     * @param contentView The content view being shown or to be shown in fullscreen mode.
     */
    abstract void unsetLayoutFullscreen(View contentView);

    /**
     * Set a translucent status for the status bar.
     */
    abstract void setTranslucentStatusBar();

    /**
     * Unset the status bar's translucent status.
     */
    abstract void unsetTranslucentStatusBar();

    /**
     * Logs when a view enters fullscreen mode.
     * @param contentView The content view being shown or to be shown in fullscreen mode.
     */
    abstract void logEnterFullscreen(View contentView);

    /**
     * Logs the fullscreen options when a view requests to enter fullscreen mode.
     * @param fullscreenOptions The content view being shown or to be shown in fullscreen mode.
     */
    abstract void logEnterFullscreenOptions(FullscreenOptions fullscreenOptions);

    /**
     * Logs when a view exits fullscreen mode.
     * @param contentView The content view being shown or to be shown in fullscreen mode.
     */
    abstract void logExitFullscreen(View contentView);

    /**
     * Logs when the handler processes a message to unset the view's layout being shown as if in
     * fullscreen mode.
     * @param contentView The content view being shown or to be shown in fullscreen mode.
     */
    abstract void logHandlerUnsetFullscreenLayout(View contentView);

    /**
     * Logs when the handler processes a message to hide the system bars.
     * @param contentView The content view being shown or to be shown in fullscreen mode.
     */
    abstract void logHandleMessageHideSystemBars(View contentView);
}
