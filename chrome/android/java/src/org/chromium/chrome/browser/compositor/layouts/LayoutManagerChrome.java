// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.layouts;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.content.Context;
import android.view.MotionEvent;
import android.view.ViewGroup;

import androidx.annotation.Px;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.lifetime.DestroyChecker;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.cc.input.BrowserControlsState;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.browser_controls.BrowserControlsVisibilityManager;
import org.chromium.chrome.browser.device.DeviceClassManager;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.fullscreen.BrowserControlsManager;
import org.chromium.chrome.browser.fullscreen.FullscreenManager;
import org.chromium.chrome.browser.hub.HubLayout;
import org.chromium.chrome.browser.hub.HubLayoutDependencyHolder;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.layouts.components.VirtualView;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabBrowserControlsConstraintsHelper;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tab_ui.TabContentManager.ThumbnailChangeListener;
import org.chromium.chrome.browser.tab_ui.TabSwitcher;
import org.chromium.chrome.browser.tab_ui.TabSwitcherUtils;
import org.chromium.chrome.browser.tab_ui.TabSwitcherUtils.HubShowReason;
import org.chromium.chrome.browser.tabmodel.TabCreatorManager;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.theme.ToolbarThemeColorProvider;
import org.chromium.chrome.browser.toolbar.ControlContainer;
import org.chromium.chrome.browser.toolbar.ToolbarPositionController;
import org.chromium.components.browser_ui.desktop_windowing.DesktopWindowStateManager;
import org.chromium.components.browser_ui.widget.gesture.SwipeGestureListener.ScrollDirection;
import org.chromium.components.browser_ui.widget.gesture.SwipeGestureListener.SwipeHandler;
import org.chromium.ui.resources.dynamics.DynamicResourceLoader;
import org.chromium.ui.util.AccessibilityUtil;
import org.chromium.ui.util.MotionEventUtils;

import java.util.List;
import java.util.function.Supplier;

/**
 * A {@link Layout} controller for the more complicated Chrome browser. This is currently a superset
 * of {@link LayoutManagerImpl}.
 */
@NullMarked
public class LayoutManagerChrome extends LayoutManagerImpl implements AccessibilityUtil.Observer {
    // Layouts
    /** A {@link Layout} that should be used when the user is swiping sideways on the toolbar. */
    protected ToolbarSwipeLayout mToolbarSwipeLayout;

    /**
     * A {@link Layout} that should be used when the user is in the tab switcher when the hub flag
     * is enabled.
     */
    protected @Nullable HubLayout mHubLayout;

    // Event Filter Handlers
    private final SwipeHandler mToolbarSwipeHandler;

    /** Whether or not animations are enabled. This can disable certain layouts or effects. */
    private boolean mEnableAnimations = true;

    protected MonotonicObservableSupplier<TabContentManager> mTabContentManagerSupplier;
    private boolean mFinishNativeInitialization;
    private @Nullable TabContentManager mTabContentManager;

    // Lazy Tab Switcher Init
    private final Supplier<@Nullable TabSwitcher> mTabSwitcherSupplier;
    private final Supplier<TabModelSelector> mTabModelSelectorSupplier;

    private final HubLayoutDependencyHolder mHubLayoutDependencyHolder;
    private final ThumbnailChangeListener mThumbnailChangeListener = (_) -> requestUpdate();
    private final Callback<TabContentManager> mOnTabContentManager = this::onTabContentManager;
    private final DestroyChecker mDestroyChecker = new DestroyChecker();

    protected @Nullable DesktopWindowStateManager mDesktopWindowStateManager;

    /** Offset from the left side of the screen. */
    private @Px int mContentOffsetX;

