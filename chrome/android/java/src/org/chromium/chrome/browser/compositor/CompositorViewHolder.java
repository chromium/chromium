// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor;

import static androidx.core.view.WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.ui.accessibility.KeyboardFocusUtil.setFocus;
import static org.chromium.ui.accessibility.KeyboardFocusUtil.setFocusOnFirstFocusableDescendant;
import static org.chromium.ui.base.KeyNavigationUtil.isButtonActivate;
import static org.chromium.ui.base.KeyNavigationUtil.isMoveFocusBackward;
import static org.chromium.ui.base.KeyNavigationUtil.isMoveFocusForward;

import static java.util.Collections.emptySet;

import android.app.Activity;
import android.content.Context;
import android.graphics.Color;
import android.graphics.Point;
import android.graphics.Rect;
import android.graphics.RectF;
import android.os.Bundle;
import android.os.Handler;
import android.transition.ChangeBounds;
import android.transition.Transition;
import android.util.ArrayMap;
import android.util.AttributeSet;
import android.util.Size;
import android.view.DragAndDropPermissions;
import android.view.DragEvent;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.PointerIcon;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.accessibility.AccessibilityEvent;
import android.widget.FrameLayout;

import androidx.annotation.Px;
import androidx.annotation.VisibleForTesting;
import androidx.core.view.ViewCompat;
import androidx.core.view.WindowCompat;
import androidx.core.view.WindowInsetsAnimationCompat;
import androidx.core.view.WindowInsetsCompat;
import androidx.core.view.accessibility.AccessibilityNodeInfoCompat;
import androidx.customview.widget.ExploreByTouchHelper;

import org.chromium.base.BaseFeatureList;
import org.chromium.base.Callback;
import org.chromium.base.DeviceInfo;
import org.chromium.base.InputHintChecker;
import org.chromium.base.ObserverList;
import org.chromium.base.TraceEvent;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.build.annotations.EnsuresNonNullIf;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsUtils;
import org.chromium.chrome.browser.compositor.layouts.Layout;
import org.chromium.chrome.browser.compositor.layouts.LayoutManagerHost;
import org.chromium.chrome.browser.compositor.layouts.LayoutManagerImpl;
import org.chromium.chrome.browser.compositor.layouts.LayoutRenderHost;
import org.chromium.chrome.browser.compositor.layouts.components.LayoutTab;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.chrome.browser.fullscreen.BrowserControlsManager;
import org.chromium.chrome.browser.fullscreen.FullscreenManager;
import org.chromium.chrome.browser.layouts.EventFilter.EventType;
import org.chromium.chrome.browser.layouts.SceneOverlay;
import org.chromium.chrome.browser.layouts.components.VirtualView;
import org.chromium.chrome.browser.layouts.components.VirtualView.VirtualViewPriority;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabObscuringHandler;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabmodel.TabCreatorManager;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorTabModelObserver;
import org.chromium.chrome.browser.theme.ToolbarThemeColorProvider;
import org.chromium.chrome.browser.toolbar.ControlContainer;
import org.chromium.chrome.browser.ui.side_panel.AndroidSidePanelEnabledFn;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.AnchorSide;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiSpecs;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.UiUpdateRequest;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.UiUpdateRequest.UpdateReason;
import org.chromium.chrome.browser.ui.side_ui.SideUiObserver;
import org.chromium.chrome.browser.ui.side_ui.SideUiStateProvider;
import org.chromium.chrome.browser.ui.vertical_tabs.VerticalTabUtils;
import org.chromium.components.browser_ui.widget.TouchEventObserver;
import org.chromium.components.browser_ui.widget.TouchEventProvider;
import org.chromium.components.content_capture.OnscreenContentProvider;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.embedder_support.view.ContentView;
import org.chromium.components.prefs.PrefService;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.UiUtils;
import org.chromium.ui.base.ApplicationViewportInsetTracker;
import org.chromium.ui.base.EventOffsetHandler;
import org.chromium.ui.base.SPenSupport;
import org.chromium.ui.base.ViewAndroidDelegate;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.base.ViewportInsets;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.dragdrop.DragAndDropPermissionsUtils;
import org.chromium.ui.dragdrop.DragStateTracker;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.ui.mojom.VirtualKeyboardMode;
import org.chromium.ui.resources.AndroidResourceType;
import org.chromium.ui.resources.ResourceManager;
import org.chromium.ui.resources.dynamics.DynamicResourceLoader;
import org.chromium.ui.util.AccessibilityUtil;
import org.chromium.ui.util.MotionEventUtils;

import java.util.ArrayList;
import java.util.Collection;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Map.Entry;
import java.util.Set;

/**
 * This class holds a {@link CompositorView}. This level of indirection is needed to benefit from
 * the {@link android.view.ViewGroup#onInterceptTouchEvent(android.view.MotionEvent)} capability on
 * available on {@link android.view.ViewGroup}s. This class also holds the {@link LayoutManagerImpl}
 * responsible to describe the items to be drawn by the UI compositor on the native side.
 */
