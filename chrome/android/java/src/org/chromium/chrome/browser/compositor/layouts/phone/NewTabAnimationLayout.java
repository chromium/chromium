// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.layouts.phone;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.animation.Animator;
import android.animation.AnimatorSet;
import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.Insets;
import android.graphics.Point;
import android.graphics.Rect;
import android.graphics.RectF;
import android.os.Build;
import android.os.Handler;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;

import androidx.annotation.ColorInt;
import androidx.annotation.Px;

import org.chromium.base.Callback;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.build.annotations.EnsuresNonNull;
import org.chromium.build.annotations.EnsuresNonNullIf;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserStateBrowserControlsVisibilityDelegate;
import org.chromium.chrome.browser.compositor.CompositorViewHolder;
import org.chromium.chrome.browser.compositor.layouts.Layout;
import org.chromium.chrome.browser.compositor.layouts.LayoutRenderHost;
import org.chromium.chrome.browser.compositor.layouts.LayoutUpdateHost;
import org.chromium.chrome.browser.compositor.layouts.components.LayoutTab;
import org.chromium.chrome.browser.compositor.layouts.eventfilter.BlackHoleEventFilter;
import org.chromium.chrome.browser.compositor.layouts.phone.NewBackgroundTabAnimationHostView.AnimationType;
import org.chromium.chrome.browser.compositor.scene_layer.StaticTabContent;
import org.chromium.chrome.browser.compositor.scene_layer.StaticTabPane;
import org.chromium.chrome.browser.compositor.scene_layer.StaticTabSceneLayer;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.fullscreen.BrowserControlsManager;
import org.chromium.chrome.browser.hub.NewTabAnimationUtils;
import org.chromium.chrome.browser.hub.NewTabAnimationUtils.RectStart;
import org.chromium.chrome.browser.layouts.EventFilter;
import org.chromium.chrome.browser.layouts.LayoutStateProvider;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.layouts.scene_layer.SceneLayer;
import org.chromium.chrome.browser.ntp.NewTabPage;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabContextMenuData;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabLaunchTypeUtils;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabmodel.OverridableTabCount;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.toolbar.ToolbarManager;
import org.chromium.chrome.browser.toolbar.ToolbarPositionController;
import org.chromium.chrome.browser.toolbar.top.ToggleTabStackButton;
import org.chromium.chrome.browser.ui.android.bars_common.TabSwitcherButtonView;
import org.chromium.chrome.browser.ui.bottombar.BottomBarConfigUtils;
import org.chromium.chrome.browser.ui.bottombar.BottomBarUtils;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeUtils;
import org.chromium.chrome.browser.ui.edge_to_edge.TopInsetProvider;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.components.browser_ui.widget.animation.CancelAwareAnimatorListener;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.sensitive_content.SensitiveContentClient;
import org.chromium.components.sensitive_content.SensitiveContentFeatures;
import org.chromium.ui.animation.RunOnNextLayout;
import org.chromium.ui.base.LocalizationUtils;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.edge_to_edge.EdgeToEdgeSupplier;
import org.chromium.ui.resources.ResourceManager;
import org.chromium.ui.util.TokenHolder;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;

/**
 * Layout for showing animations when new tabs are created. This layout uses Android animators
 * rather than compositor animations and uses modern UX designs.
 */
@NullMarked
public class NewTabAnimationLayout extends Layout {
    private static final long ANIMATION_TIMEOUT_MS = 800L;
    private final LayoutStateProvider mLayoutStateProvider;
    private final ViewGroup mContentContainer;
    private final ViewGroup mAnimationHostView;
    private final CompositorViewHolder mCompositorViewHolder;
    private final BlackHoleEventFilter mBlackHoleEventFilter;
    private final Handler mHandler;
    private final ToolbarManager mToolbarManager;
    private final NonNullObservableSupplier<Boolean> mScrimVisibilitySupplier;
    private final NonNullObservableSupplier<Float> mNtpSearchBoxTransitionPercentageSupplier;
    private final OverridableTabCount mOverridableTabCount;
    private final BrowserControlsManager mBrowserControlsManager;
    private final BrowserStateBrowserControlsVisibilityDelegate mBrowserVisibilityDelegate;
    private final TopInsetProvider mTopInsetProvider;
    private final MonotonicObservableSupplier<EdgeToEdgeController> mEdgeToEdgeControllerSupplier;
    private final NewBackgroundTabAnimationData mNewBackgroundTabAnimationData;
    private final boolean mIsBottomBarEnabled;

    private TopInsetProvider.@Nullable Observer mTopInsetProviderObserver;
    private EdgeToEdgeSupplier.@Nullable ChangeObserver mEdgeToEdgeChangeObserver;
    private @Nullable Callback<EdgeToEdgeController> mEdgeToEdgeControllerCallback;
    private @Nullable EdgeToEdgeController mEdgeToEdgeController;
    private @Nullable StaticTabSceneLayer mSceneLayer;
    private @Nullable NewBackgroundTabAnimationHostView mBackgroundHostView;
    private @Nullable NewForegroundTabAnimationHostView mForegroundHostView;
    private @Nullable AnimatorSet mTabCreatedBackgroundAnimation;
    // The real tab switcher button view. This is used to update the view visibility based on the
    // background animation progress.
    private @Nullable View mTabSwitcherButton;
    private @Nullable Runnable mAnimationRunnable;
    private @Nullable Runnable mTimeoutRunnable;
    private @Nullable Callback<Boolean> mVisibilityObserver;
    private @TabId int mNextTabId = Tab.INVALID_TAB_ID;
    private int mBrowserControlsVisibilityToken = TokenHolder.INVALID_TOKEN;
    private int mOverridableTabCountToken = TokenHolder.INVALID_TOKEN;
    private int mTopPadding;
    private boolean mSkipForceAnimationToFinish;
    // Whether an initial system top inset has been supplied by either EdgeToEdgeController or the
    // legacy TopInsetProvider.
    private boolean mTopInsetProviderAvailable;
    private @Px int mSystemTopInset = Insets.NONE.top;
    private boolean mRunOnNextLayoutImmediatelyForTesting;