    /**
     * Creates the {@link LayoutManagerChrome} instance.
     *
     * @param host A {@link LayoutManagerHost} instance.
     * @param contentContainer A {@link ViewGroup} for Android views to be bound to.
     * @param tabSwitcherSupplier Supplier for an interface to talk to the Grid Tab Switcher. Used
     *     to create TabSwitcherLayout if it has value.
     * @param tabModelSelectorSupplier Supplier for an interface to talk to the Tab Model Selector.
     * @param tabContentManagerSupplier Supplier of the manager providing tab thumbnail snapshots.
     * @param hubLayoutDependencyHolder The dependency holder for creating {@link HubLayout}.
     */
    public LayoutManagerChrome(
            LayoutManagerHost host,
            ViewGroup contentContainer,
            Supplier<@Nullable TabSwitcher> tabSwitcherSupplier,
            Supplier<TabModelSelector> tabModelSelectorSupplier,
            MonotonicObservableSupplier<TabContentManager> tabContentManagerSupplier,
            HubLayoutDependencyHolder hubLayoutDependencyHolder) {
        super(host, contentContainer, tabContentManagerSupplier);
        // Build Event Filter Handlers
        mToolbarSwipeHandler =
                createToolbarSwipeHandler(
                        /* supportsSwipeToShowTabSwitcher= */ !TabSwitcherUtils
                                .isGridTabSwitcherDisabled());

        mTabContentManagerSupplier = tabContentManagerSupplier;
        mTabContentManagerSupplier.addSyncObserverAndPostIfNonNull(mOnTabContentManager);

        mTabSwitcherSupplier = tabSwitcherSupplier;
        mTabModelSelectorSupplier = tabModelSelectorSupplier;
        mHubLayoutDependencyHolder = hubLayoutDependencyHolder;
    }

    /** Creates {@link org.chromium.chrome.browser.hub.HubLayout}. */
    protected void createHubLayout(HubLayoutDependencyHolder hubLayoutDependencyHolder) {
        Context context = mHost.getContext();
        LayoutRenderHost renderHost = mHost.getLayoutRenderHost();

        mHubLayout =
                new HubLayout(
                        context,
                        /* updateHost= */ this,
                        renderHost,
                        /* layoutStateProvider= */ this,
                        hubLayoutDependencyHolder,
                        mTabModelSelectorSupplier,
                        mDesktopWindowStateManager);
        mHubLayout.setContentOffsetX(mContentOffsetX);
        TabContentManager content = mTabContentManagerSupplier.get();
        if (content != null) {
            mHubLayout.setTabContentManager(content);
        }
        if (getTabModelSelector() != null) {
            mHubLayout.setTabModelSelector(getTabModelSelector());
        }
        if (mFinishNativeInitialization) {
            mHubLayout.onFinishNativeInitialization();
        }
    }

    /** Returns a list of virtual views representing compositor rendered views. */
    @Override
    public void getVirtualViews(List<VirtualView> views) {
        // TODO(dtrainor): Investigate order.
        for (int i = 0; i < mSceneOverlays.size(); i++) {
            if (!mSceneOverlays.get(i).isSceneOverlayTreeShowing()) continue;
            mSceneOverlays.get(i).getVirtualViews(views);
        }
    }

    /** Returns the {@link SwipeHandler} responsible for processing swipe events for the toolbar. */
    @Override
    public SwipeHandler getToolbarSwipeHandler() {
        return mToolbarSwipeHandler;
    }

    @Override
    public SwipeHandler createToolbarSwipeHandler(boolean supportsSwipeToShowTabSwitcher) {
        return new ToolbarSwipeHandler(supportsSwipeToShowTabSwitcher);
    }