@NullMarked
public class CompositorViewHolder extends FrameLayout
        implements LayoutManagerHost,
                LayoutRenderHost,
                TouchEventProvider,
                BrowserControlsStateProvider.Observer,
                AccessibilityUtil.Observer,
                TabObscuringHandler.Observer,
                SideUiObserver,
                ViewGroup.OnHierarchyChangeListener {
    private static final long SYSTEM_UI_VIEWPORT_UPDATE_DELAY_MS = 500;
    private static final long BACKGROUND_REMOVAL_TIMEOUT_MS = 2500;

    /**
     * Initializer interface used to decouple initialization from the class that owns the
     * CompositorViewHolder.
     */
    public interface Initializer {
        /**
         * Initializes the {@link CompositorViewHolder} with the relevant content it needs to
         * properly show content on the screen.
         *
         * @param layoutManager A {@link LayoutManagerImpl} instance. This class is responsible for
         *     driving all high level screen content and determines which {@link Layout} is shown
         *     when.
         * @param urlBar The {@link View} representing the URL bar (must be focusable) or {@code
         *     null} if none exists.
         * @param controlContainer A {@link ControlContainer} instance to draw.
         */
        void initializeCompositorContent(
                LayoutManagerImpl layoutManager, View urlBar, ControlContainer controlContainer);
    }

    /** Interface for the observer of frame requests. */
    public interface FrameRequestObserver {
        void onFrameRequested();
    }

    // Number of observers in `mTouchEventObservers` that return true in
    // `mayInterceptTouchSequenceInWebContents()`.
    private int mActiveTouchInterceptors;
    private final ObserverList<TouchEventObserver> mTouchEventObservers = new ObserverList<>();
    private final ObserverList<FrameRequestObserver> mFrameRequestObservers = new ObserverList<>();

    // Tracks current aggregated state of if the compositor is in motion. This could be an ongoing
    // touch by the user, or a scroll that's in progress.
    private final SettableNonNullObservableSupplier<Boolean> mInMotionSupplier =
            ObservableSuppliers.createNonNull(false);

    private boolean mIsKeyboardShowing;
    private boolean mNativeInitialized;
    private LayoutManagerImpl mLayoutManager;
    private Activity mActivity;
    private CompositorView mCompositorView;

    private boolean mContentOverlayVisiblity = true;
    private boolean mCanBeFocusable = true;

    /** A task to be performed after a resize event. */
    private @Nullable Runnable mPostHideKeyboardTask;

    private TabModelSelector mTabModelSelector;

    // Shows the current tab of mTabModelSelector each time it changes, until shutDown().
    private final Callback<@Nullable Tab> mOnCurrentTabChanged = (tab) -> onContentChanged();

    private @Nullable TabModelSelectorTabModelObserver mTabModelSelectorTabModelObserver;
    private @Nullable BrowserControlsManager mBrowserControlsManager;
    @VisibleForTesting @Nullable View mAccessibilityView;
    private @Nullable CompositorAccessibilityProvider mNodeProvider;

    // State for SideUI.
    private @Nullable OneshotSupplier<SideUiStateProvider> mSideUiStateProviderSupplier;
    private @Nullable SideUiStateProvider mSideUiStateProvider;
    private @Nullable Runnable mResetClipToPaddingRunnable;

    /** The toolbar control container. */
    private @Nullable ControlContainer mControlContainer;

    private boolean mShowingFullscreen;
    private @Nullable Runnable mSystemUiFullscreenResizeRunnable;

    /**
     * Holders of the states of the foreground tabs. The first one holds the tab that this view
     * shows in single-tab mode. The second one is for the second tab of Split View. A holder has no
     * tab while this view shows no tab for it.
     *
     * <p>This is an array so that the loops over it do not allocate an iterator. Some of them run
     * for every input event.
     */
    // TODO(crbug.com/590252660): Set the tab of the second holder when Split View shows two tabs.
    @VisibleForTesting final ForegroundTabHolder[] mForegroundTabHolders;

    /** The index of the {@link VirtualView} that has keyboard focus. */
    private int mKeyboardFocusIndex;

    /** Which {@link SceneOverlay} currently holds the keyboard focus, or null. */
    private @Nullable SceneOverlay mSceneOverlay;

    /**
     * The ContentView that the current drag started from. Used to send it ACTION_DRAG_ENDED if it
     * was removed from the view hierarchy during the drag (e.g. its tab was switched away from),
     * since Android only sends that event to attached views.
     */
    private @Nullable ContentView mDragSourceContentView;

    // Cache objects that should not be created frequently.
    private final Rect mCacheRect = new Rect();
    private final Point mCachePoint = new Point();

    // Cache the last known normal size of the view to be used when entering offscreen rendering
    // mode like Actor Picture-in-Picture.
    private final Point mLastNormalSize = new Point();

    private boolean mControlsResizeView;
    private boolean mInGesture;

    private @Nullable ApplicationViewportInsetTracker mApplicationBottomInsetSupplier;

    // Handler for changes to viewport insets.
    private @Nullable Callback<ViewportInsets> mOnViewportInsetsChanged;

    // Tracks the effective WebContents height inset currently applied while keyboard and Android
    // layout transitions are in progress.
    private int mAppliedWebContentsHeightInset;
    // Deferred update to apply once Android finishes the keyboard-driven layout transition.
    private @Nullable Runnable mDeferredWebContentsHeightInsetUpdate;
    // Last viewport height seen by updateWebContentsSize(). Used to determine whether Android
    // layout has already applied a keyboard transition when insets are delivered.
    private @Nullable Integer mLastViewportHeightForWebContentsSizing;
    private @Nullable InsetObserver mInsetObserver;
    // The keyboard insets animation that is running, if any, and the view height when it was
    // prepared. See sVirtualKeyboardLiveHeightOnceSettled.
    private @Nullable WindowInsetsAnimationCompat mRunningKeyboardAnimation;
    private int mViewportHeightAtKeyboardAnimationStart;
    private final InsetObserver.WindowInsetsAnimationListener mKeyboardAnimationListener =
            new InsetObserver.WindowInsetsAnimationListener() {
                @Override
                public void onPrepare(WindowInsetsAnimationCompat animation) {
                    if (!isImeAnimation(animation)) return;
                    // Keyboard insets animations aren't expected to overlap. If one ever starts
                    // before the previous one has ended, follow the newer one: the height is held
                    // until it ends, and the older one's end is ignored.
                    if (mRunningKeyboardAnimation == null) {
                        mViewportHeightAtKeyboardAnimationStart = getViewportSize().y;
                    }
                    mRunningKeyboardAnimation = animation;
                }

                @Override
                public void onStart(
                        WindowInsetsAnimationCompat animation,
                        WindowInsetsAnimationCompat.BoundsCompat bounds) {}

                @Override
                public void onProgress(
                        WindowInsetsCompat windowInsetsCompat,
                        List<WindowInsetsAnimationCompat> runningAnimations) {}

                @Override
                public void onEnd(WindowInsetsAnimationCompat animation) {
                    if (animation != mRunningKeyboardAnimation) return;
                    mRunningKeyboardAnimation = null;
                    onKeyboardAnimationEnded();
                }
            };

    /**
     * The virtual keyboard mode in use for this window. The page of the visible tab sets it. By
     * default, the virtual keyboard only resizes the visual viewport. Web content can use APIs that
     * can change this to cause the WebContents to be resized.
     *
     * <p>The mode is kept once for the window, not in each {@link ForegroundTabHolder}: the window
     * has one virtual keyboard, and its insets are computed for one mode.
     */
    @VirtualKeyboardMode.EnumType
    private int mVirtualKeyboardMode = VirtualKeyboardMode.RESIZES_VISUAL;

    private @Nullable OnscreenContentProvider mOnscreenContentProvider;

    private final Set<Runnable> mOnCompositorLayoutCallbacks = new HashSet<>();
    private final Set<Runnable> mDidSwapFrameCallbacks = new HashSet<>();
    private final Set<Runnable> mDidSwapBuffersCallbacks = new HashSet<>();

    /** Used to remove the temporary tab strip on startup, once the composited one is ready. */
    private @Nullable Runnable mSetBackgroundRunnable;

    private boolean mHasDrawnOnce;

    private @Nullable ToolbarThemeColorProvider mToolbarThemeColorProvider;

    // Permissions for content URIs from drop events. Permissions are held until this view is
    // shut down (when the activity is destroyed) so that tabs opened from a drop can load and
    // reload the dropped URIs. Android also revokes them when the activity is destroyed.
    private final List<DragAndDropPermissions> mDragAndDropPermissions = new ArrayList<>();

    private final ForegroundTabHolder.Listener mForegroundTabListener =
            new ForegroundTabHolder.Listener() {
                @Override
                public void onContentChanged() {
                    CompositorViewHolder.this.onContentChanged();
                }

                @Override
                public void onWillShowBrowserControls(Tab tab, boolean viewTransitionOptIn) {
                    // The window has one set of browser controls, and BrowserControlsManager
                    // follows only one tab. So only that tab can report that the controls will
                    // show.
                    // TODO(crbug.com/590252660): When Split View shows two tabs, this is the
                    // current tab.
                    if (tab != getFirstForegroundTabHolder().getTab()) return;
                    CompositorViewHolder.this.onWillShowBrowserControls(viewTransitionOptIn);
                }

                @Override
                public void onVirtualKeyboardModeChanged(
                        Tab tab, @VirtualKeyboardMode.EnumType int mode) {
                    // The window has one virtual keyboard mode in use, so only one tab can set it.
                    // TODO(crbug.com/590252660): When Split View shows two tabs, this is the
                    // current tab.
                    if (tab != getFirstForegroundTabHolder().getTab()) return;
                    updateVirtualKeyboardMode(mode);
                }

                @Override
                public void onHidden() {
                    mInGesture = false;
                    updateInMotion();
                }

                @Override
                public void onMotionStateChanged() {
                    updateInMotion();
                }

                @Override
                public void onContentViewScrollingStopped() {
                    updateContentViewChildrenDimension();
                }
            };

    /**
     * Provides the state of the virtual keyboard to {@link
     * VirtualKeyboardState#clampWebContentsHeight}. Only used while {@link
     * #mApplicationBottomInsetSupplier} is set.
     */
    private final VirtualKeyboardState.KeyboardStateProvider mKeyboardStateProvider =
            new VirtualKeyboardState.KeyboardStateProvider() {
                @Override
                public boolean isKeyboardVisible() {
                    return KeyboardVisibilityDelegate.getInstance()
                            .isKeyboardObscuring(CompositorViewHolder.this);
                }

                @Override
                public boolean isKeyboardAnimationRunning() {
                    return mRunningKeyboardAnimation != null;
                }

                @Override
                public boolean isKeyboardCompensationActive() {
                    return getEffectiveWebContentsHeightInset() < 0
                            || getRawWebContentsHeightInset() < 0;
                }

                @Override
                public boolean isKeyboardInsetTransitionInProgress() {
                    return mDeferredWebContentsHeightInsetUpdate != null
                            || getRawWebContentsHeightInset() != mAppliedWebContentsHeightInset;
                }

                private int getRawWebContentsHeightInset() {
                    return assumeNonNull(mApplicationBottomInsetSupplier)
                            .getInsets()
                            .webContentsHeightInset;
                }
            };

    private @Nullable View mUrlBar;

    private PrefService mPrefService;

    /**
     * A method Android calls every time the mouse moves.
     *
     * @param event contains type (Down, Move, Hover), coordinates, and input device (Mouse, finger)
     * @param pointerIndex index 0 = mouse (or first finger), index 1 = (second finger)
     */
    @Override
    public @Nullable PointerIcon onResolvePointerIcon(MotionEvent event, int pointerIndex) {

        // TODO(crbug.com/590252660): Use the foreground tab under the pointer.
        ForegroundTabHolder holder = getFirstForegroundTabHolder();
        View trackedTabView = holder.getTrackedTabView();
        if (trackedTabView != null && trackedTabView.getVisibility() == View.VISIBLE) {

            // Delegate to standard Android behavior (View Group). This internally loops through the
            // children of the CompositorViewHolder and calculates the correct offsets.
            PointerIcon icon = super.onResolvePointerIcon(event, pointerIndex);
            if (icon != null) return icon;
        }

        // Fallback: check the current tab's web contents (the actual website being rendered).
        View activeView = holder.getContentView();
        if (activeView == null || !ViewCompat.isAttachedToWindow(activeView)) return null;
        return activeView.onResolvePointerIcon(event, pointerIndex);
    }

    /**
     * Creates a {@link CompositorView}.
     *
     * @param c The Context to create this {@link CompositorView} in.
     * @param attrs The AttributeSet used to create this {@link CompositorView}.
     */
    public CompositorViewHolder(Context c, AttributeSet attrs) {
        super(c, attrs);
        mForegroundTabHolders =
                new ForegroundTabHolder[] {
                    createForegroundTabHolder(), createForegroundTabHolder()
                };
        internalInit();
    }

    private ForegroundTabHolder createForegroundTabHolder() {
        return new ForegroundTabHolder(
                mForegroundTabListener,
                /* hierarchyChangeListener= */ this,
                this::getLayoutViewportPixel);
    }

    @org.chromium.build.annotations.Initializer
    private void internalInit() {
        addOnLayoutChangeListener(
                (v, left, top, right, bottom, oldLeft, oldTop, oldRight, oldBottom) -> {
                    if (hasForegroundTab()) {
                        // Set the size of NTP if we're in the attached state as it may have not
                        // been sized properly when initializing tab. See the comment in
                        // #initializeTab() for why.
                        boolean attachedNativePage = isAnyForegroundNativePageAttached();
                        boolean sizeChanged =
                                (right - left) != (oldRight - oldLeft)
                                        || (top - bottom) != (oldTop - oldBottom);
                        if (sizeChanged) {
                            commitDeferredWebContentsHeightInsetAfterLayout();
                        }
                        if (attachedNativePage || sizeChanged) {
                            tryUpdateControlsAndWebContentsSizing();
                        }
                    }

                    onViewportChanged();

                    // If there's an event that needs to occur after the keyboard is hidden, post
                    // it as a delayed event.  Otherwise this happens in the midst of the
                    // ContentView's relayout, which causes the ContentView to relayout on top of
                    // the
                    // stack view.  The 30ms is arbitrary, hoping to let the view get one repaint
                    // in so the full page is shown.
                    if (mPostHideKeyboardTask != null) {
                        new Handler().postDelayed(mPostHideKeyboardTask, 30);
                        mPostHideKeyboardTask = null;
                    }
                });

        mCompositorView = new CompositorView(getContext(), this);
        // mCompositorView should always be the first child.
        addView(
                mCompositorView,
                0,
                new FrameLayout.LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));

        setOnSystemUiVisibilityChangeListener(visibility -> handleSystemUiVisibilityChange());
        if (isFullscreenApiMigrationEnabled()) {
            setOnApplyWindowInsetsListener(
                    (view, windowInsets) -> {
                        handleSystemUiVisibilityChange();
                        return windowInsets;
                    });
        }
        handleSystemUiVisibilityChange();

        setDefaultFocusHighlightEnabled(false);
    }

    private Point getViewportSize() {
        updateCachedSizes();
        return mCachePoint;
    }

    private void updateCachedSizes() {
        // When in fullscreen mode, the window does not get resized when showing the onscreen
        // keyboard[1].  To work around this, we monitor the visible display frame to mimic the
        // resize state to ensure the web contents has the correct width and height.
        //
        // This path should not be used in the non-fullscreen case as it would negate the
        // performance benefits of the app setting SOFT_INPUT_ADJUST_PAN.  This would force the
        // app into a constant SOFT_INPUT_ADJUST_RESIZE mode, which causes more churn on the page
        // layout than required in cases that you're editing in Chrome UI outside of the web
        // contents.
        //
        // [1] -
        // https://developer.android.com/reference/android/view/WindowManager.LayoutParams.html#FLAG_FULLSCREEN
        if (mShowingFullscreen
                && KeyboardVisibilityDelegate.getInstance().isKeyboardObscuring(this)) {
            getWindowVisibleDisplayFrame(mCacheRect);

            // On certain devices, getWindowVisibleDisplayFrame is larger than the screen size, so
            // this ensures we never draw beyond the underlying dimensions of the view.
            // https://crbug.com/41395396
            mCachePoint.set(
                    Math.min(mCacheRect.width(), getWidth()),
                    Math.min(mCacheRect.height(), getHeight()));
        } else {
            mCachePoint.set(getWidth(), getHeight());
        }

        // Cache the latest valid normal size to be used when entering offscreen rendering mode like
        // Actor Picture-in-Picture. We only update the cache when we are not in PiP mode to avoid
        // picking up the shrinking dimensions during transition.
        int width = mCachePoint.x;
        int height = mCachePoint.y;
        if (width > 0
                && height > 0
                && (mActivity == null || !mActivity.isInPictureInPictureMode())) {
            if (mLastNormalSize.x != width || mLastNormalSize.y != height) {
                mLastNormalSize.set(width, height);
            }
        }
    }

    @VisibleForTesting
    void handleSystemUiVisibilityChange() {
        // TODO(crbug.com/590252660): Decide which ContentView to use when two tabs are shown.
        View view = getFirstForegroundTabHolder().getContentView();
        if (view == null || !ViewCompat.isAttachedToWindow(view)) view = this;

        int uiVisibility = 0;
        while (view != null) {
            uiVisibility |= view.getSystemUiVisibility();
            if (!(view.getParent() instanceof View)) break;
            view = (View) view.getParent();
        }

        boolean isInFullscreen = isInFullscreenMode(uiVisibility, view);
        boolean layoutFullscreen = isLayoutFullscreen(uiVisibility);

        if (mShowingFullscreen == isInFullscreen) return;
        mShowingFullscreen = isInFullscreen;

        if (mSystemUiFullscreenResizeRunnable == null) {
            mSystemUiFullscreenResizeRunnable = this::handleWindowInsetChanged;
        } else {
            assumeNonNull(getHandler()).removeCallbacks(mSystemUiFullscreenResizeRunnable);
        }

        // If SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN is set, defer updating the viewport to allow
        // Android's animations to complete.  The getWindowVisibleDisplayFrame values do not get
        // updated until a fair amount after onSystemUiVisibilityChange is broadcast.
        //
        // SYSTEM_UI_VIEWPORT_UPDATE_DELAY_MS was chosen by increasing the time until the UI did
        // not reliably jump from updating the viewport too early.
        long delay = layoutFullscreen ? SYSTEM_UI_VIEWPORT_UPDATE_DELAY_MS : 0;
        postDelayed(mSystemUiFullscreenResizeRunnable, delay);
    }

    private static boolean isFullscreenApiMigrationEnabled() {
        return ChromeFeatures.FullscreenInsetsApiMigration.isEnabled() || DeviceInfo.isAutomotive();
    }

    private boolean isInFullscreenMode(int uiVisibility, View view) {
        // If the fullscreen api migration is enabled, check the updated API instead.
        if (isFullscreenApiMigrationEnabled()) {
            if (view != null
                    && view.getRootWindowInsets() != null
                    && mActivity != null
                    && mActivity.getWindow() != null
                    && mActivity.getWindow().getDecorView() != null) {
                Window window = mActivity.getWindow();
                return !WindowInsetsCompat.toWindowInsetsCompat(view.getRootWindowInsets(), view)
                                .isVisible(WindowInsetsCompat.Type.statusBars())
                        || WindowCompat.getInsetsController(window, window.getDecorView())
                                        .getSystemBarsBehavior()
                                == BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE;
            } else {
                return false;
            }
        } else {
            // SYSTEM_UI_FLAG_FULLSCREEN is cleared when showing the soft keyboard in older version
            // of
            // Android (prior to P).  The immersive mode flags are not cleared, so use those in
            // combination to detect this state.
            return (uiVisibility & View.SYSTEM_UI_FLAG_FULLSCREEN) != 0
                    || (uiVisibility & View.SYSTEM_UI_FLAG_IMMERSIVE) != 0
                    || (uiVisibility & View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY) != 0;
        }
    }

    private boolean isLayoutFullscreen(int uiVisibility) {
        if (isFullscreenApiMigrationEnabled()) {
            if (mActivity != null
                    && mActivity.getWindow() != null
                    && mActivity.getWindow().getDecorView() != null) {
                // TODO(crbug.com/41492646): Coordinate usage of #setDecorFitsSystemWindows
                return !mActivity.getWindow().getDecorView().getFitsSystemWindows();
            } else {
                return false;
            }
        } else {
            return (uiVisibility & View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN) != 0;
        }
    }

    /**
     * @param layoutManager The {@link LayoutManagerImpl} instance that will be driving what shows
     *     in this {@link CompositorViewHolder}.
     */
    public void setLayoutManager(LayoutManagerImpl layoutManager) {
        mLayoutManager = layoutManager;
        onViewportChanged();
    }

    /**
     * @param view The root view of the hierarchy.
     */
    public void setRootView(View view) {
        mCompositorView.setRootView(view);
    }

    /**
     * @param controlContainer The ControlContainer.
     */
    public void setControlContainer(@Nullable ControlContainer controlContainer) {
        DynamicResourceLoader loader =
                mCompositorView.getResourceManager() != null
                        ? mCompositorView.getResourceManager().getDynamicResourceLoader()
                        : null;
        if (loader != null && mControlContainer != null) {
            loader.unregisterResource(R.id.control_container);
        }
        mControlContainer = controlContainer;
        if (loader != null && mControlContainer != null) {
            loader.registerResource(
                    R.id.control_container, mControlContainer.getToolbarResourceAdapter());
        }

        scheduleTempBackgroundRemoval();
    }

    /**
     * Schedules removal of the temporary compositor background, unless a removal is already
     * pending.
     */
    private void scheduleTempBackgroundRemoval() {
        if (mSetBackgroundRunnable != null) return;

        mSetBackgroundRunnable = this::removeTempBackground;
        // Request a render. The temporary background will be removed once we are confident that the
        // composited frame has been drawn. We'll also post a runnable to remove the background
        // after a timeout, if the requested render is still not yet effective.
        requestRender(this::runSetBackgroundRunnable);
        new Handler()
                .postDelayed(this::timeoutRunSetBackgroundRunnable, BACKGROUND_REMOVAL_TIMEOUT_MS);
    }

    private void timeoutRunSetBackgroundRunnable() {
        if (mSetBackgroundRunnable == null) {
            // The background was already removed, so mark that we did not time out.
            RecordHistogram.recordBooleanHistogram(
                    "Android.TabStrip.TempBackgroundTimedOut", false);
            return;
        }
        // The background has not yet been removed, so mark that we timed out and remove the
        // background now.
        RecordHistogram.recordBooleanHistogram("Android.TabStrip.TempBackgroundTimedOut", true);
        runSetBackgroundRunnable();
    }

    private void runSetBackgroundRunnable() {
        // Whichever of the render callback and the timeout fires first consumes the runnable.
        if (mSetBackgroundRunnable == null) return;

        new Handler().post(mSetBackgroundRunnable);
        mSetBackgroundRunnable = null;
    }

    private void removeTempBackground() {
        mCompositorView.setBackgroundResource(0);
        if (mControlContainer != null) mControlContainer.setCompositorBackgroundInitialized();
    }

    /**
     * @param themeColorProvider {@link ToolbarThemeColorProvider} for the toolbar.
     */
    public void setToolbarThemeColorProvider(ToolbarThemeColorProvider themeColorProvider) {
        mToolbarThemeColorProvider = themeColorProvider;
    }

    /**
     * Sets the ApplicationViewportInsetSupplier that will notify CompositorViewHolder when the
     * WebContent must be resized by viewport insets.
     */
    public void setApplicationViewportInsetSupplier(ApplicationViewportInsetTracker supplier) {
        assert mApplicationBottomInsetSupplier == null;
        mApplicationBottomInsetSupplier = supplier;
        mApplicationBottomInsetSupplier.setVirtualKeyboardMode(mVirtualKeyboardMode);

        int initialWebContentsInset =
                mApplicationBottomInsetSupplier.getInsets().webContentsHeightInset;
        mAppliedWebContentsHeightInset = initialWebContentsInset;
        mDeferredWebContentsHeightInsetUpdate = null;
        mLastViewportHeightForWebContentsSizing = null;
        for (ForegroundTabHolder holder : mForegroundTabHolders) {
            holder.getVirtualKeyboardState().clearStableWebContentsHeights();
        }

        mOnViewportInsetsChanged = _ -> handleWindowInsetChanged();
        mApplicationBottomInsetSupplier
                .getSupplier()
                .addSyncObserverAndPostIfNonNull(mOnViewportInsetsChanged);
    }

    /**
     * Sets the {@link InsetObserver} whose insets animations tell when the virtual keyboard has
     * settled. Does nothing unless sVirtualKeyboardLiveHeightOnceSettled is enabled.
     */
    public void setInsetObserver(InsetObserver insetObserver) {
        assert mInsetObserver == null;
        if (!isLiveHeightOnceSettledEnabled()) return;
        mInsetObserver = insetObserver;
        mInsetObserver.addWindowInsetsAnimationListener(mKeyboardAnimationListener);
    }

    /**
     * Returns the virtual keyboard state to size {@code tab} with. It is the state of the {@link
     * ForegroundTabHolder} that shows {@code tab}. A tab that no ForegroundTabHolder shows is sized
     * with the state of the first of {@link #mForegroundTabHolders}. Sizing such a tab also updates
     * that state: it can record stable heights in it, and it changes its record of the last
     * keyboard rectangle.
     */
    // TODO(crbug.com/595677809): Decide whether a tab that no ForegroundTabHolder shows should use
    // and update the virtual keyboard state of a tab that is shown.
    private VirtualKeyboardState getVirtualKeyboardState(Tab tab) {
        for (ForegroundTabHolder holder : mForegroundTabHolders) {
            if (holder.getTab() == tab) return holder.getVirtualKeyboardState();
        }
        return getFirstForegroundTabHolder().getVirtualKeyboardState();
    }

    private void updateDeferredWebContentsHeightInset(int newWebContentsHeightInset) {
        if (!ChromeFeatureList.sVirtualKeyboardTransientInnerHeightFix.isEnabled()
                || !VirtualKeyboardState.isOutsetWebContentsMode(mVirtualKeyboardMode)) {
            mAppliedWebContentsHeightInset = newWebContentsHeightInset;
            mDeferredWebContentsHeightInsetUpdate = null;
            return;
        }

        // In overlays/resizes-visual modes, WebContents uses a negative keyboard inset to counter
        // the transient view resize. If this compensation flips while Android has not yet laid out
        // the view hierarchy, applying it immediately can produce transient oversized/undersized
        // innerHeight values. Defer transitions in/out of negative compensation until the next
        // layout pass.
        boolean transitionsKeyboardCompensation =
                (mAppliedWebContentsHeightInset < 0 || newWebContentsHeightInset < 0)
                        && newWebContentsHeightInset != mAppliedWebContentsHeightInset;
        if (transitionsKeyboardCompensation) {
            boolean viewportHeightUnchangedSinceLastWebContentsSize =
                    mLastViewportHeightForWebContentsSizing != null
                            && getViewportSize().y == mLastViewportHeightForWebContentsSizing;
            if (viewportHeightUnchangedSinceLastWebContentsSize) {
                mDeferredWebContentsHeightInsetUpdate =
                        () -> mAppliedWebContentsHeightInset = newWebContentsHeightInset;
                return;
            }
        }

        mAppliedWebContentsHeightInset = newWebContentsHeightInset;
        mDeferredWebContentsHeightInsetUpdate = null;
    }

    private int getEffectiveWebContentsHeightInset() {
        if (mApplicationBottomInsetSupplier == null) return 0;
        if (!ChromeFeatureList.sVirtualKeyboardTransientInnerHeightFix.isEnabled()) {
            return mApplicationBottomInsetSupplier.getInsets().webContentsHeightInset;
        }
        if (mDeferredWebContentsHeightInsetUpdate != null) {
            return mAppliedWebContentsHeightInset;
        }
        return mApplicationBottomInsetSupplier.getInsets().webContentsHeightInset;
    }

    private void commitDeferredWebContentsHeightInsetAfterLayout() {
        if (mDeferredWebContentsHeightInsetUpdate == null) return;
        Runnable deferredUpdate = mDeferredWebContentsHeightInsetUpdate;
        mDeferredWebContentsHeightInsetUpdate = null;
        deferredUpdate.run();
    }

    private static boolean isLiveHeightOnceSettledEnabled() {
        return ChromeFeatureList.sVirtualKeyboardTransientInnerHeightFix.isEnabled()
                && ChromeFeatureList.sVirtualKeyboardLiveHeightOnceSettled.isEnabled();
    }

    private static boolean isImeAnimation(WindowInsetsAnimationCompat animation) {
        return (animation.getTypeMask() & WindowInsetsCompat.Type.ime()) != 0;
    }

    private void onKeyboardAnimationEnded() {
        if (!isLiveHeightOnceSettledEnabled()
                || !VirtualKeyboardState.isOutsetWebContentsMode(mVirtualKeyboardMode)) {
            return;
        }

        // Android lays out the views with the end-state insets before an insets animation starts,
        // so any view resize caused by the keyboard has happened by now. A keyboard inset that
        // arrived after that resize is still deferred, waiting for a resize, so apply it. If the
        // view didn't resize, keep the inset deferred rather than outsetting a view that the
        // keyboard doesn't shrink.
        if (getViewportSize().y != mViewportHeightAtKeyboardAnimationStart) {
            commitDeferredWebContentsHeightInsetAfterLayout();
        }
        updateWebContentsSize();
    }

    // This method is called when any viewport insets change but is needed to watch for keyboard
    // state changes while fullscreened and is used to simulate a view resize. This is only needed
    // if the page has opted in to keyboard resizes.
    private void handleWindowInsetChanged() {
        if (mApplicationBottomInsetSupplier != null) {
            updateDeferredWebContentsHeightInset(
                    mApplicationBottomInsetSupplier.getInsets().webContentsHeightInset);
            if (mApplicationBottomInsetSupplier.insetsAffectWebContentsSize()) {
                tryUpdateControlsAndWebContentsSizing();
            } else if (BaseFeatureList.sVirtualKeyboardGeometryAndInsetFixes.isEnabled()
                    && mVirtualKeyboardMode == VirtualKeyboardMode.OVERLAYS_CONTENT) {
                for (ForegroundTabHolder holder : mForegroundTabHolders) {
                    WebContents webContents = holder.getWebContents();
                    if (webContents == null) continue;
                    notifyVirtualKeyboardOverlayGeometryChangeEvent(
                            holder.getVirtualKeyboardState(), getWidth(), getHeight(), webContents);
                }
            }
        }

        // Notify the compositor layout that the size has changed.  The layout does not drive
        // the WebContents sizing, so this needs to be done in addition to the above size
        // update.
        onViewportChanged();
    }

    /** Should be called for cleanup when the CompositorView instance is no longer used. */
    public void shutDown() {
        if (mSystemUiFullscreenResizeRunnable != null) {
            assumeNonNull(getHandler()).removeCallbacks(mSystemUiFullscreenResizeRunnable);
        }
        if (mInsetObserver != null) {
            mInsetObserver.removeWindowInsetsAnimationListener(mKeyboardAnimationListener);
            mInsetObserver = null;
        }
        mRunningKeyboardAnimation = null;

        if (mBrowserControlsManager != null) {
            mBrowserControlsManager.removeObserver(this);
        }
        // The selector is null if native initialization did not finish.
        if (mTabModelSelector != null) {
            mTabModelSelector.getCurrentTabSupplier().removeObserver(mOnCurrentTabChanged);
        }

        setTab(null);
        // setTab() only clears the first of mForegroundTabHolders. Clear them all, so that none of
        // them still observes a tab.
        // TODO(crbug.com/590252660): Remove this loop. See the TODO in setTab().
        for (ForegroundTabHolder holder : mForegroundTabHolders) {
            holder.setTab(null);
        }
        // Clearing a ForegroundTabHolder resets its motion state without telling the listener.
        updateInMotion();
        releaseDragAndDropPermissions();
        if (mApplicationBottomInsetSupplier != null) {
            assert mOnViewportInsetsChanged != null;
            mApplicationBottomInsetSupplier.getSupplier().removeObserver(mOnViewportInsetsChanged);
        }

        mCompositorView.shutDown();
        if (mLayoutManager != null) mLayoutManager.destroy();
        if (mOnscreenContentProvider != null) mOnscreenContentProvider.destroy();
        if (mSideUiStateProvider != null) {
            mSideUiStateProvider.removeObserver(this);
        }
        if (mTabModelSelectorTabModelObserver != null) {
            mTabModelSelectorTabModelObserver.destroy();
            mTabModelSelectorTabModelObserver = null;
        }
    }

    /** This is called when the native library are ready. */
    @org.chromium.build.annotations.Initializer
    public void onNativeLibraryReady(
            WindowAndroid windowAndroid,
            TabContentManager tabContentManager,
            PrefService prefService) {
        mActivity = assumeNonNull(windowAndroid.getActivity().get());
        mCompositorView.initNativeCompositor(windowAndroid, tabContentManager);

        if (mControlContainer != null) {
            mCompositorView
                    .getResourceManager()
                    .getDynamicResourceLoader()
                    .registerResource(
                            R.id.control_container, mControlContainer.getToolbarResourceAdapter());
        }

        mPrefService = prefService;
    }

    /** Perform any initialization necessary for showing a reparented tab. */
    public void prepareForTabReparenting() {
        if (mHasDrawnOnce) return;

        // Set the background to white while we wait for the first swap of buffers.
        mCompositorView.setBackgroundColor(Color.WHITE);
        // The removal scheduled by setControlContainer() may have already timed out if the
        // activity was stopped before its first draw, so make sure one is pending.
        scheduleTempBackgroundRemoval();
    }

    @Override
    public ResourceManager getResourceManager() {
        return mCompositorView.getResourceManager();
    }

    /**
     * @return The {@link DynamicResourceLoader} for registering resources.
     */
    public DynamicResourceLoader getDynamicResourceLoader() {
        return mCompositorView.getResourceManager().getDynamicResourceLoader();
    }

    public void addFrameRequestObserver(FrameRequestObserver o) {
        mFrameRequestObservers.addObserver(o);
    }

    public void removeFrameRequestObserver(FrameRequestObserver o) {
        mFrameRequestObservers.removeObserver(o);
    }

    // TouchEventProvider implementation.

    @Override
    public void addTouchEventObserver(TouchEventObserver o) {
        boolean added = mTouchEventObservers.addObserver(o);
        if (added && o.mayInterceptTouchSequenceInWebContents()) {
            mActiveTouchInterceptors += 1;
            if (mActiveTouchInterceptors == 1) {
                mCompositorView.setHasActiveTouchInterceptors(true);
            }
        }
    }

    @Override
    public void removeTouchEventObserver(TouchEventObserver o) {
        boolean removed = mTouchEventObservers.removeObserver(o);
        if (removed && o.mayInterceptTouchSequenceInWebContents()) {
            mActiveTouchInterceptors -= 1;
            if (mActiveTouchInterceptors == 0) {
                mCompositorView.setHasActiveTouchInterceptors(false);
            }
        }
    }

    @Override
    public boolean onInterceptTouchEvent(MotionEvent e) {
        super.onInterceptTouchEvent(e);
        for (TouchEventObserver o : mTouchEventObservers) {
            if (o.onInterceptTouchEvent(e)) return true;
        }

        if (mLayoutManager == null) return false;

        int actionMasked = SPenSupport.convertSPenEventAction(e.getActionMasked());
        if (actionMasked == MotionEvent.ACTION_DOWN) {
            // The touch is for one tab only. This view cannot tell yet which tab that is, so
            // every foreground tab gets the offsets. A tab uses its offsets only for the events
            // that it gets.
            // TODO(crbug.com/590252660): Pass the event only to the tab that it is for.
            for (ForegroundTabHolder holder : mForegroundTabHolders) {
                EventOffsetHandler handler = holder.getEventOffsetHandler();
                if (handler != null) handler.onInterceptTouchDownEvent(e);
            }
        }
        return mLayoutManager.onInterceptMotionEvent(e, mIsKeyboardShowing, EventType.TOUCH);
    }

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        super.onTouchEvent(e);
        for (TouchEventObserver o : mTouchEventObservers) {
            if (o.onTouchEvent(e)) return true;
        }

        boolean consumed = mLayoutManager != null && mLayoutManager.onTouchEvent(e);
        // TODO(crbug.com/590252660): Pass the event only to the tab that it is for.
        for (ForegroundTabHolder holder : mForegroundTabHolders) {
            EventOffsetHandler handler = holder.getEventOffsetHandler();
            if (handler != null) handler.onTouchEvent(e);
        }
        return consumed;
    }

    @Override
    public boolean dispatchGenericMotionEvent(MotionEvent e) {
        if (mLayoutManager != null && mLayoutManager.dispatchGenericMotionEvent(e)) {
            return true;
        }
        return super.dispatchGenericMotionEvent(e);
    }

    private void updateIsInGesture(MotionEvent e) {
        int eventAction = e.getActionMasked();
        if (eventAction == MotionEvent.ACTION_DOWN
                || eventAction == MotionEvent.ACTION_POINTER_DOWN) {
            mInGesture = true;
        } else if (eventAction == MotionEvent.ACTION_CANCEL
                || eventAction == MotionEvent.ACTION_UP) {
            mInGesture = false;
            tryUpdateControlsAndWebContentsSizing();
        }
    }

    private void updateInMotion() {
        // TODO(crbug.com/40244051): Track fling as well.
        boolean inMotion = false;
        for (ForegroundTabHolder holder : mForegroundTabHolders) {
            inMotion |= holder.isInMotion();
        }
        mInMotionSupplier.set(inMotion);
        for (ForegroundTabHolder holder : mForegroundTabHolders) {
            holder.setDeferKeepScreenOnChanges(inMotion);
        }
    }

    /**
     * Aggregated supplier for whether the compositor's content is moving. Currently tracking in
     * touch event and in scroll event. Performance is critical while this supplier returns true,
     * and clients that have expensive operations may consider deferring until after the motion is
     * over.
     */
    public NonNullObservableSupplier<Boolean> getInMotionSupplier() {
        return mInMotionSupplier;
    }

    @Override
    public boolean onInterceptHoverEvent(MotionEvent e) {
        // TODO(crbug.com/590252660): Pass the event only to the tab that it is for.
        for (ForegroundTabHolder holder : mForegroundTabHolders) {
            EventOffsetHandler handler = holder.getEventOffsetHandler();
            if (handler != null) handler.onInterceptHoverEvent(e);
        }
        if (mLayoutManager == null) return super.onInterceptHoverEvent(e);
        return mLayoutManager.onInterceptMotionEvent(e, mIsKeyboardShowing, EventType.HOVER);
    }

    @Override
    public boolean onHoverEvent(MotionEvent e) {
        super.onHoverEvent(e);
        boolean consumed = mLayoutManager != null && mLayoutManager.onHoverEvent(e);
        // TODO(crbug.com/590252660): Pass the event only to the tab that it is for.
        for (ForegroundTabHolder holder : mForegroundTabHolders) {
            EventOffsetHandler handler = holder.getEventOffsetHandler();
            if (handler != null) handler.onHoverEvent(e);
        }
        return consumed;
    }

    @Override
    public boolean dispatchHoverEvent(MotionEvent e) {
        if (mNodeProvider != null) {
            if (mNodeProvider.dispatchHoverEvent(e)) {
                return true;
            }
        }
        return super.dispatchHoverEvent(e);
    }

    @Override
    public boolean dispatchDragEvent(DragEvent e) {
        // A drag can move from one foreground tab to the other, so every foreground tab gets the
        // offsets.
        for (ForegroundTabHolder holder : mForegroundTabHolders) {
            EventOffsetHandler handler = holder.getEventOffsetHandler();
            if (handler != null) handler.onPreDispatchDragEvent(e.getAction(), 0.f, 0.f);
        }
        if (e.getAction() == DragEvent.ACTION_DRAG_STARTED) {
            trackDragSource();
        } else if (e.getAction() == DragEvent.ACTION_DROP) {
            DragAndDropPermissions permissions =
                    DragAndDropPermissionsUtils.requestPermissions(mActivity, e);
            if (permissions != null) mDragAndDropPermissions.add(permissions);
            // Content URIs in the drop are only used if this drop granted permissions for them.
            // TODO(crbug.com/590252660): Tell the foreground tab that gets the drop.
            WebContents webContents = getFirstForegroundTabHolder().getWebContents();
            if (webContents != null) {
                webContents.getEventForwarder().setDropUriPermissionsGranted(permissions != null);
            }
        }
        boolean ret = super.dispatchDragEvent(e);
        if (e.getAction() == DragEvent.ACTION_DRAG_ENDED) {
            maybeEndDragInDetachedSource(e);
        }
        for (ForegroundTabHolder holder : mForegroundTabHolders) {
            EventOffsetHandler handler = holder.getEventOffsetHandler();
            if (handler != null) handler.onPostDispatchDragEvent(e.getAction());
        }
        return ret;
    }

    /**
     * Remembers the ContentView of the foreground tab that the starting drag came from, if it came
     * from one.
     */
    private void trackDragSource() {
        mDragSourceContentView = null;
        for (ForegroundTabHolder holder : mForegroundTabHolders) {
            ContentView contentView = holder.getContentView();
            if (isDragStartedFrom(contentView)) {
                mDragSourceContentView = contentView;
                return;
            }
        }
    }

    /**
     * Sends ACTION_DRAG_ENDED to the drag source if it didn't get it from Android. Without this,
     * the source web contents stays in drag mode and ignores input.
     */
    private void maybeEndDragInDetachedSource(DragEvent e) {
        ContentView source = mDragSourceContentView;
        mDragSourceContentView = null;
        // The drag state resets once the source handles ACTION_DRAG_ENDED, so this only runs if the
        // source didn't get the event, e.g. because it was removed from the view hierarchy.
        if (source == null || !isDragStartedFrom(source)) return;
        // Detaching a view mid-drag clears its interest in the drag, so ViewGroup#dispatchDragEvent
        // would drop this event. Deliver it the way View#dispatchDragEvent does: to the drag
        // listeners, then to the view itself.
        if (!source.onDrag(source, e)) source.onDragEvent(e);
    }

    /** Returns whether a drag started from the given ContentView and hasn't ended there yet. */
    private static boolean isDragStartedFrom(@Nullable ContentView contentView) {
        WebContents webContents = contentView != null ? contentView.getWebContents() : null;
        if (webContents == null || webContents.isDestroyed()) return false;
        ViewAndroidDelegate delegate = webContents.getViewAndroidDelegate();
        DragStateTracker tracker = delegate != null ? delegate.getDragStateTracker() : null;
        return tracker != null && tracker.isDragStarted();
    }

    @Override
    public boolean dispatchTouchEvent(MotionEvent e) {
        assert e != null : "The motion event dispatched shouldn't be null!";
        if (mNativeInitialized) {
            InputHintChecker.onCompositorViewHolderTouchEvent();
        }
        updateIsInGesture(e);
        for (TouchEventObserver o : mTouchEventObservers) {
            if (o.dispatchTouchEvent(e)) return true;
        }

        // This is where input events go from android through native to the web content. This
        // process is latency sensitive. Ideally observers that might be expensive, such as
        // notifying in motion, should be done after this.
        boolean handled = super.dispatchTouchEvent(e);

        updateInMotion();
        return handled;
    }

    /**
     * @return The {@link LayoutManagerImpl} associated with this view.
     */
    public LayoutManagerImpl getLayoutManager() {
        return mLayoutManager;
    }

    /**
     * @return The SurfaceView proxy used by the Compositor.
     */
    public CompositorView getCompositorView() {
        return mCompositorView;
    }

    /**
     * @return The active {@link android.view.SurfaceView} of the Compositor.
     */
    public @Nullable View getActiveSurfaceView() {
        return mCompositorView.getActiveSurfaceView();
    }

    public Size getLastNormalSize() {
        updateCachedSizes();
        return new Size(mLastNormalSize.x, mLastNormalSize.y);
    }

    @VisibleForTesting
    @Nullable Tab getCurrentTab() {
        if (mLayoutManager == null || mTabModelSelector == null) return null;
        Tab currentTab = mTabModelSelector.getCurrentTab();

        // If the tab model selector doesn't know of a current tab, use the last visible one.
        // TODO(crbug.com/590252660): Decide which tab to use when two tabs are shown.
        if (currentTab == null) currentTab = getFirstForegroundTabHolder().getTab();

        return currentTab;
    }

    /**
     * Returns the first of {@link #mForegroundTabHolders}. In single-tab mode, its tab is the tab
     * that this view shows.
     */
    // TODO(crbug.com/590252660): Remove this method. Its callers handle only the first foreground
    // tab, and none of them is meant to stay that way. Each call has a TODO for what it has to
    // handle. In the end, every caller should loop over mForegroundTabHolders. A caller that
    // needs one tab, for example the current tab, should look for it in that loop.
    private ForegroundTabHolder getFirstForegroundTabHolder() {
        return mForegroundTabHolders[0];
    }

    /** Returns whether one of {@link #mForegroundTabHolders} holds {@code tab}. */
    private boolean isForegroundTab(Tab tab) {
        for (ForegroundTabHolder holder : mForegroundTabHolders) {
            if (holder.getTab() == tab) return true;
        }
        return false;
    }

    /** Returns whether any of {@link #mForegroundTabHolders} has a tab. */
    private boolean hasForegroundTab() {
        for (ForegroundTabHolder holder : mForegroundTabHolders) {
            if (holder.getTab() != null) return true;
        }
        return false;
    }

    /**
     * Returns whether any foreground tab shows a native page whose view is attached to the window.
     */
    private boolean isAnyForegroundNativePageAttached() {
        for (ForegroundTabHolder holder : mForegroundTabHolders) {
            Tab tab = holder.getTab();
            if (tab != null && tab.isNativePage() && isAttachedToWindow(tab.getView())) {
                return true;
            }
        }
        return false;
    }

    /** Returns whether the content of any foreground tab is scrolling. */
    private boolean isAnyContentViewScrolling() {
        for (ForegroundTabHolder holder : mForegroundTabHolders) {
            if (holder.isContentViewScrolling()) return true;
        }
        return false;
    }

    @Override
    protected void onSizeChanged(int w, int h, int oldw, int oldh) {
        super.onSizeChanged(w, h, oldw, oldh);

        // Tell the virtual keyboard state whether the keyboard can be the reason for this size
        // change.
        //
        // During active virtual keyboard transitions, width is invariant (w == oldw) and either
        // isKeyboardShowing() or webContentsHeightInset is non-zero.
        boolean isKeyboardTransition =
                w == oldw
                        && (KeyboardVisibilityDelegate.getInstance().isKeyboardObscuring(this)
                                || (mApplicationBottomInsetSupplier != null
                                        && mApplicationBottomInsetSupplier.getInsets()
                                                        .webContentsHeightInset
                                                != 0));
        for (ForegroundTabHolder holder : mForegroundTabHolders) {
            VirtualKeyboardState virtualKeyboardState = holder.getVirtualKeyboardState();
            virtualKeyboardState.onViewportSizeChanged(isKeyboardTransition);
            // Sizing a tab refreshes its stable WebContents heights. A ForegroundTabHolder without
            // a tab is not sized, so its heights would stay at the values for the old size.
            if (holder.getTab() == null && !isKeyboardTransition) {
                virtualKeyboardState.clearStableWebContentsHeights();
            }
        }

        if (mTabModelSelector == null) return;

        boolean skipDetachedBackgroundTabs =
                ChromeFeatureList.sSkipDetachedTabResizeOnSizeChanged.isEnabled();
        Tab currentTab = skipDetachedBackgroundTabs ? getCurrentTab() : null;
        Layout activeLayout =
                skipDetachedBackgroundTabs && mLayoutManager != null
                        ? mLayoutManager.getActiveLayout()
                        : null;
        LayoutTab[] layoutTabs = activeLayout != null ? activeLayout.getLayoutTabsToRender() : null;
        for (TabModel tabModel : mTabModelSelector.getModels()) {
            for (Tab tab : tabModel) {
                if (tab == null) continue;
                if (!skipDetachedBackgroundTabs) {
                    updateWebContentsSize(tab);
                    continue;
                }
                WebContents webContents = tab.getWebContents();
                boolean shouldUpdateSize =
                        tab == currentTab
                                || isForegroundTab(tab)
                                || isAttachedToWindow(tab.getView())
                                || isAttachedToWindow(tab.getContentView())
                                || (webContents != null && webContents.isBeingCaptured());
                if (!shouldUpdateSize && layoutTabs != null) {
                    for (LayoutTab layoutTab : layoutTabs) {
                        if (layoutTab != null && layoutTab.getId() == tab.getId()) {
                            shouldUpdateSize = true;
                            break;
                        }
                    }
                }
                if (shouldUpdateSize) {
                    updateWebContentsSize(tab);
                }
            }
        }
    }

    /**
     * Updates the size of the WebContents of every foreground tab.
     *
     * @see #updateWebContentsSize(Tab)
     */
    void updateWebContentsSize() {
        for (ForegroundTabHolder holder : mForegroundTabHolders) {
            updateWebContentsSize(holder.getTab());
        }
    }

    /**
     * Ensures the tab-backed webContents' size is up to date.
     *
     * <p>Using this view's current size, taking into account the current state of UI like the
     * virtual keyboard and browser controls and resizes as well as the virtual keyboard resizing
     * mode, updates the size of the given Tab's WebContents. If the given view isn't attached to
     * the Window, this method will force it to layout and use that size.
     *
     * @param tab {@link Tab} for which the size of the view is set.
     */
    @VisibleForTesting
    void updateWebContentsSize(@Nullable Tab tab) {
        if (tab == null) return;

        WebContents webContents = tab.getWebContents();
        ContentView view = tab.getContentView();
        if (webContents == null || view == null) return;

        boolean sideUiEnabled =
                AndroidSidePanelEnabledFn.isEnabled()
                        || VerticalTabUtils.isVerticalTabsEligible(mActivity);
        if (sideUiEnabled
                && mSideUiStateProvider == null
                && mSideUiStateProviderSupplier != null
                && webContents.getWidth() > 0
                && !webContents.isBeingCaptured()) {
            // During Activity recreation, reparented tabs are attached in
            // ChromeTabbedActivity.initializeState() before
            // TabbedRootUiCoordinator.initializeSideUi() resolves mSideUiStateProviderSupplier
            // during ChromeTabbedActivity.finishNativeInitialization(). Defer resizing
            // already-sized WebContents until the provider is available so we don't transiently
            // expand to full window width and clamp scroll position.
            return;
        }

        Point viewportSize = getViewportSize();
        int width = viewportSize.x;
        int height = viewportSize.y;

        if (ChromeFeatureList.sVirtualKeyboardTransientInnerHeightFix.isEnabled()
                && mDeferredWebContentsHeightInsetUpdate != null
                && mLastViewportHeightForWebContentsSizing != null
                && height != mLastViewportHeightForWebContentsSizing) {
            commitDeferredWebContentsHeightInsetAfterLayout();
        }
        mLastViewportHeightForWebContentsSizing = height;

        // The view size takes into account side-anchored UI whose width should be subtracted from
        // the view if they are visible, therefore shrinking the Blink-side view size.
        int horizontalViewportInsets = 0;
        int sideUiLeftMargin = 0;
        if (sideUiEnabled && mSideUiStateProvider != null) {
            SideUiSpecs sideUiSpecs = mSideUiStateProvider.getExpectedSideUiSpecsForTab(tab);
            sideUiLeftMargin = sideUiSpecs.getReservedWidth(AnchorSide.LEFT);
            horizontalViewportInsets =
                    sideUiLeftMargin + sideUiSpecs.getReservedWidth(AnchorSide.RIGHT);
        }
        if (ChromeFeatureList.sSkipDetachedTabResizeOnSizeChanged.isEnabled()) {
            view.setContentOffsetXPix(sideUiLeftMargin);
        } else {
            // TODO(crbug.com/590252660): Handle every foreground tab here.
            ContentView cv = getFirstForegroundTabHolder().getContentView();
            if (cv != null) cv.setContentOffsetXPix(sideUiLeftMargin);
        }

        // The view size takes into account of the browser controls whose height should be
        // subtracted from the view if they are visible, therefore shrink Blink-side view size.
        // TODO(crbug.com/40767446): Centralize the logic for calculating bottom insets by
        // merging them into ApplicationBottomInsetSupplier.
        int controlsInsets = 0;
        if (mBrowserControlsManager != null) {
            int controlsMinHeight =
                    mBrowserControlsManager.getTopControlsMinHeight()
                            + mBrowserControlsManager.getBottomControlsMinHeight();
            int controlsHeight =
                    mBrowserControlsManager.getTopControlsHeight()
                            + mBrowserControlsManager.getBottomControlsHeight();
            controlsInsets = mControlsResizeView ? controlsHeight : controlsMinHeight;
        }

        // In OVERLAYS_CONTENT/RESIZES_VISUAL, webContentsHeightInset can be negative to
        // outset the WebContents and counter the Android View resize caused by the keyboard.
        int webContentsHeightInset = getEffectiveWebContentsHeightInset();
        int verticalViewportInsets = controlsInsets + webContentsHeightInset;

        int webContentsWidth = width - horizontalViewportInsets;
        int webContentsHeight = height - verticalViewportInsets;

        // mKeyboardStateProvider needs mApplicationBottomInsetSupplier, so the height is only
        // clamped while that is set.
        VirtualKeyboardState virtualKeyboardState = getVirtualKeyboardState(tab);
        if (mApplicationBottomInsetSupplier != null) {
            webContentsHeight =
                    virtualKeyboardState.clampWebContentsHeight(
                            mVirtualKeyboardMode, webContentsHeight, mKeyboardStateProvider);
        }

        if (isAttachedToWindow(view)) {
            webContents.setSize(webContentsWidth, webContentsHeight);

            // Dispatch the geometrychange JavaScript event to the page.
            // TODO(bokan): This doesn't belong in updateWebContentsSize. Ideally the content/ layer
            // would listen to changes in keyboard state and dispatch this event itself.
            if (mVirtualKeyboardMode == VirtualKeyboardMode.OVERLAYS_CONTENT) {
                int geometryChangeWidth =
                        BaseFeatureList.sVirtualKeyboardGeometryAndInsetFixes.isEnabled()
                                ? webContentsWidth
                                : width;
                notifyVirtualKeyboardOverlayGeometryChangeEvent(
                        virtualKeyboardState, geometryChangeWidth, webContentsHeight, webContents);
            }
        } else {
            // Need to call layout() for the following View if it is not attached to the view
            // hierarchy. Calling {@code view.onSizeChanged()} is dangerous because if the View has
            // a different size than the WebContents, it might think a future size update is a NOOP
            // and not call onSizeChanged() on the WebContents.
            view.measure(
                    MeasureSpec.makeMeasureSpec(width, MeasureSpec.EXACTLY),
                    MeasureSpec.makeMeasureSpec(height, MeasureSpec.EXACTLY));
            view.layout(0, 0, view.getMeasuredWidth(), view.getMeasuredHeight());
            webContents.setSize(webContentsWidth, webContentsHeight);

            requestRender();
        }
    }

    private static boolean isAttachedToWindow(@Nullable View view) {
        return view != null && view.getWindowToken() != null;
    }

    @VirtualKeyboardMode.EnumType
    private int defaultVirtualKeyboardMode() {
        if (mPrefService.getBoolean(Pref.VIRTUAL_KEYBOARD_RESIZES_LAYOUT_BY_DEFAULT)) {
            return VirtualKeyboardMode.RESIZES_CONTENT;
        }
        return VirtualKeyboardMode.RESIZES_VISUAL;
    }

    /**
     * Notifies geometrychange event to JS.
     *
     * @param virtualKeyboardState The virtual keyboard state of the tab of {@code webContents}.
     * @param viewportWidth Width of the viewport in px.
     * @param viewportHeight Height of the viewport in px.
     * @param webContents Active WebContent for which this event needs to be fired.
     */
    private void notifyVirtualKeyboardOverlayGeometryChangeEvent(
            VirtualKeyboardState virtualKeyboardState,
            int viewportWidth,
            int viewportHeight,
            WebContents webContents) {
        assert mVirtualKeyboardMode == VirtualKeyboardMode.OVERLAYS_CONTENT;

        int keyboardHeight =
                KeyboardVisibilityDelegate.getInstance()
                        .calculateTotalKeyboardHeight(this.getRootView());
        // Fullscreen viewports extend behind system bars. In this state, the keyboard height
        // reported by the delegate may not match the actual IME inset. Retrieve the raw IME inset
        // from WindowInsets to ensure we have the correct keyboard height, which also correctly
        // accounts for different navigation bar modes (e.g., 3-button vs gesture).
        if (BaseFeatureList.sVirtualKeyboardGeometryAndInsetFixes.isEnabled()
                && mShowingFullscreen
                && getRootView().getRootWindowInsets() != null) {
            WindowInsetsCompat windowInsetsCompat =
                    WindowInsetsCompat.toWindowInsetsCompat(
                            getRootView().getRootWindowInsets(), getRootView());
            int imeHeight = windowInsetsCompat.getInsets(WindowInsetsCompat.Type.ime()).bottom;
            if (imeHeight > 0) {
                keyboardHeight = imeHeight;
            }
        }

        boolean keyboardVisible = keyboardHeight > 0;
        if (!keyboardVisible && virtualKeyboardState.isLastOverlayRectEmpty()) {
            return;
        }

        virtualKeyboardState.setIsLastOverlayRectEmpty(!keyboardVisible);
        if (keyboardVisible) {
            // Fire geometrychange event to JS.
            if (BaseFeatureList.sVirtualKeyboardGeometryAndInsetFixes.isEnabled()) {
                // The virtual keyboard rectangle is specified relative to the application
                // viewport's origin. Assuming a bottom-docked keyboard, y is the top edge from
                // that origin.
                int keyboardTop = Math.max(0, viewportHeight - keyboardHeight);
                notifyVirtualKeyboardOverlayRect(
                        webContents, 0, keyboardTop, viewportWidth, keyboardHeight);
            } else {
                // Legacy behavior uses root visible frame origin.
                Rect appRect = new Rect();
                getRootView().getWindowVisibleDisplayFrame(appRect);
                notifyVirtualKeyboardOverlayRect(
                        webContents, appRect.left, appRect.top, viewportWidth, keyboardHeight);
            }
        } else {
            // Keyboard has hidden.
            notifyVirtualKeyboardOverlayRect(webContents, 0, 0, 0, 0);
        }
    }

    @Override
    public void onSurfaceResized(int width, int height) {
        // TODO(crbug.com/590252660): Update the WebContents of every foreground tab.
        ForegroundTabHolder holder = getFirstForegroundTabHolder();
        View view = holder.getContentView();
        WebContents activeWebContents = holder.getWebContents();
        if (view != null && activeWebContents != null) {
            onPhysicalBackingSizeChanged(activeWebContents, width, height);
        }

        // Background tabs skip physical surface updates to save resources.
        // However, if a tab is being captured (e.g., screen sharing), it actively
        // draws frames. We must sync its physical size here to prevent the video
        // capture stream from freezing due to a frame containment failure.
        // Captured tabs are synced whether or not this view shows a tab.
        syncBackgroundCapturedTabsPhysicalSize(activeWebContents, width, height);
    }

    private void syncBackgroundCapturedTabsPhysicalSize(
            @Nullable WebContents activeWebContents, int width, int height) {
        if (mTabModelSelector == null) return;

        for (TabModel tabModel : mTabModelSelector.getModels()) {
            for (Tab tab : tabModel) {
                if (tab == null) continue;
                WebContents tabWebContents = tab.getWebContents();
                if (tabWebContents != null
                        && tabWebContents != activeWebContents
                        && tabWebContents.isBeingCaptured()) {
                    onPhysicalBackingSizeChanged(tabWebContents, width, height);
                }
            }
        }
    }

    private void onPhysicalBackingSizeChanged(WebContents webContents, int width, int height) {
        if (mCompositorView != null) {
            mCompositorView.onPhysicalBackingSizeChanged(webContents, width, height);
        }
    }

    private void onControlsResizeViewChanged(
            @Nullable WebContents webContents, boolean controlsResizeView) {
        if (webContents != null && mCompositorView != null) {
            mCompositorView.onControlsResizeViewChanged(webContents, controlsResizeView);
        }
    }

    /**
     * Fires geometrychange event to JS with the keyboard rectangle.
     *
     * @param webContents Active WebContent for which this event needs to be fired.
     * @param x Keyboard rectangle left in viewport client coordinates, or 0 when hidden.
     * @param y Keyboard rectangle top in viewport client coordinates, or 0 when hidden.
     * @param width Keyboard rectangle width, or 0 when hidden.
     * @param height Keyboard rectangle height, or 0 when hidden.
     */
    @VisibleForTesting
    void notifyVirtualKeyboardOverlayRect(
            WebContents webContents, int x, int y, int width, int height) {
        if (mCompositorView != null) {
            mCompositorView.notifyVirtualKeyboardOverlayRect(webContents, x, y, width, height);
        }
    }

    /** Called whenever the host activity is started. */
    public void onStart() {
        if (mBrowserControlsManager != null) {
            mBrowserControlsManager.addObserver(this);
        }
        requestRender();
    }

    /** Called whenever the host activity is stopped. */
    public void onStop() {
        if (mBrowserControlsManager != null
                && !ChromeFeatureList.sBrowserControlsPersistsOnCvh.isEnabled()) {
            mBrowserControlsManager.removeObserver(this);
        }
    }

    @Override
    public void onControlsOffsetChanged(
            int topOffset,
            int topControlsMinHeightOffset,
            boolean topControlsMinHeightChanged,
            int bottomOffset,
            int bottomControlsMinHeightOffset,
            boolean bottomControlsMinHeightChanged,
            boolean requestNewFrame,
            boolean isVisibilityForced) {
        if (!isVisibilityForced && getResourceManager() != null) {
            getResourceManager()
                    .assertResourceExists(AndroidResourceType.DYNAMIC, R.id.control_container);
        }

        onViewportChanged();

        // TODO(crbug.com/415825206): Revisit when requestNewFrame is set to true, it currently
        // depends on the controls' hidden ratio, but I don't think that's right.
        boolean scrollingWithBciv = mInGesture || isAnyContentViewScrolling();
        if ((requestNewFrame || topControlsMinHeightChanged || bottomControlsMinHeightChanged)
                && !scrollingWithBciv) {
            requestRender();
        }

        updateContentViewChildrenDimension();
    }

    @Override
    public void onBottomControlsHeightChanged(
            int bottomControlsHeight, int bottomControlsMinHeight) {
        if (!hasForegroundTab()) return;
        onBrowserControlsHeightChanged();
        updateWebContentsSize();
        onViewportChanged();
    }

    @Override
    public void onTopControlsHeightChanged(int topControlsHeight, int topControlsMinHeight) {
        if (!hasForegroundTab()) return;
        onBrowserControlsHeightChanged();
        updateWebContentsSize();
        onViewportChanged();
    }

    /**
     * Notify the {@link WebContents} of every foreground tab of the browser controls height
     * changes. Unlike #updateWebContentsSize, this will make sure the renderer's properties are
     * updated even if the size didn't change.
     */
    private void onBrowserControlsHeightChanged() {
        for (ForegroundTabHolder holder : mForegroundTabHolders) {
            WebContents webContents = holder.getWebContents();
            if (webContents != null) webContents.notifyBrowserControlsHeightChanged();
        }
    }

    /**
     * Tells the {@link WebContents} of every foreground tab whether the browser controls resize the
     * view.
     */
    private void notifyControlsResizeViewChanged() {
        for (ForegroundTabHolder holder : mForegroundTabHolders) {
            onControlsResizeViewChanged(holder.getWebContents(), mControlsResizeView);
        }
    }

    /**
     * Attempts to update browser controls sizing state and then synchronizes the WebContents size
     * based on the current viewport and insets. No-op if the user is currently scrolling or in a
     * gesture.
     */
    private void tryUpdateControlsAndWebContentsSizing() {
        if (mInGesture || isAnyContentViewScrolling()) return;
        boolean controlsResizeViewChanged = false;
        if (mBrowserControlsManager != null) {
            // Update content viewport size only if the browser controls are not moving, i.e. not
            // scrolling or animating.
            if (!BrowserControlsUtils.areBrowserControlsIdle(mBrowserControlsManager)) return;

            boolean controlsResizeView =
                    BrowserControlsUtils.controlsResizeView(mBrowserControlsManager);
            if (controlsResizeView != mControlsResizeView) {
                mControlsResizeView = controlsResizeView;
                controlsResizeViewChanged = true;
            }
        }
        // Reflect the changes that may have happened in in view/control size.
        updateWebContentsSize();
        if (controlsResizeViewChanged) {
            // Send this after updateWebContentsSize, so that RenderWidgetHost doesn't
            // SynchronizeVisualProperties in a partly-updated state.
            notifyControlsResizeViewChanged();
        }
    }

    ///////////////////////////////////////////////////////////////////////////////////////////////
    //                 Start of SideUiObserver Implementation                                    //
    ///////////////////////////////////////////////////////////////////////////////////////////////

    @Override
    public @Nullable Transition onPreSideUiSpecsChange(
            SideUiSpecs sideUiSpecs, UiUpdateRequest request) {
        // TODO(crbug.com/590252660): Animate the view of every foreground tab.
        ForegroundTabHolder holder = getFirstForegroundTabHolder();
        View trackedTabView = holder.getTrackedTabView();
        Tab foregroundTab = holder.getTab();
        if (mSideUiStateProvider == null || foregroundTab == null || trackedTabView == null) {
            return null;
        }

        WebContents webContents = foregroundTab.getWebContents();
        if (webContents == null) return null;

        // TODO(crbug.com/515834044): Investigate adding a Transition to instead resize WebContents
        //  in the middle of the Transition to make the transition a bit smoother.

        // TODO(crbug.com/513304704): Add tests covering the Java View Transitions.
        // Apply a ChangeBounds() to the view and all its descendants to make sure any changes are
        // properly animated. If this isn't applied to all the descendant Views, the animation may
        // not be triggered at all.
        ChangeBounds changeBounds = new ChangeBounds();
        Collection<View> descendants = new ArrayList<>();
        changeBounds.addTarget(trackedTabView);
        ViewUtils.getAllDescendants(trackedTabView, descendants, emptySet());
        for (View view : descendants) {
            changeBounds.addTarget(view);
        }
        return changeBounds;
    }

    @Override
    public void onSideUiSpecsChangeStarted(SideUiSpecs sideUiSpecs, UiUpdateRequest request) {
        if (request.mSuppressAnimations) return;
        // Trigger changes to Java Views, but delay any direct changes to composited views until
        // #onSideUiSpecsChangeCompleted().
        repositionTabViewForSideUi(sideUiSpecs);
        // Padding will not be animated by the Transition as doing so would request a layout on
        // every frame. Instead, padding is allowed to remain at its final state during a
        // Transition. Disable clipToPadding to prevent clipping during the Transition. This will
        // be reset on Transition end.
        // TODO(crbug.com/521963994): Investigate alternatives, as this would still cause jank if a
        //  native page relies on padding clipping.
        disableClipToPaddingForVisibleTab();
    }

    @Override
    public void onSideUiSpecsChangeCompleted(SideUiSpecs sideUiSpecs, UiUpdateRequest request) {
        updateForSideUiSpecs(
                sideUiSpecs, /* isLiveResize= */ request.mUpdateReason == UpdateReason.RESIZE_LIVE);
        if (!request.mSuppressAnimations) {
            resetClipToPadding();
        }
    }

    ///////////////////////////////////////////////////////////////////////////////////////////////
    //                 End of SideUiObserver Implementation                                      //
    ///////////////////////////////////////////////////////////////////////////////////////////////

    /**
     * Resizes and repositions the content to account for the given {@link SideUiSpecs}.
     *
     * @param sideUiSpecs The {@link SideUiSpecs} to apply.
     * @param isLiveResize Whether the update is part of a live resize drag.
     */
    private void updateForSideUiSpecs(SideUiSpecs sideUiSpecs, boolean isLiveResize) {
        if (isLiveResize) {
            // Translate the composited layer without resizing WebContents during a live drag,
            // avoiding per-frame layout passes that cause jank.
            applySideUiContentOffsetX(sideUiSpecs);
        } else {
            // Delay #updateWebContentsSize to the end of the task queue. Some side panel instances
            // rapidly close and re-open the side panel, which can cause a flicker if the web
            // contents are updated synchronously.
            post(
                    () -> {
                        updateWebContentsSize();
                        applySideUiContentOffsetX(sideUiSpecs);
                    });
        }

        repositionTabViewForSideUi(sideUiSpecs, isLiveResize);
        onViewportChanged();
        // TODO(crbug.com/483748424): Update #getWindowViewport and #getVisibleViewport through
        //  #onViewportChanged as well. This change is not trivial, since other items, such as
        //  the tab strip, infer their bounds from the viewport. For SidePanel, however, we only
        //  want to resize the WebContents, and not the tab strip. As such, we need to decouple
        //  the viewport bounds from these items.
    }

    private void repositionTabViewForSideUi() {
        // TODO(crbug.com/590252660): Reposition the view of every foreground tab.
        Tab foregroundTab = getFirstForegroundTabHolder().getTab();
        if (mSideUiStateProvider == null || foregroundTab == null) return;

        repositionTabViewForSideUi(
                mSideUiStateProvider.getExpectedSideUiSpecsForTab(foregroundTab),
                /* isLiveResize= */ false);
    }

    private void repositionTabViewForSideUi(SideUiSpecs sideUiSpecs) {
        repositionTabViewForSideUi(sideUiSpecs, /* isLiveResize= */ false);
    }

    /**
     * Repositions the visible tab's custom view or native page to account for the given {@link
     * SideUiSpecs}.
     *
     * @param sideUiSpecs The {@link SideUiSpecs} to apply.
     * @param isLiveResize Whether the update is part of a live resize drag. If true, the view is
     *     only translated, keeping its committed width, the same way the composited web contents
     *     are only offset during a drag. This avoids a layout pass of the view on every drag frame.
     *     The margins are applied once the resize is committed.
     */
    private void repositionTabViewForSideUi(SideUiSpecs sideUiSpecs, boolean isLiveResize) {
        // TODO(crbug.com/590252660): Reposition the view of every foreground tab.
        ForegroundTabHolder holder = getFirstForegroundTabHolder();
        View trackedTabView = holder.getTrackedTabView();
        Tab foregroundTab = holder.getTab();
        if (mSideUiStateProvider == null || trackedTabView == null || foregroundTab == null) {
            return;
        }

        // Only reposition custom views and native pages. Do not reposition ContentView.
        if (!foregroundTab.isShowingCustomView() && !foregroundTab.isNativePage()) {
            return;
        }

        MarginLayoutParams layoutParams = (MarginLayoutParams) trackedTabView.getLayoutParams();
        // Layout parameters can be null if the view is not yet attached to the view hierarchy
        // or fully initialized (e.g. during tab reparenting).
        // TODO(b/496307238): verify if need to explicitly trigger repositionTabViewForSideUi again
        // after layout params are set.
        if (layoutParams == null) return;
        @Px int leftReservedWidth = sideUiSpecs.getReservedWidth(AnchorSide.LEFT);
        if (isLiveResize) {
            trackedTabView.setTranslationX(leftReservedWidth - layoutParams.leftMargin);
            return;
        }
        // Drop any translation left over from a live resize drag.
        trackedTabView.setTranslationX(0);
        layoutParams.leftMargin = leftReservedWidth;
        layoutParams.rightMargin = sideUiSpecs.getReservedWidth(AnchorSide.RIGHT);
        trackedTabView.setLayoutParams(layoutParams);
    }

    /** Calls {@code #setClipToPadding(false)} for the visible tab's View subtree. */
    private void disableClipToPaddingForVisibleTab() {
        // TODO(crbug.com/590252660): Do this for the view of every foreground tab.
        ForegroundTabHolder holder = getFirstForegroundTabHolder();
        View trackedTabView = holder.getTrackedTabView();
        if (trackedTabView == null) return;
        if (mResetClipToPaddingRunnable != null) resetClipToPadding();

        // Skip for NTP as the scrollable MV tiles depend on padding clipping.
        Tab foregroundTab = holder.getTab();
        if (foregroundTab != null && UrlUtilities.isNtpUrl(foregroundTab.getUrl())) {
            return;
        }

        Map<ViewGroup, Boolean> initialClipToPadding = new ArrayMap<>();
        Collection<View> descendants = new ArrayList<>();

        ViewUtils.getAllDescendants(trackedTabView, descendants, emptySet());
        for (View view : descendants) {
            if (view instanceof ViewGroup viewGroup) {
                initialClipToPadding.put(viewGroup, viewGroup.getClipToPadding());
                viewGroup.setClipToPadding(false);
            }
        }

        mResetClipToPaddingRunnable =
                () -> {
                    for (Entry<ViewGroup, Boolean> entry : initialClipToPadding.entrySet()) {
                        entry.getKey().setClipToPadding(entry.getValue());
                    }
                };
    }

    /** Runs then nulls the reset runnable from {@link #disableClipToPaddingForVisibleTab()}. */
    private void resetClipToPadding() {
        if (mResetClipToPaddingRunnable == null) return;

        mResetClipToPaddingRunnable.run();
        mResetClipToPaddingRunnable = null;
    }

    /**
     * Shifts the composited web contents and its touch coordinate space to sit next to the Side UI
     * on the left, without resizing the web contents.
     */
    private void applySideUiContentOffsetX(SideUiSpecs sideUiSpecs) {
        @Px int leftSideUiWidth = sideUiSpecs.getReservedWidth(AnchorSide.LEFT);
        mLayoutManager.setContentOffsetX(leftSideUiWidth);
        // TODO(crbug.com/590252660): Do this for the ContentView of every foreground tab.
        ContentView contentView = getFirstForegroundTabHolder().getContentView();
        if (contentView != null) contentView.setContentOffsetXPix(leftSideUiWidth);
    }

    // View.OnHierarchyChangeListener implementation

    @Override
    public void onChildViewRemoved(View parent, View child) {
        updateContentViewChildrenDimension();
    }

    @Override
    public void onChildViewAdded(View parent, View child) {
        updateContentViewChildrenDimension();
    }

    private void updateContentViewChildrenDimension() {
        TraceEvent.begin("CompositorViewHolder:updateContentViewChildrenDimension");
        boolean hasContentView = false;
        for (ForegroundTabHolder holder : mForegroundTabHolders) {
            ViewGroup view = holder.getContentView();
            if (view == null) continue;
            hasContentView = true;
            assert mBrowserControlsManager != null;
            float topViewsTranslation = mBrowserControlsManager.getTopVisibleContentOffset();
            float bottomMargin =
                    BrowserControlsUtils.getBottomContentOffset(mBrowserControlsManager);
            applyMarginToFullscreenChildViews(view, topViewsTranslation, bottomMargin);
        }
        if (hasContentView) tryUpdateControlsAndWebContentsSizing();
        TraceEvent.end("CompositorViewHolder:updateContentViewChildrenDimension");
    }

    private static void applyMarginToFullscreenChildViews(
            ViewGroup contentView, float topMargin, float bottomMargin) {
        for (int i = 0; i < contentView.getChildCount(); i++) {
            View child = contentView.getChildAt(i);
            if (!(child.getLayoutParams() instanceof FrameLayout.LayoutParams)) continue;
            FrameLayout.LayoutParams layoutParams =
                    (FrameLayout.LayoutParams) child.getLayoutParams();

            if (layoutParams.height == LayoutParams.MATCH_PARENT
                    && (layoutParams.topMargin != (int) topMargin
                            || layoutParams.bottomMargin != (int) bottomMargin)) {
                layoutParams.topMargin = (int) topMargin;
                layoutParams.bottomMargin = (int) bottomMargin;
                ViewUtils.requestLayout(
                        child, "CompositorViewHolder.applyMarginToFullscreenChildViews");
                TraceEvent.instant("FullscreenManager:child.requestLayout()");
            }
        }
    }

    /** Sets the overlay mode. */
    public void setOverlayMode(boolean useOverlayMode) {
        if (mCompositorView != null) {
            mCompositorView.setOverlayVideoMode(useOverlayMode);
        }
    }

    private void onViewportChanged() {
        if (mLayoutManager != null) mLayoutManager.onViewportChanged();
    }

    /** To be called once a frame before commit. */
    @Override
    public void onCompositorLayout() {
        TraceEvent.begin("CompositorViewHolder:layout");
        if (mLayoutManager != null) {
            mLayoutManager.onUpdate();
            mCompositorView.finalizeLayers(mLayoutManager);
        }

        mDidSwapFrameCallbacks.addAll(mOnCompositorLayoutCallbacks);
        mOnCompositorLayoutCallbacks.clear();
        updateNeedsSwapBuffersCallback();

        TraceEvent.end("CompositorViewHolder:layout");
    }

    @Override
    public void getWindowViewport(RectF outRect) {
        Point viewportSize = getViewportSize();
        outRect.set(0, 0, viewportSize.x, viewportSize.y);
    }

    @Override
    public void getVisibleViewport(RectF outRect) {
        getWindowViewport(outRect);

        if (mApplicationBottomInsetSupplier != null) {
            outRect.bottom -= mApplicationBottomInsetSupplier.getInsets().viewVisibleHeightInset;
        }

        // mApplicationBottomInsetSupplier doesn't include browser controls.
        if (mBrowserControlsManager != null) {
            // All of these values are in pixels.
            outRect.top += mBrowserControlsManager.getTopVisibleContentOffset();
            float bottomControlOffset = mBrowserControlsManager.getBottomControlOffset();
            outRect.bottom -= (getBottomControlsHeightPixels() - bottomControlOffset);
        }

        adjustRectForSideUi(outRect);
    }

    @Override
    public void getViewportFullControls(RectF outRect) {
        getWindowViewport(outRect);

        if (mApplicationBottomInsetSupplier != null) {
            outRect.bottom -= mApplicationBottomInsetSupplier.getInsets().viewVisibleHeightInset;
        }

        // mApplicationBottomInsetSupplier doesn't include browser controls.
        outRect.top += getTopControlsHeightPixels();
        outRect.bottom -= getBottomControlsHeightPixels();

        adjustRectForSideUi(outRect);
    }

    /**
     * Gets the viewport of the layout, in pixels.
     *
     * @param outRect Receives the viewport. Stays as it is if there is no layout manager yet.
     */
    private void getLayoutViewportPixel(RectF outRect) {
        if (mLayoutManager != null) mLayoutManager.getViewportPixel(outRect);
    }

    private void adjustRectForSideUi(RectF outRect) {
        if (mSideUiStateProvider != null) {
            SideUiSpecs sideUiSpecs = mSideUiStateProvider.getCurrentSideUiSpecs();
            outRect.left += sideUiSpecs.getReservedWidth(AnchorSide.LEFT);
            outRect.right -= sideUiSpecs.getReservedWidth(AnchorSide.RIGHT);
        }
    }

    @Override
    public void requestRender() {
        requestRender(null);
    }

    @Override
    public void requestRender(@Nullable Runnable onUpdateEffective) {
        if (onUpdateEffective != null) {
            mOnCompositorLayoutCallbacks.add(onUpdateEffective);
            updateNeedsSwapBuffersCallback();
        }
        for (FrameRequestObserver o : mFrameRequestObservers) {
            o.onFrameRequested();
        }
        mCompositorView.requestRender();
    }

    @Override
    public void didSwapFrame(int pendingFrameCount) {
        TraceEvent.instant("didSwapFrame");

        mHasDrawnOnce = true;

        mDidSwapBuffersCallbacks.addAll(mDidSwapFrameCallbacks);
        mDidSwapFrameCallbacks.clear();
        updateNeedsSwapBuffersCallback();
    }

    @Override
    public void didSwapBuffers(boolean swappedCurrentSize, int framesUntilHideBackground) {
        for (Runnable runnable : mDidSwapBuffersCallbacks) {
            runnable.run();
        }
        mDidSwapBuffersCallbacks.clear();
        updateNeedsSwapBuffersCallback();
    }

    @Override
    public void setContentOverlayVisibility(boolean show, boolean canBeFocusable) {
        if (show != mContentOverlayVisiblity || canBeFocusable != mCanBeFocusable) {
            mContentOverlayVisiblity = show;
            mCanBeFocusable = canBeFocusable;
            updateContentOverlayVisibility(mContentOverlayVisiblity);
        }
    }

    @Override
    public LayoutRenderHost getLayoutRenderHost() {
        return this;
    }

    @Override
    protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
        super.onMeasure(widthMeasureSpec, heightMeasureSpec);
        mIsKeyboardShowing = KeyboardVisibilityDelegate.getInstance().isKeyboardObscuring(this);
    }

    @Override
    protected void onLayout(boolean changed, int l, int t, int r, int b) {
        if (changed) onViewportChanged();
        super.onLayout(changed, l, t, r, b);

        invalidateAccessibilityProvider();
    }

    @Override
    public void clearChildFocus(View child) {
        // Override this method so that the ViewRoot doesn't go looking for a new
        // view to take focus. It will find the URL Bar, focus it, then refocus this
        // later, causing a keyboard flicker.
    }

    @Override
    public BrowserControlsManager getBrowserControlsManager() {
        return assertNonNull(mBrowserControlsManager);
    }

    @Override
    public FullscreenManager getFullscreenManager() {
        assumeNonNull(mBrowserControlsManager);
        return mBrowserControlsManager.getFullscreenManager();
    }

    /** Add a callback to be run on the next didSwapBuffers. */
    public void addDidSwapBuffersCallback(Runnable runnable) {
        if (mHasDrawnOnce) {
            runnable.run();
            return;
        }
        mDidSwapBuffersCallbacks.add(runnable);
        updateNeedsSwapBuffersCallback();
    }

    /**
     * Sets a browser controls manager.
     *
     * @param manager A browser controls manager.
     */
    public void setBrowserControlsManager(BrowserControlsManager manager) {
        mBrowserControlsManager = manager;
        mBrowserControlsManager.addObserver(this);
        onViewportChanged();
    }

    /**
     * Sets the {@link OneshotSupplier} for {@link SideUiStateProvider}. Will only be called if the
     * EnableAndroidSidePanel feature flag is enabled.
     *
     * <p>TODO(crbug.com/493289413): Update JavaDoc after feature is launched.
     *
     * @param sideUiStateProviderSupplier The {@link OneshotSupplier} for {@link
     *     SideUiStateProvider}.
     */
    public void setSideUiStateProviderSupplier(
            OneshotSupplier<SideUiStateProvider> sideUiStateProviderSupplier) {
        mSideUiStateProviderSupplier = sideUiStateProviderSupplier;
        mSideUiStateProviderSupplier.onAvailable(
                (sideUiStateProvider) -> {
                    mSideUiStateProvider = sideUiStateProvider;
                    mSideUiStateProvider.addObserver(this);
                    updateForSideUiSpecs(
                            mSideUiStateProvider.getCurrentSideUiSpecs(),
                            /* isLiveResize= */ false);
                });
    }

    public int getTopControlsHeightPixels() {
        return mBrowserControlsManager != null ? mBrowserControlsManager.getTopControlsHeight() : 0;
    }

    public int getBottomControlsHeightPixels() {
        return mBrowserControlsManager != null
                ? mBrowserControlsManager.getBottomControlsHeight()
                : 0;
    }

    /**
     * @return {@code true} if browser controls shrink Blink view's size.
     */
    public boolean controlsResizeView() {
        return mControlsResizeView;
    }

    /**
     * Sets the URL bar. This is needed so that the ContentViewHolder can find out whether it can
     * claim focus.
     */
    public void setUrlBar(View urlBar) {
        mUrlBar = urlBar;
    }

    @Override
    public void onDetachedFromWindow() {
        super.onDetachedFromWindow();

        // Removes the accessibility node provider from this view.
        if (mNodeProvider != null) {
            assumeNonNull(mAccessibilityView);
            mAccessibilityView.setAccessibilityDelegate(null);
            mNodeProvider = null;
            removeView(mAccessibilityView);
            mAccessibilityView = null;
        }
    }

    @Override
    public void hideKeyboard(Runnable postHideTask) {
        // When this is called we actually want to hide the keyboard whatever owns it.
        // This includes hiding the keyboard, and dropping focus from the URL bar.
        // See http://crbug.com/40315624
        // TODO(aberent) Find a better place to put this, possibly as part of a wider
        // redesign of focus control.
        if (mUrlBar != null && mUrlBar.isFocused()) mUrlBar.clearFocus();
        boolean wasVisible = false;
        if (hasFocus()) {
            KeyboardVisibilityDelegate keyboardVisibilityDelegate =
                    KeyboardVisibilityDelegate.getInstance();
            wasVisible = keyboardVisibilityDelegate.isKeyboardObscuring(this);
            if (wasVisible) {
                keyboardVisibilityDelegate.hideKeyboard(this);
            }
        }
        if (wasVisible) {
            mPostHideKeyboardTask = postHideTask;
        } else {
            postHideTask.run();
        }
    }

    /**
     * Sets the appropriate objects this class should represent.
     *
     * @param tabModelSelector The {@link TabModelSelector} this View should hold and represent.
     * @param tabCreatorManager The {@link TabCreatorManager} for this view.
     * @param bottomControlsOffsetSupplier Supplier of the offset, relative to the bottom of the
     *     viewport, of the bottom-anchored toolbar.
     */
    @org.chromium.build.annotations.Initializer
    public void onFinishNativeInitialization(
            TabModelSelector tabModelSelector,
            TabCreatorManager tabCreatorManager,
            NonNullObservableSupplier<Integer> bottomControlsOffsetSupplier) {
        assert mLayoutManager != null;
        assert mToolbarThemeColorProvider != null;
        mLayoutManager.init(
                tabModelSelector,
                tabCreatorManager,
                mControlContainer,
                mCompositorView.getResourceManager().getDynamicResourceLoader(),
                mToolbarThemeColorProvider,
                bottomControlsOffsetSupplier);

        mTabModelSelector = tabModelSelector;
        mTabModelSelector.getCurrentTabSupplier().addSyncObserver(mOnCurrentTabChanged);
        mTabModelSelectorTabModelObserver =
                new TabModelSelectorTabModelObserver(tabModelSelector) {
                    @Override
                    public void didAddTab(
                            Tab tab,
                            @TabLaunchType int type,
                            @TabCreationState int creationState,
                            boolean markedForSelection) {
                        initializeTab(tab);
                    }
                };

        onContentChanged();
        mNativeInitialized = true;
    }

    private void updateContentOverlayVisibility(boolean show) {
        // TODO(crbug.com/590252660): Show or hide the view of every foreground tab.
        ForegroundTabHolder holder = getFirstForegroundTabHolder();
        View trackedTabView = holder.getTrackedTabView();
        if (trackedTabView == null) return;
        WebContents webContents = holder.getWebContents();
        if (show) {
            // TODO(crbug.com/590252660): This only attaches the current tab's view. To attach a
            // second Split View tab, check that the view belongs to one of the foreground tabs
            // instead. Keep rejecting the view of a tab that is no longer in the foreground.
            if (trackedTabView != assumeNonNull(getCurrentTab()).getView()
                    || trackedTabView.getParent() == this) {
                return;
            }
            // During tab creation, we temporarily add the new tab's view to a FrameLayout to
            // measure and lay it out. This way we could show the animation in the stack view.
            // Therefore we should remove the view from that temporary FrameLayout here.
            UiUtils.removeViewFromParent(trackedTabView);

            if (webContents != null) {
                assert !webContents.isDestroyed();
                assumeNonNull(holder.getContentView()).setVisibility(View.VISIBLE);
                tryUpdateControlsAndWebContentsSizing();
            }

            // CompositorView always has index of 0.
            // TODO(crbug.com/40770763): Look into enforcing the z-order of the views.
            addView(trackedTabView, 1);
            repositionTabViewForSideUi();
            // Claim focus for the new view unless the user is currently using the URL bar.
            if (mUrlBar == null || !mUrlBar.hasFocus()) trackedTabView.requestFocus();
            updateFocusability(/* focusable= */ false, /* blockDescendants= */ false);
        } else {
            if (trackedTabView.getParent() == this) {
                updateFocusability(mCanBeFocusable, /* blockDescendants= */ false);
                // Reclaim focus from the outgoing overlay view before removing it from the
                // hierarchy. Otherwise, detaching a focused child view triggers ViewRootImpl
                // to search from the root DecorView and focus the UrlBar (see clearChildFocus).
                if (trackedTabView.hasFocus()) requestFocus();

                if (webContents != null && !webContents.isDestroyed()) {
                    assumeNonNull(holder.getContentView()).setVisibility(View.INVISIBLE);
                }
                removeView(trackedTabView);
            }
        }
    }

    @Override
    public void onContentChanged() {
        if (mTabModelSelector == null) {
            // Not yet initialized, onContentChanged() will eventually get called by
            // setTabModelSelector.
            return;
        }
        Tab tab = mTabModelSelector.getCurrentTab();
        setTab(tab);
    }

    @VisibleForTesting
    void onWillShowBrowserControls(boolean viewTransitionOptIn) {
        // TODO(bokan): Flag guarding potential new behavior
        // https://crbug.com/332331777.
        if (!viewTransitionOptIn && !ChromeFeatureList.sBrowserControlsEarlyResize.isEnabled()) {
            return;
        }

        // Let observers know the controls will be shown, resize the web content
        // immediately rather than waiting for the controls animation to finish. This
        // helps makes the resize more predictable, in particular, when capturing
        // snapshots of outgoing content for a view transition.
        if (mControlsResizeView) return;
        mControlsResizeView = true;
        updateWebContentsSize();
        notifyControlsResizeViewChanged();
    }

    /**
     * Override the content view for the current tab and makes sure the WebContents is sized
     * correctly. Used only for offscreen rendering mode.
     *
     * @param tab The tab to set as the current tab. If null, this view shows no tab and skips
     *     foreground-tab updates until a tab is set again ({@link #onSizeChanged} and captured-tab
     *     surface sync still apply).
     */
    public void overrideTab(@Nullable Tab tab) {
        assert tab == null || !tab.getIsOffscreenRenderingSupplier().get();
        setTab(tab);
    }

    private void setTab(@Nullable Tab tab) {
        if (tab != null && !tab.isDetachedFromActivity()) {
            tab.loadIfNeeded(/* forceBackingSize= */ false);
        }

        // TODO(crbug.com/590252660): Replace setTab(Tab) with a method that takes the tabs to
        // show, one for each ForegroundTabHolder.
        ForegroundTabHolder holder = getFirstForegroundTabHolder();
        View newView = tab != null ? tab.getView() : null;
        if (holder.getTrackedTabView() == newView && holder.getTab() == tab) return;

        // TODO(dtrainor): Look into changing this only if the views differ, but still parse the
        // WebContents list even if they're the same.
        updateContentOverlayVisibility(false);

        if (holder.getTab() != tab) {
            holder.resetMotionState();
            mInGesture = false;
            updateInMotion();
            if (tab != null) mCompositorView.onTabChanged();
            holder.setTab(tab);
        } else if (tab != null) {
            // The tab is the same, so only its view changed.
            holder.updateTrackedTabView();
        }

        updateContentOverlayVisibility(mContentOverlayVisiblity);

        Tab foregroundTab = holder.getTab();
        if (foregroundTab != null) initializeTab(foregroundTab);

        // The WebContents is null if there is no tab, or if the tab has none. Content capture then
        // captures nothing.
        if (mOnscreenContentProvider == null) {
            mOnscreenContentProvider =
                    new OnscreenContentProvider(getContext(), this, holder.getWebContents());
        } else {
            mOnscreenContentProvider.onWebContentsChanged(holder.getWebContents());
        }
    }

    @VisibleForTesting
    void updateVirtualKeyboardMode(@VirtualKeyboardMode.EnumType int newMode) {
        // UNSET means the author hasn't explicitly set a preference but the mode should have been
        // set to the default in that case.
        assert mVirtualKeyboardMode != VirtualKeyboardMode.UNSET;

        if (newMode == VirtualKeyboardMode.UNSET) {
            newMode = defaultVirtualKeyboardMode();
        }

        if (mVirtualKeyboardMode == newMode) return;
        mVirtualKeyboardMode = newMode;

        // The stable WebContents heights were recorded in the old mode.
        for (ForegroundTabHolder holder : mForegroundTabHolders) {
            holder.getVirtualKeyboardState().clearStableWebContentsHeights();
        }

        if (mApplicationBottomInsetSupplier != null) {
            mApplicationBottomInsetSupplier.setVirtualKeyboardMode(newMode);
        }
    }

    /**
     * Sets the correct size for the ContentView of {@code tab}, if {@code tab} shows its
     * ContentView, and sets the correct rendering parameters on {@link WebContents} on {@code tab}.
     * If {@code tab} is the tab that should be shown, also uses its virtual keyboard mode.
     *
     * <p>If {@code tab} shows something else, such as a native page, that is not sized here. It is
     * sized by the regular layout.
     *
     * @param tab The {@link Tab} to initialize. It does not have to be a tab that will be shown.
     *     For example, it can be a tab that was added in the background.
     */
    private void initializeTab(Tab tab) {
        WebContents webContents = tab.getWebContents();
        if (webContents != null) {
            onPhysicalBackingSizeChanged(
                    webContents, mCompositorView.getWidth(), mCompositorView.getHeight());
            onControlsResizeViewChanged(webContents, mControlsResizeView);
        }

        // The virtual keyboard mode is the mode of the visible tab. A tab that is not shown must
        // not change it.
        // TODO(crbug.com/590252660): When Split View shows two tabs, this is the current tab.
        if (tab == getFirstForegroundTabHolder().getTab()) {
            if (webContents != null) {
                updateVirtualKeyboardMode(webContents.getVirtualKeyboardMode());
            } else if (tab.getView() != null) {
                updateVirtualKeyboardMode(VirtualKeyboardMode.UNSET);
            }
        }

        if (tab.getView() == null) return;

        // Update WebContents' size only if the currently visible View is the ContentView. If
        // unattached, the ContentView will be sized here to ensure it stays in sync with
        // WebContents but other types of Views can just wait for layout as usual.
        if (tab.getView() != tab.getContentView()) return;

        updateWebContentsSize(tab);
    }

    @Override
    public void invalidateAccessibilityProvider() {
        if (mNodeProvider != null) mNodeProvider.invalidateRoot();
    }

    // ChromeAccessibilityUtil.Observer

    @Override
    public void onAccessibilityModeChanged(boolean enabled) {
        // Instantiate and install the accessibility node provider on this view if necessary.
        // This overrides any hover event listeners or accessibility delegates
        // that may have been added elsewhere.
        assert mLayoutManager != null;
        if (enabled && (mNodeProvider == null)) {
            mAccessibilityView =
                    new View(getContext()) {
                        boolean mIsCheckingForVirtualViews;
                        final List<VirtualView> mVirtualViews = new ArrayList<>();

                        /**
                         * Checks if there are any a11y focusable VirtualViews. If there are, set
                         * the view to be View.IMPORTANT_FOR_ACCESSIBILITY_AUTO (and therefore
                         * return true). If there are not, set the view to be
                         * View.IMPORTANT_FOR_ACCESSIBILITY_NO (and therefore return false).
                         *
                         * @return Whether or not the view should be a11y focusable.
                         */
                        @Override
                        public boolean isImportantForAccessibility() {
                            if (mNativeInitialized && !mIsCheckingForVirtualViews) {
                                mIsCheckingForVirtualViews = true;
                                mVirtualViews.clear();
                                mLayoutManager.getVirtualViews(mVirtualViews);
                                int importantForAccessibility =
                                        mVirtualViews.isEmpty()
                                                ? View.IMPORTANT_FOR_ACCESSIBILITY_NO
                                                : View.IMPORTANT_FOR_ACCESSIBILITY_AUTO;
                                if (getImportantForAccessibility() != importantForAccessibility) {
                                    setImportantForAccessibility(importantForAccessibility);
                                    sendAccessibilityEvent(
                                            AccessibilityEvent.TYPE_WINDOW_CONTENT_CHANGED);
                                }
                                mIsCheckingForVirtualViews = false;
                            }

                            return super.isImportantForAccessibility();
                        }

                        @Override
                        public void onFocusChanged(
                                boolean gainFocus,
                                int direction,
                                @Nullable Rect previouslyFocusedRect) {
                            super.onFocusChanged(gainFocus, direction, previouslyFocusedRect);
                            // Clear focus ring indicators.
                            if (!gainFocus) resetKeyboardFocus();
                        }
                    };
            addView(mAccessibilityView);
            mNodeProvider = new CompositorAccessibilityProvider(mAccessibilityView);
            ViewCompat.setAccessibilityDelegate(mAccessibilityView, mNodeProvider);
        }
    }

    private void updateFocusability(boolean focusable, boolean blockDescendants) {
        // Prevent nothing is focusable when the view is obscured.
        boolean shouldBeFocusable = focusable || blockDescendants;
        setFocusable(shouldBeFocusable);
        setFocusableInTouchMode(shouldBeFocusable);

        if (!focusable && blockDescendants) {
            setDescendantFocusability(FOCUS_BLOCK_DESCENDANTS);
        } else {
            setDescendantFocusability(FOCUS_BEFORE_DESCENDANTS);
        }
    }

    // TabObscuringHandler.Observer

    @Override
    public void updateObscured(boolean obscureTabContent, boolean obscureToolbar) {
        updateFocusability(!obscureTabContent, /* blockDescendants= */ true);
    }

    // KeyListener and VirtualView management.

    @Override
    public void onFocusChanged(
            boolean gainFocus, int direction, @Nullable Rect previouslyFocusedRect) {
        super.onFocusChanged(gainFocus, direction, previouslyFocusedRect);
        // Clear focus ring indicators.
        if (!gainFocus) resetKeyboardFocus();
    }

    @Override
    public void resetKeyboardFocus() {
        mKeyboardFocusIndex = Integer.MIN_VALUE;
        updateKeyboardFocus(getVirtualViewsForCurrentSceneOverlay());
        mSceneOverlay = null;
    }

    @Override
    public void requestKeyboardFocus(SceneOverlay sceneOverlay) {
        mSceneOverlay = sceneOverlay;
        mKeyboardFocusIndex = 0;
        updateKeyboardFocus(getVirtualViewsForCurrentSceneOverlay());
    }

    @Override
    public void requestKeyboardFocus(SceneOverlay sceneOverlay, VirtualView view) {
        mSceneOverlay = sceneOverlay;
        mKeyboardFocusIndex = 0; // Focus on the first item by default
        List<VirtualView> virtualViews = getVirtualViewsForCurrentSceneOverlay();
        for (int i = 0; i < virtualViews.size(); i++) {
            if (view.equals(virtualViews.get(i))) {
                mKeyboardFocusIndex = i;
                break;
            }
        }
        updateKeyboardFocus(virtualViews);
    }

    @Override
    public boolean containsKeyboardFocus(SceneOverlay sceneOverlay) {
        return sceneOverlay.equals(mSceneOverlay)
                && (isA11ySetUp() ? mAccessibilityView.hasFocus() : hasFocus());
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        // If mSceneOverlay == null, i.e. we're not handling keyboard focus, return early.
        // If the event is not one of the ones we need to process, return early.
        // Returning early allows us to avoid getting the list of virtual views.
        if ((mSceneOverlay == null)
                || (!isMoveFocusForward(event)
                        && !isMoveFocusBackward(event)
                        && !isButtonActivate(event))) {
            return super.dispatchKeyEvent(event);
        }
        List<VirtualView> keyboardFocusableViews = getVirtualViewsForCurrentSceneOverlay();
        int keyboardFocusableViewCount = keyboardFocusableViews.size();
        if (isMoveFocusForward(event)) {
            mKeyboardFocusIndex++;
            if (mKeyboardFocusIndex >= keyboardFocusableViewCount) {
                mKeyboardFocusIndex = 0;
            }
            updateKeyboardFocus(keyboardFocusableViews);
            return true;
        }
        if (isMoveFocusBackward(event)) {
            mKeyboardFocusIndex--;
            if (mKeyboardFocusIndex < 0) {
                mKeyboardFocusIndex = keyboardFocusableViewCount - 1;
            }
            updateKeyboardFocus(keyboardFocusableViews);
            return true;
        }
        if (isButtonActivate(event)
                && 0 <= mKeyboardFocusIndex
                && mKeyboardFocusIndex < keyboardFocusableViews.size()) {
            keyboardFocusableViews
                    .get(mKeyboardFocusIndex)
                    .handleClick(
                            LayoutManagerImpl.time(),
                            MotionEventUtils.MOTION_EVENT_BUTTON_NONE,
                            event.getMetaState());
            return true;
        }
        return super.dispatchKeyEvent(event);
    }

    /** Requests keyboard focus for the {@link VirtualView} at mKeyboardFocusIndex. */
    private void updateKeyboardFocus(List<VirtualView> virtualViews) {
        // Always update the rendering of the virtual views.
        for (int i = 0; i < virtualViews.size(); i++) {
            virtualViews.get(i).setKeyboardFocused(i == mKeyboardFocusIndex);
        }
        requestRender();
        // If index is invalid, return early.
        if (mKeyboardFocusIndex < 0 || virtualViews.size() <= mKeyboardFocusIndex) return;
        if (isA11ySetUp()) {
            // If a11y is set up, mAccessibilityView needs to hold keyboard focus.
            // mNodeProvider.requestKeyboardFocusForVirtualView will fail otherwise.
            if (!mAccessibilityView.hasFocus()) mAccessibilityView.requestFocus();
            // We must manually change the accessibility focus to keep it aligned with the
            // input/keyboard focus. We do this before moving the keyboard focus because otherwise
            // TalkBack does not honor the request for unknown reasons.
            mNodeProvider.sendEventForVirtualView(
                    mKeyboardFocusIndex, AccessibilityEvent.TYPE_VIEW_ACCESSIBILITY_FOCUSED);
            mNodeProvider.requestKeyboardFocusForVirtualView(mKeyboardFocusIndex);
        } else {
            // If a11y is not set up, CompositorViewHolder needs to hold the keyboard focus so that
            // it can respond to key events.
            if (!hasFocus()) {
                // Manually make this focusable, even if it usually wouldn't be.
                setFocusable(true);
                setFocus(this);
                // Then reset focusability (focus stays on the element).
                setFocusable(mCanBeFocusable);
            }
        }
    }

    /**
     * @return Whether a11y is set up.
     */
    @EnsuresNonNullIf({"mNodeProvider", "mAccessibilityView"})
    private boolean isA11ySetUp() {
        return mNodeProvider != null && mAccessibilityView != null;
    }

    /**
     * @return The visible virtual views belonging to the currently-focused {@link SceneOverlay}.
     */
    private List<VirtualView> getVirtualViewsForCurrentSceneOverlay() {
        if (mSceneOverlay == null) return List.of();
        List<VirtualView> virtualViews = new ArrayList<>();
        mSceneOverlay.getVirtualViews(virtualViews);
        return virtualViews;
    }

    /** Sets keyboard focus on the first content view item. */
    public void setFocusOnFirstContentViewItem() {
        // We are no longer focusing on a scene overlay b/c we are focus on main content
        resetKeyboardFocus();
        View view = assumeNonNull(getCurrentTab()).getView();
        assumeNonNull(view);
        if (view instanceof ViewGroup viewGroup) {
            setFocusOnFirstFocusableDescendant(viewGroup);
        } else {
            setFocus(view);
        }
    }

    /**
     * Class used to provide a virtual view hierarchy to the Accessibility framework for this view
     * and its contained items.
     *
     * <p><strong>NOTE:</strong> This class is fully backwards compatible for compilation, but will
     * only provide touch exploration on devices running Ice Cream Sandwich and above.
     */
    private class CompositorAccessibilityProvider extends ExploreByTouchHelper {
        private final float mDpToPx;
        final List<VirtualView> mVirtualViews = new ArrayList<>();
        private final Rect mPlaceHolderRect = new Rect(0, 0, 1, 1);
        private static final String PLACE_HOLDER_STRING = "";
        private final RectF mTouchTarget = new RectF();
        private final Rect mPixelRect = new Rect();

        public CompositorAccessibilityProvider(View forView) {
            super(forView);
            mDpToPx = getContext().getResources().getDisplayMetrics().density;
        }

        @Override
        protected int getVirtualViewAt(float x, float y) {
            if (mVirtualViews == null) return INVALID_ID;

            int id = INVALID_ID;
            @VirtualViewPriority int priority = VirtualViewPriority.INVALID;
            for (int i = 0; i < mVirtualViews.size(); i++) {
                final VirtualView view = mVirtualViews.get(i);
                if (view.getVirtualViewPriority() > priority
                        && view.checkClickedOrHovered(x / mDpToPx, y / mDpToPx)) {
                    id = i;
                    priority = view.getVirtualViewPriority();

                    // If the maximum priority is found, we can stop iterating.
                    if (priority == VirtualViewPriority.HIGH) break;
                }
            }

            return id;
        }

        @Override
        protected void getVisibleVirtualViews(List<Integer> virtualViewIds) {
            if (mLayoutManager == null) return;
            mVirtualViews.clear();
            mLayoutManager.getVirtualViews(mVirtualViews);
            for (int i = 0; i < mVirtualViews.size(); i++) {
                virtualViewIds.add(i);
            }
        }

        @Override
        protected boolean onPerformActionForVirtualView(
                int virtualViewId, int action, @Nullable Bundle arguments) {
            switch (action) {
                case AccessibilityNodeInfoCompat.ACTION_CLICK:
                    mVirtualViews
                            .get(virtualViewId)
                            .handleClick(
                                    LayoutManagerImpl.time(),
                                    MotionEventUtils.MOTION_EVENT_BUTTON_NONE,
                                    0);
                    return true;
                case AccessibilityNodeInfoCompat.ACTION_LONG_CLICK:
                    VirtualView view = mVirtualViews.get(virtualViewId);
                    if (view.hasLongClickAction()) {
                        return view.handleLongClick();
                    }
                    return false;
            }
            return false;
        }

        @Override
        protected void onPopulateEventForVirtualView(int virtualViewId, AccessibilityEvent event) {
            if (mVirtualViews == null || mVirtualViews.size() <= virtualViewId) {
                // TODO(clholgat): Remove this work around when the Android bug is fixed.
                // crbug.com/40387595
                event.setContentDescription(PLACE_HOLDER_STRING);
                return;
            }
            VirtualView view = mVirtualViews.get(virtualViewId);

            event.setContentDescription(getAccessibilityDescription(view));
            event.setClassName(CompositorViewHolder.class.getName());

            if (event.getEventType() == AccessibilityEvent.TYPE_VIEW_ACCESSIBILITY_FOCUSED) {
                // TODO(crbug.com/522892476): This is not the "proper" place to respond to a11y
                // events. It's intended to be a place to augment the AccessibilityEvent before it's
                // actually fired. We listen here, since ExploreByTouchHelper does not emit
                // #onPerformActionForVirtualView events on a11y focus. If we refactor to instead
                // use an AccessibilityNodeProvider, we likely can listen to this event in the
                // "proper" location.
                view.onAccessibilityFocused();
            }
        }

        @Override
        protected void onPopulateNodeForVirtualView(
                int virtualViewId, AccessibilityNodeInfoCompat node) {
            if (mVirtualViews == null || mVirtualViews.size() <= virtualViewId) {
                // TODO(clholgat): Remove this work around when the Android bug is fixed.
                // crbug.com/40387595
                node.setBoundsInParent(mPlaceHolderRect);
                node.setContentDescription(PLACE_HOLDER_STRING);
                return;
            }
            VirtualView view = mVirtualViews.get(virtualViewId);
            view.getTouchTarget(mTouchTarget);

            node.setBoundsInParent(rectToPx(mTouchTarget));
            node.setContentDescription(getAccessibilityDescription(view));
            node.setEnabled(view.isEnabled());
            node.setClassName(view.getAccessibilityClassName());
            if (view.hasClickAction()) {
                node.addAction(AccessibilityNodeInfoCompat.ACTION_CLICK);
                node.setClickable(true);
            }
            node.addAction(AccessibilityNodeInfoCompat.ACTION_FOCUS);
            if (view.hasLongClickAction()) {
                node.addAction(AccessibilityNodeInfoCompat.ACTION_LONG_CLICK);
                node.setLongClickable(true);
            }
        }

        private String getAccessibilityDescription(VirtualView view) {
            String accessibilityDescription = view.getAccessibilityDescription();
            // TODO(crbug.com/456622040): Prevent this from being null. It's unclear when that might
            //  be the case, so add an assert and fallback logic to prevent crashes in the meantime.
            if (accessibilityDescription == null) {
                assert false
                        : String.format(
                                "VirtualView of type %s unexpectedly had a null a11y description.",
                                view.getClass().getName());
                return PLACE_HOLDER_STRING;
            }
            return accessibilityDescription;
        }

        private Rect rectToPx(RectF rect) {
            RectF rectInPx =
                    new RectF(
                            rect.left * mDpToPx,
                            rect.top * mDpToPx,
                            rect.right * mDpToPx,
                            rect.bottom * mDpToPx);

            rectInPx.roundOut(mPixelRect);

            // Ensure the Rect has a valid size to prevent an exception in ExploreByTouchHelper. See
            // crbug.com/559728348.
            if (mPixelRect.width() <= 0) {
                mPixelRect.right = mPixelRect.left + 1;
            }
            if (mPixelRect.height() <= 0) {
                mPixelRect.bottom = mPixelRect.top + 1;
            }
            return mPixelRect;
        }
    }

    // Should be called any time inputs used to compute `needsSwapCallback` changes.
    private void updateNeedsSwapBuffersCallback() {
        boolean needsSwapCallback =
                !mHasDrawnOnce
                        || !mOnCompositorLayoutCallbacks.isEmpty()
                        || !mDidSwapFrameCallbacks.isEmpty()
                        || !mDidSwapBuffersCallbacks.isEmpty()
                        || mSetBackgroundRunnable != null;
        mCompositorView.setRenderHostNeedsDidSwapBuffersCallback(needsSwapCallback);
    }

    void setCompositorViewForTesting(CompositorView compositorView) {
        mCompositorView = compositorView;
    }

    @VirtualKeyboardMode.EnumType
    public int getVirtualKeyboardModeForTesting() {
        return mVirtualKeyboardMode;
    }

    /** Release any DragAndDropPermissions currently held. */
    private void releaseDragAndDropPermissions() {
        for (DragAndDropPermissions permissions : mDragAndDropPermissions) {
            permissions.release();
        }
        mDragAndDropPermissions.clear();
    }

    public void setContentViewScrollingStateForTesting(boolean scrolling) {
        getFirstForegroundTabHolder().setContentViewScrollingForTesting(scrolling); // IN-TEST
    }
}
