// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.layouts;

import static org.chromium.build.NullUtil.assertNonNull;

import android.content.Context;
import android.view.ViewGroup;

import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.compositor.CompositorViewHolder;
import org.chromium.chrome.browser.compositor.layouts.phone.NewTabAnimationLayout;
import org.chromium.chrome.browser.hub.HubLayoutDependencyHolder;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tab_ui.TabSwitcher;
import org.chromium.chrome.browser.tab_ui.TabSwitcherUtils;
import org.chromium.chrome.browser.tab_ui.TabSwitcherUtils.HubShowReason;
import org.chromium.chrome.browser.tabmodel.TabCreatorManager;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.theme.ToolbarThemeColorProvider;
import org.chromium.chrome.browser.toolbar.ControlContainer;
import org.chromium.chrome.browser.toolbar.ToolbarManager;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.edge_to_edge.TopInsetProvider;
import org.chromium.ui.resources.dynamics.DynamicResourceLoader;

import java.util.function.Supplier;

/**
 * {@link LayoutManagerChromePhone} is the specialization of {@link LayoutManagerChrome} for the
 * phone.
 */
@NullMarked
public class LayoutManagerChromePhone extends LayoutManagerChrome {
    private final Supplier<@Nullable CompositorViewHolder> mCompositorViewHolderSupplier;
    private final TopInsetProvider mTopInsetProvider;
    private final MonotonicObservableSupplier<EdgeToEdgeController> mEdgeToEdgeControllerSupplier;
    private final NonNullObservableSupplier<Boolean> mScrimVisibilitySupplier;
    private final ToolbarManager mToolbarManager;
    private final ViewGroup mContentView;
    private Layout mNewTabAnimationLayout;

    /**
     * Creates an instance of a {@link LayoutManagerChromePhone}.
     *
     * @param host A {@link LayoutManagerHost} instance.
     * @param contentContainer A {@link ViewGroup} for Android views to be bound to.
     * @param tabSwitcherSupplier Supplier for an interface to talk to the Grid Tab Switcher. Used
     *     to create overviewLayout if it has value, otherwise will use the accessibility overview
     *     layout.
     * @param tabModelSelectorSupplier Supplier for an interface to talk to the Tab Model Selector.
     * @param tabContentManagerSupplier Supplier of the manager providing tab thumbnail snapshots.
     * @param hubLayoutDependencyHolder The dependency holder for creating {@link HubLayout}.
     * @param compositorViewHolderSupplier Supplier of the {@link CompositorViewHolder} instance.
     * @param contentView The base content view.
     * @param toolbarManager The {@link ToolbarManager} instance.
     * @param scrimVisibilitySupplier Supplier for the Scrim visibility.
     * @param topInsetProvider The {@link TopInsetProvider} instance.
     * @param edgeToEdgeControllerSupplier Supplier of the {@link EdgeToEdgeController}.
     */
    public LayoutManagerChromePhone(
            LayoutManagerHost host,
            ViewGroup contentContainer,
            Supplier<@Nullable TabSwitcher> tabSwitcherSupplier,
            Supplier<TabModelSelector> tabModelSelectorSupplier,
            MonotonicObservableSupplier<TabContentManager> tabContentManagerSupplier,
            HubLayoutDependencyHolder hubLayoutDependencyHolder,
            Supplier<@Nullable CompositorViewHolder> compositorViewHolderSupplier,
            ViewGroup contentView,
            ToolbarManager toolbarManager,
            NonNullObservableSupplier<Boolean> scrimVisibilitySupplier,
            TopInsetProvider topInsetProvider,
            MonotonicObservableSupplier<EdgeToEdgeController> edgeToEdgeControllerSupplier) {
        super(
                host,
                contentContainer,
                tabSwitcherSupplier,
                tabModelSelectorSupplier,
                tabContentManagerSupplier,
                hubLayoutDependencyHolder);
        mCompositorViewHolderSupplier = compositorViewHolderSupplier;
        mContentView = contentView;
        mToolbarManager = toolbarManager;
        mScrimVisibilitySupplier = scrimVisibilitySupplier;
        mTopInsetProvider = topInsetProvider;
        mEdgeToEdgeControllerSupplier = edgeToEdgeControllerSupplier;
    }