    @Override
    @Initializer
    public void init(
            TabModelSelector selector,
            TabCreatorManager creator,
            @Nullable ControlContainer controlContainer,
            DynamicResourceLoader dynamicResourceLoader,
            ToolbarThemeColorProvider toolbarThemeColorProvider,
            NonNullObservableSupplier<Integer> bottomControlsOffsetSupplier) {
        Context context = mHost.getContext();
        LayoutRenderHost renderHost = mHost.getLayoutRenderHost();
        BrowserControlsVisibilityManager browserControlsVisibilityManager =
                mHost.getBrowserControlsManager();

        // Build Layouts
        mToolbarSwipeLayout =
                new ToolbarSwipeLayout(
                        context,
                        this,
                        renderHost,
                        browserControlsVisibilityManager,
                        this,
                        toolbarThemeColorProvider,
                        bottomControlsOffsetSupplier,
                        getContentContainer(),
                        controlContainer,
                        () -> {
                            if (controlContainer != null) {
                                controlContainer.doSynchronousLayout(
                                        /* forceCaptureAfterLayout= */ true);
                            }
                        });

        super.init(
                selector,
                creator,
                controlContainer,
                dynamicResourceLoader,
                toolbarThemeColorProvider,
                bottomControlsOffsetSupplier);

        // Initialize Layouts.
        TabContentManager content = assertNonNull(mTabContentManagerSupplier.get());
        mToolbarSwipeLayout.setTabModelSelector(selector);
        mToolbarSwipeLayout.setTabContentManager(content);

        if (mHubLayout != null) {
            mHubLayout.setTabModelSelector(selector);
            mHubLayout.setTabContentManager(content);
            mHubLayout.onFinishNativeInitialization();
        }

        mFinishNativeInitialization = true;
    }

    @Override
    public void showLayout(int layoutType, boolean animate) {
        if (mDestroyChecker.isDestroyed()) return;

        if (layoutType == LayoutType.HUB) {
            if (TabSwitcherUtils.isGridTabSwitcherDisabled()) {
                throw new IllegalStateException(
                        "Hub should not be shown when Grid Tab Switcher is disabled.");
            }
            if (mHubLayout == null) {
                initHubLayout();
            }
        }
        super.showLayout(layoutType, animate);
    }

    /**
     * For lazy initialization of {@link HubLayout} This always happens the first time the tab
     * switcher is shown on tablets and phones.
     */
    private void initHubLayout() {
        var tabSwitcher = mTabSwitcherSupplier.get();
        if (tabSwitcher != null) {
            return;
        }

        if (mHubLayout == null) {
            createHubLayout(mHubLayoutDependencyHolder);
        }
    }

    @Override
    public void setTabModelSelector(TabModelSelector selector) {
        super.setTabModelSelector(selector);
        if (mHubLayout != null) {
            mHubLayout.setTabModelSelector(selector);
        }
    }

    @Override
    @SuppressWarnings("NullAway")
    public void destroy() {
        super.destroy();
        mDestroyChecker.destroy();

        if (mTabContentManagerSupplier != null) {
            mTabContentManagerSupplier.removeObserver(mOnTabContentManager);
            mTabContentManagerSupplier = null;
        }

        if (mTabContentManager != null) {
            mTabContentManager.removeThumbnailChangeListener(mThumbnailChangeListener);
            mTabContentManager = null;
        }

        if (mHubLayout != null) {
            mHubLayout.destroy();
            mHubLayout = null;
        }
        if (mToolbarSwipeLayout != null) {
            mToolbarSwipeLayout.destroy();
        }
    }

    @Override
    protected Layout getLayoutForType(@LayoutType int layoutType) {
        Layout layout = null;
        if (layoutType == LayoutType.TOOLBAR_SWIPE) {
            layout = mToolbarSwipeLayout;
        } else if (layoutType == LayoutType.HUB) {
            if (mHubLayout != null) {
                layout = mHubLayout;
            }
        } else {
            layout = super.getLayoutForType(layoutType);
        }
        return assumeNonNull(layout);
    }

    @Override
    public void doneHiding() {
        if (getNextLayout() == getDefaultLayout()) {
            Tab tab = getTabModelSelector() != null ? getTabModelSelector().getCurrentTab() : null;
            emptyTabCachesExcept(tab != null ? tab.getId() : Tab.INVALID_TAB_ID);
        }

        super.doneHiding();
    }

    @Override
    public void setContentOffsetX(@Px int contentOffsetX) {
        super.setContentOffsetX(contentOffsetX);
        mContentOffsetX = contentOffsetX;
        if (mHubLayout != null) {
            mHubLayout.setContentOffsetX(contentOffsetX);
        }
    }