    /**
     * Creates an instance of the {@link NewTabAnimationLayout}.
     *
     * @param context The current Android's context.
     * @param updateHost The {@link LayoutUpdateHost} view for this layout.
     * @param renderHost The {@link LayoutRenderHost} view for this layout.
     * @param layoutStateProvider Provider for layout state updates.
     * @param contentContainer The container for content sensitivity.
     * @param compositorViewHolderSupplier Supplier to the {@link CompositorViewHolder} instance.
     * @param animationHostView The host view for animations.
     * @param toolbarManager The {@link ToolbarManager} instance.
     * @param browserControlsManager The {@link BrowserControlsManager} instance.
     * @param scrimVisibilitySupplier Supplier for the Scrim visibility.
     * @param topInsetProvider The {@link TopInsetProvider} instance.
     * @param edgeToEdgeControllerSupplier Supplier for {@link EdgeToEdgeController}.
     */
    public NewTabAnimationLayout(
            Context context,
            LayoutUpdateHost updateHost,
            LayoutRenderHost renderHost,
            LayoutStateProvider layoutStateProvider,
            ViewGroup contentContainer,
            CompositorViewHolder compositorViewHolder,
            ViewGroup animationHostView,
            ToolbarManager toolbarManager,
            BrowserControlsManager browserControlsManager,
            NonNullObservableSupplier<Boolean> scrimVisibilitySupplier,
            TopInsetProvider topInsetProvider,
            MonotonicObservableSupplier<EdgeToEdgeController> edgeToEdgeControllerSupplier) {
        super(context, updateHost, renderHost);
        mLayoutStateProvider = layoutStateProvider;
        mContentContainer = contentContainer;
        mCompositorViewHolder = compositorViewHolder;
        mBlackHoleEventFilter = new BlackHoleEventFilter(context);
        mAnimationHostView = animationHostView;
        mHandler = new Handler();
        mToolbarManager = toolbarManager;
        mScrimVisibilitySupplier = scrimVisibilitySupplier;
        mNtpSearchBoxTransitionPercentageSupplier =
                toolbarManager.getNtpSearchBoxTransitionPercentageSupplier();
        mOverridableTabCount = mToolbarManager.getOverridableTabCount();
        mBrowserControlsManager = browserControlsManager;
        mBrowserVisibilityDelegate = browserControlsManager.getBrowserVisibilityDelegate();
        mTopInsetProvider = topInsetProvider;
        mEdgeToEdgeControllerSupplier = edgeToEdgeControllerSupplier;
        mNewBackgroundTabAnimationData =
                new NewBackgroundTabAnimationData(animationHostView, toolbarManager);

        // Set up observer to handle edge-to-edge changes.
        if (EdgeToEdgeUtils.isEdgeToEdgeRefactorEnabled()) {
            EdgeToEdgeSupplier.ChangeObserver changeObserver =
                    (bottomInset, isDrawingToEdge, isPageOptInToEdge) -> {
                        if (mEdgeToEdgeController != null) {
                            onToEdgeChange(mEdgeToEdgeController.getSystemTopInsetPx());
                        }
                    };
            mEdgeToEdgeChangeObserver = changeObserver;
            mEdgeToEdgeControllerCallback =
                    controller -> {
                        if (mEdgeToEdgeController != null) {
                            mEdgeToEdgeController.unregisterObserver(changeObserver);
                        }
                        mEdgeToEdgeController = controller;
                        controller.registerObserver(changeObserver);
                        onToEdgeChange(controller.getSystemTopInsetPx());
                    };
            mEdgeToEdgeControllerSupplier.addSyncObserverAndCallIfNonNull(
                    mEdgeToEdgeControllerCallback);
        } else {
            mTopInsetProviderObserver =
                    (systemTopInset, consumeTopInset, layoutType) -> onToEdgeChange(systemTopInset);
            mTopInsetProvider.addObserver(mTopInsetProviderObserver);
        }
        mIsBottomBarEnabled = BottomBarConfigUtils.isBottomBarEnabled(context);
    }

    @Override
    public void onFinishNativeInitialization() {
        ensureSceneLayerExists();
    }

    @Override
    public void destroy() {
        if (mEdgeToEdgeControllerCallback != null) {
            mEdgeToEdgeControllerSupplier.removeObserver(mEdgeToEdgeControllerCallback);
            mEdgeToEdgeControllerCallback = null;
        }
        if (mEdgeToEdgeController != null && mEdgeToEdgeChangeObserver != null) {
            mEdgeToEdgeController.unregisterObserver(mEdgeToEdgeChangeObserver);
            mEdgeToEdgeController = null;
        }
        mEdgeToEdgeChangeObserver = null;
        if (mTopInsetProviderObserver != null) {
            mTopInsetProvider.removeObserver(mTopInsetProviderObserver);
            mTopInsetProviderObserver = null;
        }
        if (mSceneLayer != null) {
            mSceneLayer.destroy();
            mSceneLayer = null;
        }
    }

