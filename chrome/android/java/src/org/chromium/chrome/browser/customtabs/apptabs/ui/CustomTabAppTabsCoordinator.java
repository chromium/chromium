// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.apptabs.ui;

import android.app.Activity;
import android.view.ViewGroup;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.CallbackUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.app.tabmodel.CustomTabAppTabModel;
import org.chromium.chrome.browser.app.tabmodel.HeadlessBrowserControlsStateProvider;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab_ui.RecyclerViewPosition;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.tasks.tab_management.TabActionButtonData;
import org.chromium.chrome.browser.tasks.tab_management.TabActionListener;
import org.chromium.chrome.browser.tasks.tab_management.TabComponentId;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorCoordinator;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorCoordinator.TabListEditorController;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorCreationMode;
import org.chromium.chrome.browser.tasks.tab_management.TabListMediator.TabListItemOnClickListenerProvider;
import org.chromium.chrome.browser.tasks.tab_management.TabListMediator.TabListLayoutType;
import org.chromium.chrome.browser.tasks.tab_management.TabProperties.TabActionState;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeControllerFactory;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.edge_to_edge.EdgeToEdgePadAdjuster;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.Collections;
import java.util.List;
import java.util.function.Supplier;

/**
 * Coordinator for the read-only, full-screen Tabbed Custom Tabs switcher.
 *
 * <p>Single use: the host creates one coordinator for each {@link CustomTabAppTabModel} snapshot,
 * shows it once, and destroys it when the switcher closes. The coordinator, its {@link
 * CustomTabAppTabsMediator} and its views share that lifetime. The grid is Chrome's {@link
 * TabListEditorCoordinator} in a flat, full-screen configuration whose cards have no action button.
 */
@NullMarked
public class CustomTabAppTabsCoordinator implements Destroyable {
    private final Activity mActivity;
    private final SnackbarManager mSnackbarManager;
    private final ModalDialogManager mModalDialogManager;
    private final @Nullable MonotonicObservableSupplier<EdgeToEdgeController> mEdgeToEdgeSupplier;
    private final TabContentManager mTabContentManager;
    private final CustomTabAppTabModel mTabModel;
    private final CustomTabAppTabsMediator mMediator;
    private final CustomTabAppTabsViewHolder mViewHolder;

    private @Nullable TabListEditorCoordinator mTabListEditorCoordinator;
    private @Nullable EdgeToEdgePadAdjuster mBottomInsetPadAdjuster;
    private boolean mIsDestroyed;

    /**
     * @param activity The host switcher {@link Activity}.
     * @param snackbarManager The host activity's {@link SnackbarManager}.
     * @param modalDialogManager The host activity's {@link ModalDialogManager}.
     * @param edgeToEdgeSupplier Supplies the host's {@link EdgeToEdgeController} when it draws
     *     edge-to-edge.
     * @param tabContentManager Provides card thumbnails. Not owned.
     * @param tabModel The app tab snapshot to show, oldest tab first. Must not be destroyed. This
     *     coordinator takes ownership and destroys it in {@link #destroy()}.
     * @param delegate Receives the user's choice.
     */
    public CustomTabAppTabsCoordinator(
            Activity activity,
            SnackbarManager snackbarManager,
            ModalDialogManager modalDialogManager,
            @Nullable MonotonicObservableSupplier<EdgeToEdgeController> edgeToEdgeSupplier,
            TabContentManager tabContentManager,
            CustomTabAppTabModel tabModel,
            CustomTabAppTabsMediator.Delegate delegate) {
        ThreadUtils.assertOnUiThread();
        assert !tabModel.isDestroyed() : "Finish the host instead of showing a destroyed model.";
        mActivity = activity;
        mSnackbarManager = snackbarManager;
        mModalDialogManager = modalDialogManager;
        mEdgeToEdgeSupplier = edgeToEdgeSupplier;
        mTabContentManager = tabContentManager;
        mTabModel = tabModel;
        mMediator = new CustomTabAppTabsMediator(tabModel, delegate);
        mViewHolder = new CustomTabAppTabsViewHolder(activity);
    }

    /** Returns the root view to set as the host activity's content view. */
    public ViewGroup getView() {
        return mViewHolder.getRootView();
    }