    public int getContentOffsetXForTesting() {
        return mContentOffsetX;
    }

    @Override
    protected void tabClosed(int id, int nextId, boolean incognito, boolean tabRemoved) {
        if (!isActivityFinishingOrDestroyed()) {
            boolean showOverview = nextId == Tab.INVALID_TAB_ID && isCurrentModelEmpty();
            if (shouldShowHubOnTabClosed(showOverview)) {
                boolean animate = !tabRemoved && animationsEnabled();
                TabSwitcherUtils.showHubLayout(this, animate, HubShowReason.TAB_CLOSED);
            }
        }
        super.tabClosed(id, nextId, incognito, tabRemoved);
    }

    /**
     * Returns whether the currently selected tab model has no tabs. During a cross-model switch
     * (e.g., opening the first incognito tab while a regular tab closure is pending), {@link
     * #tabModelSwitched} commits pending closures before the new model's active tab is assigned, so
     * {@code nextId} can be {@link Tab#INVALID_TAB_ID} even when the active model is non-empty.
     */
    protected boolean isCurrentModelEmpty() {
        TabModelSelector selector = getTabModelSelector();
        return selector == null || selector.getCurrentModel().getCount() == 0;
    }

    private boolean isHubEnabled() {
        return !DeviceInfo.isXr() && !TabSwitcherUtils.isGridTabSwitcherDisabled();
    }

    private boolean shouldShowHubOnTabClosed(boolean showOverview) {
        if (!showOverview || !isHubEnabled()) {
            return false;
        }
        // Case 1: Not currently in the Hub and not already navigating to the Hub.
        if (getActiveLayoutType() != LayoutType.HUB && getNextLayoutType() != LayoutType.HUB) {
            return true;
        }
        // Case 2: In the Hub, but the Hub is starting to hide back to the browsing layout.
        return getActiveLayoutType() == LayoutType.HUB
                && assumeNonNull(getActiveLayout()).isStartingToHide()
                && getNextLayoutType() == LayoutType.BROWSING;
    }

    @Override
    public void tabsAllClosing(boolean incognito) {
        if (!isActivityFinishingOrDestroyed()) {
            if (getActiveLayout() == mStaticLayout && !incognito && isHubEnabled()) {
                TabSwitcherUtils.showHubLayout(
                        this, /* animate= */ false, HubShowReason.TABS_ALL_CLOSING);
            }
        }
        super.tabsAllClosing(incognito);
    }

    @Override
    protected void tabModelSwitched(boolean incognito) {
        super.tabModelSwitched(incognito);
        TabModelSelector selector = getTabModelSelector();
        selector.commitAllTabClosures();

        if (!isHubEnabled()) return;

        // Skip forcing the tab switcher to show with 0 tabs until tab state is fully restored in
        // the event it is slow.
        TabModelUtils.runOnTabStateInitialized(
                selector,
                (tabModelSelector) -> {
                    if (mDestroyChecker.isDestroyed() || isActivityFinishingOrDestroyed()) {
                        return;
                    }
                    boolean incognitoActive = tabModelSelector.isIncognitoBrandedModelSelected();

                    if (getActiveLayout() == mStaticLayout
                            && !incognitoActive
                            && tabModelSelector.getModel(false).getCount() == 0
                            && getNextLayoutType() != LayoutType.HUB) {
                        TabSwitcherUtils.showHubLayout(
                                this, /* animate= */ false, HubShowReason.EMPTY_TAB_MODEL_SWITCH);
                    }
                });
    }

    /** Initializes HubLayout without needing to open the Tab Switcher. */
    public void initHubLayoutForTesting() {
        initHubLayout();
    }

    /**
     * Returns the Hub {@link Layout} managed by this class. This should be non-null if init has
     * finished.
     */
    public @Nullable Layout getHubLayoutForTesting() {
        return mHubLayout;
    }

    /**
     * @param enabled Whether or not to allow model-reactive animations (tab creation, closing,
     *     etc.). Note that on an XR device the this param value is ignored and animation is
     *     disabled.
     */
    public void setEnableAnimations(boolean enabled) {
        mEnableAnimations = enabled;
    }