    @Override
    public void setTabContentManager(TabContentManager tabContentManager) {
        super.setTabContentManager(tabContentManager);
        if (mSceneLayer != null && tabContentManager != null) {
            mSceneLayer.setTabContentManager(tabContentManager);
        }
    }

    @Override
    public @ViewportMode int getViewportMode() {
        return ViewportMode.USE_PREVIOUS_BROWSER_CONTROLS_STATE;
    }

    @Override
    public boolean handlesTabCreating() {
        return true;
    }

    @Override
    protected EventFilter getEventFilter() {
        return mBlackHoleEventFilter;
    }

    @Override
    public @Nullable SceneLayer getSceneLayer() {
        return mSceneLayer;
    }

    @Override
    public int getLayoutType() {
        return LayoutType.SIMPLE_ANIMATION;
    }

    @Override
    public void show(long time, boolean animate) {
        super.show(time, animate);

        mNextTabId = Tab.INVALID_TAB_ID;
        reset();

        if (mTabModelSelector == null || mTabContentManager == null) return;

        @Nullable Tab tab = mTabModelSelector.getCurrentTab();
        if (tab != null && tab.isNativePage()) {
            mTabContentManager.cacheTabThumbnail(tab, /* deferUntilNextFrame= */ false);
        }
    }

    @Override
    public void doneHiding() {
        assumeNonNull(mTabModelSelector);
        TabModelUtils.selectTabById(mTabModelSelector, mNextTabId, TabSelectionType.FROM_USER);
        super.doneHiding();
        updateAnimationHostViewSensitivity(Tab.INVALID_TAB_ID);
    }

    @Override
    protected void forceAnimationToFinish() {
        if (mSkipForceAnimationToFinish) {
            mSkipForceAnimationToFinish = false;
            return;
        }
        runQueuedRunnableIfExists();
        if (mForegroundHostView != null) {
            mForegroundHostView.forceAnimationToFinish();
            mAnimationHostView.removeView(mForegroundHostView);
            mForegroundHostView = null;
        }
        if (mTabCreatedBackgroundAnimation != null) {
            mTabCreatedBackgroundAnimation.end();
        }
    }

    @Override
    public void onTabCreating(@TabId int sourceTabId) {
        reset();

        ensureSourceTabCreated(sourceTabId);
        updateAnimationHostViewSensitivity(sourceTabId);
    }

    @Override
    public void onTabCreated(
            long time,
            @TabId int id,
            int index,
            @TabId int sourceId,
            boolean newIsIncognito,
            boolean background,
            float originX,
            float originY) {
        assert mTabModelSelector != null;
        mTopPadding = 0;
        Tab newTab = mTabModelSelector.getModel(newIsIncognito).getTabById(id);
        if (newTab != null
                && TabLaunchTypeUtils.shouldKeepCurrentTabOnAnimation(newTab.getLaunchType())) {
            // Tab selection will no-op for Tab.INVALID_TAB_ID. This operation should not change
            // the current tab. If for some reason this is the last tab it will be automatically
            // selected.
            mNextTabId = Tab.INVALID_TAB_ID;
            startHiding();
            return;
        }

        ensureSourceTabCreated(sourceId);
        updateAnimationHostViewSensitivity(sourceId);
        mSkipForceAnimationToFinish = false;
        forceAnimationToFinish();
        @Nullable Tab oldTab = mTabModelSelector.getTabById(sourceId);

        if (background && oldTab != null) {
            Context context = getContext();
            boolean isRegularNtp =
                    (oldTab.getUrl() != null)
                            && UrlUtilities.isNtpUrl(oldTab.getUrl())
                            && !oldTab.isIncognitoBranded();

            @Nullable TabContextMenuData data = TabContextMenuData.getForTab(oldTab);
            int defaultX = Math.round(mAnimationHostView.getWidth() / 2f);
            int defaultY = Math.round(mAnimationHostView.getHeight() / 2f);
            @Nullable Point point;
            @Px int x;
            @Px int y;
            if (isRegularNtp) {
                point = assumeNonNull((NewTabPage) oldTab.getNativePage()).getLastTouchPosition();
                x = point.x != -1 ? point.x : defaultX;
                y = point.y != -1 ? point.y : defaultY;
            } else {
                point = data == null ? null : data.getLastTriggeringTouchPositionDp();
                if (point != null) {
                    x = ViewUtils.dpToPx(context, point.x);
                    y = ViewUtils.dpToPx(context, point.y);
                } else {
                    x = defaultX;
                    y = defaultY;
                }
            }

            NonNullObservableSupplier<Boolean> visibilitySupplier =
                    data != null && !isRegularNtp
                            ? data.getTabContextMenuVisibilitySupplier()
                            : mScrimVisibilitySupplier;
            tabCreatedInBackground(oldTab, isRegularNtp, x, y, visibilitySupplier);
        } else {
            assumeNonNull(newTab);
            mTopPadding = getTopInsetIfNeeded(newTab);
            tabCreatedInForeground(id, sourceId, newIsIncognito, oldTab, newTab);
        }
    }