    /** Shows the tab grid scrolled to the newest tab. Must be called at most once. */
    public void show() {
        ThreadUtils.assertOnUiThread();
        assert !mIsDestroyed && mTabListEditorCoordinator == null
                : "show() must be called once, before destroy().";

        // Live tabs can close after the snapshot is taken, and the snapshot still lists them.
        List<Tab> tabs = TabModelUtils.convertTabListToListOfTabs(mTabModel);
        tabs.removeIf(tab -> tab.isDestroyed());

        TabListEditorCoordinator editor =
                createTabListEditorCoordinator(new TabCardClickHandler(mMediator));
        mTabListEditorCoordinator = editor;
        // The first show() creates the empty state view, so set its strings before that.
        editor.overrideEmptyStateStrings(
                R.string.tabswitcher_no_tabs_empty_state,
                R.string.tabswitcher_no_tabs_open_to_visit_different_pages);

        TabListEditorController controller = editor.getController();
        controller.setNavigationProvider(mMediator::onBackOrCloseRequested);
        RecyclerViewPosition position =
                tabs.isEmpty() ? null : new RecyclerViewPosition(tabs.size() - 1, /* offset= */ 0);
        controller.show(tabs, Collections.emptyList(), position);

        // The first show() builds the toolbar and layout with the multi-select defaults ("Select
        // items" and "Multi-select mode"), so replace them afterwards.
        controller.setToolbarTitle(mActivity.getString(R.string.tab_switcher_button_label));
        editor.overrideContentDescriptions(R.string.accessibility_tab_switcher, R.string.back);

        if (mEdgeToEdgeSupplier != null) {
            // TabListEditorCoordinator only pads the bottom inset for grouped lists. Pad the
            // container so the newest tab, which the grid scrolls to, stays above the navigation
            // bar.
            mBottomInsetPadAdjuster =
                    EdgeToEdgeControllerFactory.createForViewAndObserveSupplier(
                            mViewHolder.getEditorContainer(), mEdgeToEdgeSupplier);
        }
    }

    /**
     * Dismisses the switcher in response to a system Back press from the host activity.
     *
     * @return Whether the press was handled.
     */
    public boolean handleBackPressed() {
        ThreadUtils.assertOnUiThread();
        if (mIsDestroyed) {
            return false;
        }
        mMediator.onBackOrCloseRequested();
        return true;
    }

    @Override
    public void destroy() {
        ThreadUtils.assertOnUiThread();
        if (mIsDestroyed) {
            return;
        }
        mIsDestroyed = true;

        if (mBottomInsetPadAdjuster != null) {
            mBottomInsetPadAdjuster.destroy();
            mBottomInsetPadAdjuster = null;
        }
        if (mTabListEditorCoordinator != null) {
            TabListEditorController controller = mTabListEditorCoordinator.getController();
            // hide() pops the snackbar parent override and detaches the editor layout, which
            // TabListEditorCoordinator#destroy() does not do.
            if (controller.isVisible()) {
                controller.hide();
            }
            mTabListEditorCoordinator.destroy();
            mTabListEditorCoordinator = null;
        }
        // Destroy the model last: until the editor is destroyed, it still observes the model's
        // tabs.
        mTabModel.destroy();
    }

    /** Creates the editor that hosts the grid. Tests override this to inject a mock editor. */
    @VisibleForTesting
    TabListEditorCoordinator createTabListEditorCoordinator(
            TabListItemOnClickListenerProvider clickHandler) {
        // The editor container is both the root and the parent view. While shown, the editor
        // hides the root's other children from accessibility, and the container has none.
        return new TabListEditorCoordinator(
                mActivity,
                /* rootView= */ mViewHolder.getEditorContainer(),
                /* parentView= */ mViewHolder.getEditorContainer(),
                new HeadlessBrowserControlsStateProvider(),
                ObservableSuppliers.createNonNull(mTabModel),
                mTabContentManager,
                CallbackUtils.emptyCallback(),
                TabListLayoutType.FLAT,
                mSnackbarManager,
                /* bottomSheetController= */ null,
                TabActionState.UNSET,
                clickHandler,
                mModalDialogManager,
                /* desktopWindowStateManager= */ null,
                mEdgeToEdgeSupplier,
                TabListEditorCreationMode.FULL_SCREEN,
                /* itemPickerSelectionHandler= */ null,
                /* undoBarExplicitTrigger= */ null,
                TabComponentId.TAB_LIST_EDITOR,
                TabListEditorCoordinator.UNLIMITED_SELECTION,
                /* dataProvider= */ null);
    }

    /**
     * Sends tab card taps to the mediator. Without it, TabListMediator would select the tab with
     * {@code TabModel#setIndex()}, which the read-only {@link CustomTabAppTabModel} does not
     * support. The flat layout has no tab group cards, so the group callbacks are never used.
     */
    private static class TabCardClickHandler implements TabListItemOnClickListenerProvider {
        private final CustomTabAppTabsMediator mMediator;

        TabCardClickHandler(CustomTabAppTabsMediator mediator) {
            mMediator = mediator;
        }

        @Override
        public void onTabSelecting(int tabId) {
            mMediator.onTabCardClicked(tabId);
        }

        @Override
        public @Nullable TabActionListener onTabGroupClicked(TabGroupId tabGroupId) {
            return null;
        }

        @Override
        public @Nullable TabActionListener onTabGroupClicked(String syncId) {
            return null;
        }

        @Override
        public @Nullable Boolean isTabGroupSelected(Tab tab, PropertyModel model) {
            return null;
        }

        @Override
        public @Nullable TabActionButtonData getTabGroupActionButtonData(
                Tab tab,
                PropertyModel model,
                Supplier<TabActionListener> defaultOverflowListenerSupplier) {
            return null;
        }
    }
}