    /** Returns whether animations should be done for model changes. */
    @VisibleForTesting
    public boolean animationsEnabled() {
        return mEnableAnimations;
    }

    // ChromeAccessibilityUtil.Observer

    @Override
    public void onAccessibilityModeChanged(boolean enabled) {
        setEnableAnimations(DeviceClassManager.enableAnimations());
    }

    /** A {@link SwipeHandler} meant to respond to edge events for the toolbar. */
    protected class ToolbarSwipeHandler implements SwipeHandler {

        /** The scroll direction of the current gesture. */
        private @ScrollDirection int mScrollDirection;

        /**
         * The direction {@link #isSwipeEnabled} approved when the gesture started. Unlike {@link
         * #mScrollDirection}, it is derived from the total displacement of the gesture.
         */
        private @ScrollDirection int mApprovedDirection = ScrollDirection.UNKNOWN;

        /**
         * The range in degrees that a swipe can be from a particular direction to be considered
         * that direction.
         */
        private static final float SWIPE_RANGE_DEG = 25;

        private final boolean mSupportsSwipeToShowTabSwitcher;

        public ToolbarSwipeHandler(boolean supportsSwipeToShowTabSwitcher) {
            mSupportsSwipeToShowTabSwitcher = supportsSwipeToShowTabSwitcher;
        }

        @Override
        public void onSwipeStarted(@ScrollDirection int direction, MotionEvent triggerEvent) {
            mScrollDirection = ScrollDirection.UNKNOWN;
            mApprovedDirection = direction;
        }

        @Override
        public void onSwipeUpdated(MotionEvent current, float tx, float ty, float dx, float dy) {
            if (mToolbarSwipeLayout == null) return;

            float x = current.getRawX() * mPxToDp;
            float y = current.getRawY() * mPxToDp;
            dx *= mPxToDp;
            dy *= mPxToDp;
            tx *= mPxToDp;
            ty *= mPxToDp;

            // If scroll direction has been computed, send the event to super.
            if (mScrollDirection != ScrollDirection.UNKNOWN) {
                // With the extra hide gestures, vertical swipes never start the swipe layout, so
                // only forward updates to a layout that is active.
                if (!ChromeFeatureList.sBrowserControlsExtraHideGestures.isEnabled()
                        || mToolbarSwipeLayout.isActive()) {
                    mToolbarSwipeLayout.swipeUpdated(time(), x, y, dx, dy, tx, ty);
                }
                return;
            }

            @ScrollDirection
            int direction =
                    mApprovedDirection != ScrollDirection.UNKNOWN
                            ? mApprovedDirection
                            : computeScrollDirection(dx, dy);
            if (direction == ScrollDirection.UNKNOWN) return;

            mScrollDirection = direction;

            if (direction == ScrollDirection.LEFT || direction == ScrollDirection.RIGHT) {
                startShowing(mToolbarSwipeLayout, true);
            } else if (ChromeFeatureList.sBrowserControlsExtraHideGestures.isEnabled()) {
                // Vertical swipes never start the swipe layout with the extra hide gestures.
                onVerticalSwipeWithExtraHideGestures();
                return;
            } else if (mSupportsSwipeToShowTabSwitcher) {
                // No need to test scroll direction here, as we've ruled out other possibilities.
                showTabSwitcherFromSwipe();
            }

            mToolbarSwipeLayout.swipeStarted(time(), direction, x, y);
        }

        @Override
        public void onSwipeFinished() {
            if (mToolbarSwipeLayout == null || !mToolbarSwipeLayout.isActive()) return;
            mToolbarSwipeLayout.swipeFinished(time());
        }