    @Override
    protected void updateLayout(long time, long dt) {
        ensureSceneLayerExists();
        if (!hasLayoutTab()) return;

        boolean needUpdate = updateSnap(dt, getLayoutTab());
        if (needUpdate) requestUpdate();
    }

    @Override
    protected void updateSceneLayer(
            RectF viewport,
            RectF contentViewport,
            TabContentManager tabContentManager,
            ResourceManager resourceManager,
            BrowserControlsStateProvider browserControls) {
        ensureSceneLayerExists();
        if (!hasLayoutTab()) return;

        LayoutTab layoutTab = getLayoutTab();
        float x = layoutTab.getRenderX() * LayoutTab.sDpToPx;
        float y =
                browserControls.getContentOffset()
                        + mTopPadding
                        + layoutTab.getRenderY() * LayoutTab.sDpToPx;
        mSceneLayer.update(
                isActive(),
                x,
                y,
                layoutTab.getBackgroundColor(),
                /* contentOffsetTag= */ null,
                Collections.singletonList(
                        StaticTabPane.unbounded(StaticTabContent.fromLayoutTab(layoutTab))));
    }

    /**
     * Returns true if the foreground animation is running (excluding {@link #mFadeAnimator}).
     *
     * <p>Including {@link #mFadeAnimator} would prevent {@link #doneHiding} from being called
     * during the animation cycle in {@link
     * org.chromium.chrome.browser.compositor.layouts.LayoutManagerImpl#onUpdate(long, long)}.
     *
     * <p>There is also a race condition in {@link #tabCreatedInBackground} where {@link
     * org.chromium.chrome.browser.compositor.layouts.LayoutManagerImpl#onUpdate(long, long)} gets
     * called when the animation already started, causing the layout to freeze. Hence, we skip this
     * check for the background animation.
     */
    @Override
    public boolean isRunningAnimations() {
        boolean isRunning =
                mForegroundHostView != null && mForegroundHostView.isExpandAnimationRunning();
        return isRunning;
    }

    private void reset() {
        mLayoutTabs = null;
    }

    @EnsuresNonNullIf({"mLayoutTabs"})
    private boolean hasLayoutTab() {
        return mLayoutTabs != null && mLayoutTabs.length > 0;
    }

    private LayoutTab getLayoutTab() {
        assert hasLayoutTab();
        return mLayoutTabs[0];
    }

    @EnsuresNonNull({"mSceneLayer"})
    private void ensureSceneLayerExists() {
        if (mSceneLayer != null) return;

        mSceneLayer = new StaticTabSceneLayer(/* canUseThumbnail= */ true);
        if (mTabContentManager == null) return;

        mSceneLayer.setTabContentManager(mTabContentManager);
    }

    private void ensureSourceTabCreated(@TabId int sourceTabId) {
        if (hasLayoutTab() && mLayoutTabs[0].getId() == sourceTabId) return;

        assumeNonNull(mTabModelSelector);
        @Nullable Tab tab = mTabModelSelector.getTabById(sourceTabId);
        if (tab == null) return;
        LayoutTab sourceLayoutTab = createLayoutTab(sourceTabId);

        mLayoutTabs = new LayoutTab[] {sourceLayoutTab};
        updateCacheVisibleIds(Collections.singletonList(sourceTabId));
    }