    @Override
    public void destroy() {
        super.destroy();
        mNewTabAnimationLayout.destroy();
    }

    @Override
    @Initializer
    public void init(
            TabModelSelector selector,
            TabCreatorManager creator,
            @Nullable ControlContainer controlContainer,
            DynamicResourceLoader dynamicResourceLoader,
            ToolbarThemeColorProvider toolbarColorProvider,
            NonNullObservableSupplier<Integer> bottomControlsOffsetSupplier) {
        Context context = mHost.getContext();
        LayoutRenderHost renderHost = mHost.getLayoutRenderHost();

        mNewTabAnimationLayout =
                new NewTabAnimationLayout(
                        context,
                        this,
                        renderHost,
                        this,
                        getContentContainer(),
                        assertNonNull(mCompositorViewHolderSupplier.get()),
                        mContentView,
                        mToolbarManager,
                        getBrowserControlsManager(),
                        mScrimVisibilitySupplier,
                        mTopInsetProvider,
                        mEdgeToEdgeControllerSupplier);

        super.init(
                selector,
                creator,
                controlContainer,
                dynamicResourceLoader,
                toolbarColorProvider,
                bottomControlsOffsetSupplier);

        // Initialize Layouts
        TabContentManager tabContentManager = mTabContentManagerSupplier.get();
        assert tabContentManager != null;
        mNewTabAnimationLayout.setTabModelSelector(selector);
        mNewTabAnimationLayout.setTabContentManager(tabContentManager);
    }

    @Override
    protected Layout getLayoutForType(int layoutType) {
        if (layoutType == LayoutType.SIMPLE_ANIMATION) {
            return mNewTabAnimationLayout;
        }
        return super.getLayoutForType(layoutType);
    }

    @Override
    protected void tabClosed(int id, int nextId, boolean incognito, boolean tabRemoved) {
        boolean showOverview = nextId == Tab.INVALID_TAB_ID && isCurrentModelEmpty();
        if (getActiveLayoutType() != LayoutType.HUB && showOverview) {
            // Since there will be no 'next' tab to display, switch to
            // overview mode when the animation is finished.
            if (getActiveLayoutType() == LayoutType.SIMPLE_ANIMATION) {
                if (mHubLayout != null) {
                    TabSwitcherUtils.recordHubShowReason(this, HubShowReason.TAB_CLOSED);
                }
                setNextLayout(getLayoutForType(LayoutType.HUB), true);
            } else {
                super.tabClosed(id, nextId, incognito, tabRemoved);
            }
        }
    }

    @Override
    protected void tabCreating(int sourceId, boolean isIncognito) {
        if (getActiveLayout() != null
                && !getActiveLayout().isStartingToHide()
                && overlaysHandleTabCreating()
                && getActiveLayout().handlesTabCreating()) {
            // If the current layout in the foreground, let it handle the tab creation animation.
            // This check allows us to switch from the HubLayout to the SimpleAnimationLayout
            // smoothly.
            getActiveLayout().onTabCreating(sourceId);
        } else if (animationsEnabled()) {
            if (!isLayoutVisible(LayoutType.HUB)) {
                if (getActiveLayout() != null && getActiveLayout().isStartingToHide()) {
                    setNextLayout(mNewTabAnimationLayout, true);
                    // The method Layout#doneHiding() will automatically show the next layout.
                    getActiveLayout().doneHiding();
                } else {
                    startShowing(mNewTabAnimationLayout, false);
                }
            }
            if (getActiveLayout() != null) {
                getActiveLayout().onTabCreating(sourceId);
            }
        }
    }

    /** @return Whether the {@link SceneOverlay}s handle tab creation. */
    private boolean overlaysHandleTabCreating() {
        Layout layout = getActiveLayout();
        if (layout == null
                || layout.getLayoutTabsToRender() == null
                || layout.getLayoutTabsToRender().length != 1) {
            return false;
        }
        for (int i = 0; i < mSceneOverlays.size(); i++) {
            if (!mSceneOverlays.get(i).isSceneOverlayTreeShowing()) continue;
            if (mSceneOverlays.get(i).handlesTabCreating()) {
                // Prevent animation from happening if the overlay handles creation.
                startHiding();
                doneHiding();
                return true;
            }
        }
        return false;
    }
}