        @Override
        public void onFling(
                @ScrollDirection int direction,
                MotionEvent current,
                float tx,
                float ty,
                float vx,
                float vy) {
            if (mToolbarSwipeLayout == null || !mToolbarSwipeLayout.isActive()) return;
            float x = current.getRawX() * mPxToDp;
            float y = current.getRawX() * mPxToDp;
            tx *= mPxToDp;
            ty *= mPxToDp;
            vx *= mPxToDp;
            vy *= mPxToDp;
            mToolbarSwipeLayout.swipeFlingOccurred(time(), x, y, tx, ty, vx, vy);
        }

        /**
         * Compute the direction of the scroll.
         *
         * @param dx The distance traveled on the X axis.
         * @param dy The distance traveled on the Y axis.
         * @return The direction of the scroll.
         */
        private @ScrollDirection int computeScrollDirection(float dx, float dy) {
            @ScrollDirection int direction = ScrollDirection.UNKNOWN;

            // Figure out the angle of the swipe. Invert 'dy' so 90 degrees is up.
            double swipeAngle = (Math.toDegrees(Math.atan2(-dy, dx)) + 360) % 360;

            if (swipeAngle < 180 + SWIPE_RANGE_DEG && swipeAngle > 180 - SWIPE_RANGE_DEG) {
                direction = ScrollDirection.LEFT;
            } else if (swipeAngle < SWIPE_RANGE_DEG || swipeAngle > 360 - SWIPE_RANGE_DEG) {
                direction = ScrollDirection.RIGHT;
            } else if (swipeAngle < 270 + SWIPE_RANGE_DEG && swipeAngle > 270 - SWIPE_RANGE_DEG) {
                direction = ScrollDirection.DOWN;
            } else if (swipeAngle < 90 + SWIPE_RANGE_DEG && swipeAngle > 90 - SWIPE_RANGE_DEG) {
                direction = ScrollDirection.UP;
            }

            return direction;
        }

        @Override
        public boolean isSwipeEnabled(@ScrollDirection int direction, MotionEvent triggerEvent) {
            FullscreenManager manager = mHost.getFullscreenManager();
            if (!DeviceClassManager.enableToolbarSwipe()
                    || getActiveLayout() != mStaticLayout
                    || (manager != null && manager.getPersistentFullscreenMode())) {
                return false;
            }

            if (MotionEventUtils.isPointerEvent(triggerEvent)) {
                // Dragging on the toolbar with the pointer should not cause swipes.
                return false;
            }

            if (direction == ScrollDirection.LEFT || direction == ScrollDirection.RIGHT) {
                return true;
            }

            if (ChromeFeatureList.sBrowserControlsExtraHideGestures.isEnabled()) {
                return isVerticalSwipeEnabledWithExtraHideGestures(direction);
            }

            Tab tab = getTabModelSelector() != null ? getTabModelSelector().getCurrentTab() : null;
            boolean toolbarShownOnTop = ToolbarPositionController.shouldShowToolbarOnTop(tab);
            return canSwipeToShowTabSwitcher(direction, toolbarShownOnTop);
        }

        /** Handles a vertical swipe when the extra hide gestures are enabled. */
        private void onVerticalSwipeWithExtraHideGestures() {
            TabModelSelector tabModelSelector = getTabModelSelector();
            Tab tab = tabModelSelector != null ? tabModelSelector.getCurrentTab() : null;
            boolean toolbarShownOnTop = isToolbarOnTop();
            // Act on the direction isSwipeEnabled() approved: mScrollDirection comes from a single
            // motion event and can disagree with it.
            if (canSwipeToShowTabSwitcher(mApprovedDirection, toolbarShownOnTop)) {
                showTabSwitcherFromSwipe();
            } else if (canSwipeToHideControls(tab, mApprovedDirection, toolbarShownOnTop)) {
                TabBrowserControlsConstraintsHelper.update(
                        tab, BrowserControlsState.HIDDEN, /* animate= */ true);
            }
        }