    private void updateAnimationHostViewSensitivity(@TabId int sourceTabId) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.VANILLA_ICE_CREAM
                || !ChromeFeatureList.isEnabled(SensitiveContentFeatures.SENSITIVE_CONTENT)
                || !ChromeFeatureList.isEnabled(
                        SensitiveContentFeatures.SENSITIVE_CONTENT_WHILE_SWITCHING_TABS)) {
            return;
        }

        assumeNonNull(mTabModelSelector);
        if (sourceTabId != TabModel.INVALID_TAB_INDEX) {
            // This code can be reached from both {@link NewTabAnimationLayout#onTabCreating}
            // and {@link NewTabAnimationLayout#onTabCreated}. If the content container is
            // already sensitive, there is no need to mark it as sensitive again.
            if (mContentContainer.getContentSensitivity() == View.CONTENT_SENSITIVITY_SENSITIVE) {
                return;
            }
            @Nullable Tab tab = mTabModelSelector.getTabById(sourceTabId);
            if (tab == null || !tab.getTabHasSensitiveContent()) {
                return;
            }
            mContentContainer.setContentSensitivity(View.CONTENT_SENSITIVITY_SENSITIVE);
            RecordHistogram.recordEnumeratedHistogram(
                    "SensitiveContent.SensitiveTabSwitchingAnimations",
                    SensitiveContentClient.TabSwitchingAnimation.NEW_TAB_IN_BACKGROUND,
                    SensitiveContentClient.TabSwitchingAnimation.COUNT);
        } else {
            mContentContainer.setContentSensitivity(View.CONTENT_SENSITIVITY_NOT_SENSITIVE);
        }
    }

    /**
     * Gets the position where the {@link #mRectView} should start from for the new foreground tab
     * animation.
     *
     * @param oldTab The current {@link Tab}.
     * @param newTab The new {@link Tab} to animate.
     */
    private @RectStart int getForegroundRectStart(@Nullable Tab oldTab, Tab newTab) {
        @TabLaunchType int tabLaunchType = newTab.getLaunchType();
        if (oldTab == null || TabLaunchTypeUtils.isLongpressForegroundLaunch(tabLaunchType)) {
            return RectStart.CENTER;
        }

        if (mIsBottomBarEnabled) {
            return RectStart.BOTTOM_CENTER;
        }

        boolean oldTabHasTopToolbar = ToolbarPositionController.shouldShowToolbarOnTop(oldTab);
        boolean newTabHasTopToolbar = ToolbarPositionController.shouldShowToolbarOnTop(newTab);

        if (oldTabHasTopToolbar && newTabHasTopToolbar) {
            return RectStart.TOP_TOOLBAR;
        } else if (oldTabHasTopToolbar) {
            return RectStart.TOP;
        } else if (newTabHasTopToolbar) {
            return RectStart.BOTTOM;
        } else {
            return RectStart.BOTTOM_TOOLBAR;
        }
    }

    private int getBottomControlsHeightForTab(
            @Nullable Tab tab, @Nullable EdgeToEdgeController edgeToEdgeController) {
        if (tab == null || tab.getUrl() == null) {
            return 0;
        }

        Context context = getContext();
        int height = 0;
        boolean hasBottomToolbar = false;
        if (!ToolbarPositionController.shouldShowToolbarOnTop(tab)) {
            height +=
                    context.getResources()
                            .getDimensionPixelSize(R.dimen.control_container_height);
            hasBottomToolbar = true;
        }

        if (mIsBottomBarEnabled) {
            height += BottomBarUtils.getBottomBarHeight(context, hasBottomToolbar);
        }

        // Edge-to-Edge Bottom Chin Height
        if (edgeToEdgeController != null && edgeToEdgeController.isDrawingToEdge()) {
            boolean isTabOptedIn = EdgeToEdgeUtils.isPageOptedIntoBottomEdgeToEdge(tab);
            boolean othersAreVisible = mIsBottomBarEnabled || hasBottomToolbar;
            // Stacker shows the chin if the page is not opted in, OR if other layers are visible
            // (VISIBLE_IF_OTHERS_VISIBLE resolves to true when othersAreVisible is true).
            if (!isTabOptedIn || othersAreVisible) {
                height += edgeToEdgeController.getSystemBottomInsetPx();
            }
        }
        return height;
    }

    /**
     * Runs the queued runnable immediately, if it exists.
     *
     * <p>It checks for and executes either {@link #mTimeoutRunnable} or {@link #mAnimationRunnable}
     * and removes the queued timeout runnable from {@link #mHandler}. If {@link
     * #mAnimationRunnable} is found, it calls {@link RunOnNextLayout#runOnNextLayoutRunnables()} in
     * the View to run {@link #mAnimationRunnable} and ensure a valid animation status before
     * calling {@link AnimatorSet#end()}.
     */
    private void runQueuedRunnableIfExists() {
        if (mTimeoutRunnable != null) {
            mHandler.removeCallbacks(mTimeoutRunnable);
            mTimeoutRunnable.run();
        } else if (mAnimationRunnable != null) {
            if (mForegroundHostView != null) {
                mForegroundHostView.runOnNextLayoutRunnables();
            }
            if (mBackgroundHostView != null) mBackgroundHostView.runOnNextLayoutRunnables();
        }
        assert mTimeoutRunnable == null : "Timeout runnable exists";
        assert mAnimationRunnable == null : "Animation runnable exists";
    }

    private void setRunOnNextLayout(RunOnNextLayout view, Runnable r) {
        view.runOnNextLayout(r);
        if (mRunOnNextLayoutImmediatelyForTesting) view.runOnNextLayoutRunnables();
    }

    /**
     * Animates opening a tab in the foreground.
     *
     * @param id The id of the new tab to animate.
     * @param sourceId The id of the tab that spawned this new tab.
     * @param newIsIncognito True if the new tab is an incognito tab.
     * @param oldTab The current {@link Tab}.
     * @param newTab The new {@link Tab} to animate.
     */
    private void tabCreatedInForeground(
            @TabId int id,
            @TabId int sourceId,
            boolean newIsIncognito,
            @Nullable Tab oldTab,
            Tab newTab) {
        LayoutTab newLayoutTab = createLayoutTab(id);
        if (mLayoutTabs == null || mLayoutTabs.length == 0) {
            mLayoutTabs = new LayoutTab[] {newLayoutTab};
            updateCacheVisibleIds(Collections.singletonList(id));
        } else {
            mLayoutTabs = new LayoutTab[] {mLayoutTabs[0], newLayoutTab};
            updateCacheVisibleIds(new ArrayList<>(Arrays.asList(id, sourceId)));
        }

        // TODO(crbug.com/463341238): Investigate why the old tab flickers when switching to the new
        // tab.
        requestUpdate();

        Context context = getContext();

        boolean isRtl = LocalizationUtils.isLayoutRtl();

        int radius =
                context.getResources()
                        .getDimensionPixelSize(R.dimen.new_tab_animation_rect_corner_radius);
        int[] startRadii = new int[4];
        Arrays.fill(startRadii, radius);

        Rect initialRect = new Rect();
        Rect finalRect = new Rect();
        Rect hostViewRect = new Rect();
        mAnimationHostView.getGlobalVisibleRect(hostViewRect);
        @RectStart int rectStart = getForegroundRectStart(oldTab, newTab);

        @Nullable EdgeToEdgeController edgeToEdgeController = mEdgeToEdgeControllerSupplier.get();

        int oldTabHeight = getBottomControlsHeightForTab(oldTab, edgeToEdgeController);
        int newTabHeight = getBottomControlsHeightForTab(newTab, edgeToEdgeController);
        int heightDifference = oldTabHeight - newTabHeight;

        if (rectStart != RectStart.CENTER) {
            RectF compositorViewportRectf = new RectF();
            mCompositorViewHolder.getVisibleViewport(compositorViewportRectf);
            compositorViewportRectf.round(finalRect);

            // Without adding/subtracting 1px, the origin corner shows a bit of blinking when
            // running the animation. Doing so ensures the {@link ShrinkExpandImageView} fully
            // covers the origin corner.
            if (rectStart == RectStart.TOP || rectStart == RectStart.TOP_TOOLBAR) {
                startRadii[0] = 0;
                mCompositorViewHolder.getWindowViewport(compositorViewportRectf);
                finalRect.bottom = Math.round(compositorViewportRectf.bottom) - newTabHeight;
                finalRect.top = rectStart == RectStart.TOP ? -1 : finalRect.top - 1;
            } else {
                startRadii[2] = 0;
                if (rectStart == RectStart.BOTTOM_CENTER || rectStart == RectStart.BOTTOM_TOOLBAR) {
                    startRadii[3] = 0;
                }
                if (rectStart == RectStart.BOTTOM_CENTER || rectStart == RectStart.BOTTOM_TOOLBAR) {
                    finalRect.bottom += heightDifference;
                }
                finalRect.bottom =
                        rectStart == RectStart.BOTTOM
                                ? hostViewRect.bottom + 1 - newTabHeight
                                : finalRect.bottom + 1;

                // 0 instead of -1 since the rect is not expanding from this corner.
                finalRect.top = 0;
            }
            if (isRtl) {
                finalRect.right += 1;
            } else {
                finalRect.left -= 1;
            }
        } else {
            finalRect = hostViewRect;
            Rect compositorViewRect = new Rect();
            mCompositorViewHolder.getGlobalVisibleRect(compositorViewRect);
            finalRect.bottom -= compositorViewRect.top;

            // 0 instead of -1 since the rect is not expanding from this corner.
            finalRect.top = 0;
        }

        if (mTopInsetProviderAvailable) {
            // Adjust rect proportions for top padding in E2E.
            final boolean isNewTabE2E = mTopPadding > 0;
            final boolean isOldTabE2E = NtpCustomizationUtils.supportsEnableEdgeToEdgeOnTop(oldTab);
            if (isNewTabE2E && isOldTabE2E) {
                // Case: E2E -> E2E.
                finalRect.top += mTopPadding;
            } else if (isNewTabE2E) {
                // Case: non-E2E -> E2E, or null -> E2E.
                finalRect.offset(0, mTopPadding);
            } else if (isOldTabE2E) {
                // Case: E2E -> non-E2E.
                finalRect.bottom -= mSystemTopInset;
            }
        }

        NewTabAnimationUtils.updateRects(rectStart, isRtl, initialRect, finalRect);

        if (rectStart == RectStart.BOTTOM_CENTER
                || rectStart == RectStart.BOTTOM_TOOLBAR
                || rectStart == RectStart.BOTTOM) {
            initialRect.offset(0, -heightDifference);
        }

        float scaleFactor = (float) initialRect.width() / finalRect.width();
        int[] endRadii = new int[4];
        for (int i = 0; i < 4; ++i) {
            endRadii[i] = Math.round(startRadii[i] * scaleFactor);
        }

        @ColorInt
        int backgroundColor = NewTabAnimationUtils.getBackgroundColor(context, newIsIncognito);

        NewForegroundTabAnimationHostView.Listener listener =
                new NewForegroundTabAnimationHostView.Listener() {
                    @Override
                    public void onExpandAnimationFinished() {
                        mSkipForceAnimationToFinish = true;
                        startHiding();
                        assumeNonNull(mTabModelSelector);
                        @Nullable Tab tab =
                                mTabModelSelector.getModel(newIsIncognito).getTabById(id);
                        if (tab != null && !tab.isClosing() && !tab.isDestroyed()) {
                            mTabModelSelector.selectModel(newIsIncognito);
                            mNextTabId = id;
                        } else {
                            mNextTabId = Tab.INVALID_TAB_ID;
                        }
                    }

                    @Override
                    public void onForegroundAnimationFinished() {
                        assumeNonNull(mForegroundHostView);
                        mAnimationHostView.removeView(mForegroundHostView);
                        mForegroundHostView = null;
                    }
                };

        final Rect finalAnimationRect = new Rect(finalRect);
        mAnimationRunnable =
                () -> {
                    mAnimationRunnable = null;
                    // Make View visible once the animation is ready to start.
                    assumeNonNull(mForegroundHostView);
                    mForegroundHostView.startAnimation(finalAnimationRect, endRadii);
                };

        mForegroundHostView =
                new NewForegroundTabAnimationHostView(
                        context, initialRect, startRadii, backgroundColor, isRtl, listener);
        mAnimationHostView.addView(mForegroundHostView);
        setRunOnNextLayout(mForegroundHostView, mAnimationRunnable);
    }

    /**
     * Animates opening a tab in the background.
     *
     * @param animationTab The tab being animated over.
     * @param isRegularNtp True if the old tab is regular NTP.
     * @param x The x coordinate of the originating touch input in px.
     * @param y The y coordinate of the originating touch input in px.
     * @param visibilitySupplier The visibility supplier for either the context menu or the NTP
     *     bottom sheet's scrim.
     */
    private void tabCreatedInBackground(
            Tab animationTab,
            boolean isRegularNtp,
            @Px int x,
            @Px int y,
            NonNullObservableSupplier<Boolean> visibilitySupplier) {
        boolean isIncognito = animationTab.isIncognitoBranded();
        assert assumeNonNull(mLayoutTabs).length == 1;
        mSkipForceAnimationToFinish = true;
        forceHidingImmediatelyIfNeeded(isRegularNtp);

        // Acquire a persistent controls token for non-regular NTPs or when the bottom bar is
        // enabled. This forces BrowserControlsState.SHOWN so NtpScrollListener pauses
        // scroll-to-hide behavior and locks controls in place during the background tab animation.
        if ((!isRegularNtp || mIsBottomBarEnabled)
                && mBrowserControlsVisibilityToken == TokenHolder.INVALID_TOKEN) {
            mBrowserControlsVisibilityToken = mBrowserVisibilityDelegate.showControlsPersistent();
        }
        // Immediately snap controls to offset 0 (fully visible) on a regular NTP when the bottom
        // bar is enabled, ensuring mNewBackgroundTabAnimationData.captureState() measures the
        // target tab switcher button in its resting visible position.
        if (isRegularNtp && mIsBottomBarEnabled) {
            mBrowserControlsManager.showAndroidControls(/* animate= */ false);
        }

        Rect compositorViewRect = new Rect();
        mCompositorViewHolder.getGlobalVisibleRect(compositorViewRect);

        int expectedToolbarTop = compositorViewRect.top + getTopInsetIfNeeded(animationTab);
        mNewBackgroundTabAnimationData.captureState(animationTab, isRegularNtp, expectedToolbarTop);

        Context context = getContext();
        mBackgroundHostView =
                (NewBackgroundTabAnimationHostView)
                        LayoutInflater.from(context)
                                .inflate(
                                        R.layout.new_background_tab_animation_host_view,
                                        mAnimationHostView,
                                        false);
        assumeNonNull(mTabModelSelector);
        int prevTabCount = mTabModelSelector.getModel(isIncognito).getCount() - 1;
        mOverridableTabCountToken = mOverridableTabCount.setCount(prevTabCount);

        Rect tabSwitcherRect = mNewBackgroundTabAnimationData.getTabSwitcherButtonRect();
        View tabSwitcherButton = mNewBackgroundTabAnimationData.getTabSwitcherButton();
        int buttonColor = mNewBackgroundTabAnimationData.getPrimaryColor();

        int animationType = mNewBackgroundTabAnimationData.getAnimationType();
        @BrandedColorScheme
        int brandedColorScheme = mNewBackgroundTabAnimationData.getBrandedColorScheme();
        ColorStateList iconTint = mNewBackgroundTabAnimationData.getIconTint();

        if (mTopInsetProviderAvailable && animationType == AnimationType.DEFAULT) {
            mTabSwitcherButton = tabSwitcherButton;
            buttonColor = Color.TRANSPARENT;
        }

        mBackgroundHostView.setUpAnimation(
                shouldShowNotificationIcon(tabSwitcherButton),
                tabSwitcherRect,
                isIncognito,
                mNewBackgroundTabAnimationData.isPositionOnTop(),
                buttonColor,
                animationType,
                brandedColorScheme,
                prevTabCount,
                compositorViewRect.top,
                compositorViewRect.left,
                iconTint);

        // {@link View#INVISIBLE} is needed to generate the geometry information.
        mBackgroundHostView.setVisibility(View.INVISIBLE);

        // It makes sure to add the view under the message container so the inner container in
        // NewBackgroundTabFakeTabSwitcherButton does not clash with the message view (Ex:
        // Translate).
        ViewGroup messageContainer = mAnimationHostView.findViewById(R.id.message_container);
        if (messageContainer != null) {
            int index = mAnimationHostView.indexOfChild(messageContainer);
            mAnimationHostView.addView(mBackgroundHostView, index);
        } else {
            mAnimationHostView.addView(mBackgroundHostView);
        }
        // This ensures the view to be properly laid out in order to do calculations within the
        // background animation host view. The main reason we need this is to get values from
        // {@link NewBackgroundTabSwitcherButton#getButtonLocation}.
        mAnimationRunnable =
                () -> {
                    mAnimationRunnable = null;
                    // If the tab to animate over was destroyed then just clean up.
                    if (animationTab.isDestroyed()) {
                        if (mTimeoutRunnable != null) {
                            mTimeoutRunnable.run();
                        }
                        return;
                    }
                    mTimeoutRunnable = null;
                    assumeNonNull(mTabModelSelector);
                    assumeNonNull(mBackgroundHostView);
                    boolean shouldObserveNtp =
                            isRegularNtp
                                    && animationType == AnimationType.DEFAULT
                                    && !mNewBackgroundTabAnimationData.isBottomBarEnabled();
                    AnimationInterruptor interruptor =
                            new AnimationInterruptor(
                                    mLayoutStateProvider,
                                    mTabModelSelector.getCurrentTabSupplier(),
                                    animationTab,
                                    mScrimVisibilitySupplier,
                                    mNtpSearchBoxTransitionPercentageSupplier,
                                    shouldObserveNtp,
                                    this::forceAnimationToFinish);
                    assumeNonNull(mBackgroundHostView);
                    mTabCreatedBackgroundAnimation = mBackgroundHostView.getAnimatorSet(x, y);
                    AnimationFreezeChecker checker =
                            new AnimationFreezeChecker(AnimationFreezeChecker.BACKGROUND_TAG);
                    mTabCreatedBackgroundAnimation.addListener(
                            new CancelAwareAnimatorListener() {
                                private void internalBackgroundCleanUp() {
                                    interruptor.destroy();
                                    cleanUpBackgroundAnimation();
                                }

                                @Override
                                public void onStart(Animator animation) {
                                    checker.onAnimationStart();

                                    if (mTabSwitcherButton != null) {
                                        mTabSwitcherButton.setVisibility(View.INVISIBLE);
                                    }
                                    // Release overridable tab count as soon as the animation starts
                                    // to avoid showing the old tab count if the user decides to
                                    // scroll up during AnimationType.NTP_PARTIAL_SCROLL or
                                    // AnimationType.NTP_FULL_SCROLL.
                                    mOverridableTabCount.releaseCount(mOverridableTabCountToken);
                                    mOverridableTabCountToken = TokenHolder.INVALID_TOKEN;
                                }

                                @Override
                                public void onEnd(Animator animation) {
                                    checker.onAnimationEnd();
                                    internalBackgroundCleanUp();
                                }

                                @Override
                                public void onCancel(Animator animation) {
                                    checker.onAnimationCancel();
                                    internalBackgroundCleanUp();
                                }
                            });
                    mBackgroundHostView.setVisibility(View.VISIBLE);
                    mTabCreatedBackgroundAnimation.start();
                };

        mTimeoutRunnable =
                () -> {
                    if (mTimeoutRunnable == null) return;
                    mTimeoutRunnable = null;
                    mAnimationRunnable = null;
                    cleanUpBackgroundAnimation();
                    mOverridableTabCount.releaseCount(mOverridableTabCountToken);
                    mOverridableTabCountToken = TokenHolder.INVALID_TOKEN;
                    if (mVisibilityObserver != null) {
                        visibilitySupplier.removeObserver(mVisibilityObserver);
                        mVisibilityObserver = null;
                    }
                };

        mVisibilityObserver =
                visible -> {
                    if (!visible) {
                        assert mTimeoutRunnable != null;
                        mHandler.removeCallbacks(mTimeoutRunnable);
                        mTimeoutRunnable = null;
                        assert mAnimationRunnable != null;
                        assert mBackgroundHostView != null;
                        setRunOnNextLayout(mBackgroundHostView, mAnimationRunnable);
                        visibilitySupplier.removeObserver(assumeNonNull(mVisibilityObserver));
                        mVisibilityObserver = null;
                    }
                };

        if (visibilitySupplier.get()) {
            visibilitySupplier.addSyncObserverAndPostIfNonNull(mVisibilityObserver);
            mHandler.postDelayed(mTimeoutRunnable, ANIMATION_TIMEOUT_MS);
        } else {
            setRunOnNextLayout(mBackgroundHostView, mAnimationRunnable);
        }
    }

    private void cleanUpBackgroundAnimation() {
        if (mTabSwitcherButton != null) {
            mTabSwitcherButton.setVisibility(View.VISIBLE);
            mTabSwitcherButton = null;
        }
        mTabCreatedBackgroundAnimation = null;
        mAnimationHostView.removeView(mBackgroundHostView);
        mBackgroundHostView = null;
        if (mBrowserControlsVisibilityToken != TokenHolder.INVALID_TOKEN) {
            mBrowserVisibilityDelegate.releasePersistentShowingToken(
                    mBrowserControlsVisibilityToken);
            mBrowserControlsVisibilityToken = TokenHolder.INVALID_TOKEN;
        }
    }

    private static boolean shouldShowNotificationIcon(View tabSwitcherButton) {
        if (tabSwitcherButton instanceof ToggleTabStackButton toggleTabStackButton) {
            return toggleTabStackButton.shouldShowNotificationIcon();
        } else if (tabSwitcherButton instanceof TabSwitcherButtonView tabSwitcherButtonView) {
            return tabSwitcherButtonView.isNotificationDotVisible();
        }
        return false;
    }

    private int getTopInsetIfNeeded(@Nullable Tab tab) {
        if (mTopInsetProviderAvailable
                && NtpCustomizationUtils.supportsEnableEdgeToEdgeOnTop(tab)) {
            return mSystemTopInset;
        }
        return 0;
    }

    private void forceHidingImmediatelyIfNeeded(boolean isNtp) {
        startHiding();
        if (mTopInsetProviderAvailable && isNtp) doneHiding();
    }

    /**
     * Updates the top inset when the edge-to-edge state or system top inset changes.
     *
     * @param systemTopInset The top inset from the system in pixels.
     */
    private void onToEdgeChange(@Px int systemTopInset) {
        mTopInsetProviderAvailable = true;
        mSystemTopInset = systemTopInset;
    }

    public void setRunOnNextLayoutImmediatelyForTesting(boolean runImmediately) {
        mRunOnNextLayoutImmediatelyForTesting = runImmediately;
    }

    protected void setNextTabIdForTesting(@TabId int nextTabId) {
        mNextTabId = nextTabId;
    }
}