        /** Returns whether a vertical swipe is enabled when the extra hide gestures are enabled. */
        private boolean isVerticalSwipeEnabledWithExtraHideGestures(
                @ScrollDirection int direction) {
            TabModelSelector tabModelSelector = getTabModelSelector();
            Tab tab = tabModelSelector != null ? tabModelSelector.getCurrentTab() : null;
            boolean toolbarShownOnTop = isToolbarOnTop();
            return canSwipeToShowTabSwitcher(direction, toolbarShownOnTop)
                    || canSwipeToHideControls(tab, direction, toolbarShownOnTop);
        }

        /** Returns whether a swipe in {@code direction} opens the tab switcher. */
        private boolean canSwipeToShowTabSwitcher(
                @ScrollDirection int direction, boolean toolbarShownOnTop) {
            @ScrollDirection
            int showTabSwitcherScrollDirection =
                    toolbarShownOnTop ? ScrollDirection.DOWN : ScrollDirection.UP;
            return direction == showTabSwitcherScrollDirection && mSupportsSwipeToShowTabSwitcher;
        }

        /** Opens the tab switcher in response to a toolbar swipe. */
        private void showTabSwitcherFromSwipe() {
            RecordUserAction.record("MobileToolbarSwipeOpenStackView");
            TabSwitcherUtils.showHubLayout(
                    LayoutManagerChrome.this, /* animate= */ true, HubShowReason.TOOLBAR_SWIPE);
        }

        private boolean canSwipeToHideControls(
                @Nullable Tab tab, @ScrollDirection int direction, boolean toolbarShownOnTop) {
            if (tab == null) {
                return false;
            }
            @ScrollDirection
            int hideControlsScrollDirection =
                    toolbarShownOnTop ? ScrollDirection.UP : ScrollDirection.DOWN;
            return direction == hideControlsScrollDirection
                    && canControlsScrollOff(toolbarShownOnTop)
                    && !tab.isNativePage()
                    && tab.getWebContents() != null
                    && TabBrowserControlsConstraintsHelper.getConstraints(tab)
                            == BrowserControlsState.BOTH;
        }

        /** Returns whether the controls on the toolbar's side can scroll off screen. */
        private boolean canControlsScrollOff(boolean toolbarShownOnTop) {
            // Locked controls (e.g. the top controls on large tablets and desktop) have a min
            // height equal to their height, so hiding them would be a no-op.
            BrowserControlsManager controls = mHost.getBrowserControlsManager();
            return toolbarShownOnTop
                    ? controls.getTopControlsMinHeight() < controls.getTopControlsHeight()
                    : controls.getBottomControlsMinHeight() < controls.getBottomControlsHeight();
        }

        /** Returns whether the toolbar is on top, according to the live controls position. */
        private boolean isToolbarOnTop() {
            return mHost.getBrowserControlsManager().getControlsPosition() == ControlsPosition.TOP;
        }
    }

    /**
     * @param id The id of the {@link Tab} to search for.
     * @return A {@link Tab} instance or {@code null} if it could be found.
     */
    protected @Nullable Tab getTabById(int id) {
        TabModelSelector selector = getTabModelSelector();
        return selector == null ? null : selector.getTabById(id);
    }

    @Override
    protected void switchToTab(@Nullable Tab tab, int lastTabId) {
        if (tab == null || lastTabId == Tab.INVALID_TAB_ID || tab.getId() == lastTabId) {
            return;
        }

        mToolbarSwipeLayout.setSwitchToTab(tab.getId(), lastTabId);
        showLayout(LayoutType.TOOLBAR_SWIPE, false);
    }

    private boolean isActivityFinishingOrDestroyed() {
        Activity activity = ContextUtils.activityFromContext(mHost.getContext());
        return activity != null && (activity.isFinishing() || activity.isDestroyed());
    }

    private void onTabContentManager(TabContentManager tabContentManager) {
        assert mTabContentManager == null;
        mTabContentManager = tabContentManager;
        mTabContentManager.addThumbnailChangeListener(mThumbnailChangeListener);
        if (mHubLayout != null) {
            mHubLayout.setTabContentManager(mTabContentManager);
        }
        if (mTabContentManagerSupplier != null) {
            mTabContentManagerSupplier.removeObserver(mOnTabContentManager);
        }
    }
}
