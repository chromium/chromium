// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.tasks.tab_management.TabListEditorActionProperties.DESTROYABLE;

import android.content.Context;
import android.content.res.ColorStateList;
import android.view.View;

import androidx.annotation.ColorInt;
import androidx.annotation.Px;

import org.chromium.base.Callback;
import org.chromium.base.ValueChangedCallback;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabLaunchTypeUtils;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab_ui.RecyclerViewPosition;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelObserver;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorCoordinator.ItemPickerSelectionHandler;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorCoordinator.LifecycleObserver;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorCoordinator.NavigationProvider;
import org.chromium.chrome.browser.tasks.tab_management.TabListMediator.TabListLayoutType;
import org.chromium.chrome.browser.tasks.tab_management.TabProperties.TabActionState;
import org.chromium.chrome.browser.tasks.tab_management.TabUiMetricsHelper.TabListEditorExitMetricGroups;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager.ParentOverrideSlot;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.desktop_windowing.AppHeaderState;
import org.chromium.components.browser_ui.desktop_windowing.DesktopWindowStateManager;
import org.chromium.components.browser_ui.desktop_windowing.DesktopWindowStateManager.AppHeaderObserver;
import org.chromium.components.browser_ui.widget.selectable_list.SelectionDelegate;
import org.chromium.components.browser_ui.widget.selectable_list.SelectionDelegate.SelectionObserver;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.edge_to_edge.EdgeToEdgePadAdjuster;
import org.chromium.ui.modelutil.ListModelChangeProcessor;
import org.chromium.ui.modelutil.MVCListAdapter;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyListModel;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyObservable;

import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

/**
 * This class is the mediator that contains all business logic for TabListEditor component. It is
 * also responsible for resetting the selectable tab grid based on visibility property.
 */
@NullMarked
class TabListEditorMediator
        implements TabListEditorCoordinator.TabListEditorController,
                TabListEditorAction.ActionDelegate,
                AppHeaderObserver {
    private final Context mContext;
    private final NullableObservableSupplier<TabModel> mCurrentTabModelSupplier;
    private final Callback<@Nullable TabModel> mOnTabModelChanged =
            new ValueChangedCallback<>(this::onTabModelChanged);
    private final PropertyModel mModel;
    private final SelectionDelegate<TabListEditorItemSelectionId> mSelectionDelegate;
    private final @TabListLayoutType int mLayoutType;
    private final TabModelObserver mTabModelObserver;
    private final SettableNonNullObservableSupplier<Boolean> mBackPressChangedSupplier =
            ObservableSuppliers.createNonNull(false);

    private final ArrayList<Tab> mVisibleTabs = new ArrayList<>();
    private final ArrayList<String> mVisibleTabGroups = new ArrayList<>();
    private final TabListEditorLayout mTabListEditorLayout;
    private final @Nullable DesktopWindowStateManager mDesktopWindowStateManager;
    private final @Nullable MonotonicObservableSupplier<EdgeToEdgeController> mEdgeToEdgeSupplier;
    private final Callback<EdgeToEdgeController> mEdgeToEdgeControllerCallback =
            this::onEdgeToEdgeControllerChanged;
    private final EdgeToEdgePadAdjuster mEdgeToEdgePadAdjuster =
            new EdgeToEdgePadAdjuster() {
                @Override
                public void overrideBottomInset(@Px int inset) {}

                @Override
                public void overrideTopInset(@Px int inset) {
                    if (mEdgeToEdgeTopInset == inset) return;
                    mEdgeToEdgeTopInset = inset;
                    updateTopMargin();
                }

                @Override
                public void destroy() {}
            };
    private final @TabListEditorCreationMode int mCreationMode;
    private final SelectionObserver<TabListEditorItemSelectionId> mSelectionObserver;
    private final @Nullable ItemPickerSelectionHandler mSelectionHandler;

    private TabListCoordinator mTabListCoordinator;
    private TabListEditorCoordinator.ResetHandler mResetHandler;
    private @Nullable PropertyListModel<PropertyModel, PropertyKey> mActionListModel;
    private final SnackbarManager mSnackbarManager;
    private final @Nullable BottomSheetController mBottomSheetController;
    private TabListEditorToolbar mTabListEditorToolbar;
    private @Nullable NavigationProvider mNavigationProvider;
    private @TabActionState int mTabActionState;
    private @Nullable LifecycleObserver mLifecycleObserver;
    private @Nullable EdgeToEdgeController mEdgeToEdgeController;
    private boolean mHasSnackbarOverride;
    private int mAppHeaderHeight;
    private @Px int mEdgeToEdgeTopInset;

    private final View.OnClickListener mNavigationClickListener =
            _ -> {
                assumeNonNull(mNavigationProvider);
                mNavigationProvider.goBack();
            };

    private final View.OnClickListener mDoneButtonClickHandler =
            new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    assumeNonNull(mSelectionHandler);

                    List<TabListEditorItemSelectionId> selectedItems =
                            new ArrayList<>(mSelectionDelegate.getSelectedItems());
                    mSelectionHandler.finishSelection(selectedItems);
                }
            };

    private final Callback<Boolean> mEnableDoneButtonObserver;

    TabListEditorMediator(
            Context context,
            NullableObservableSupplier<TabModel> currentTabModelSupplier,
            PropertyModel model,
            SelectionDelegate<TabListEditorItemSelectionId> selectionDelegate,
            @TabListLayoutType int layoutType,
            SnackbarManager snackbarManager,
            @Nullable BottomSheetController bottomSheetController,
            TabListEditorLayout tabListEditorLayout,
            @TabActionState int initialTabActionState,
            @Nullable DesktopWindowStateManager desktopWindowStateManager,
            @Nullable MonotonicObservableSupplier<EdgeToEdgeController> edgeToEdgeSupplier,
            @TabListEditorCreationMode int creationMode,
            @Nullable ItemPickerSelectionHandler itemPickerSelectionHandler) {
        mContext = context;
        mCurrentTabModelSupplier = currentTabModelSupplier;
        mModel = model;
        mSelectionDelegate = selectionDelegate;
        mLayoutType = layoutType;
        mSnackbarManager = snackbarManager;
        mBottomSheetController = bottomSheetController;
        mTabListEditorLayout = tabListEditorLayout;
        mTabActionState = initialTabActionState;
        mDesktopWindowStateManager = desktopWindowStateManager;
        mEdgeToEdgeSupplier = edgeToEdgeSupplier;
        mCreationMode = creationMode;
        mSelectionHandler = itemPickerSelectionHandler;
        mEnableDoneButtonObserver =
                (isEnabled) ->
                        mModel.set(TabListEditorProperties.IS_DONE_BUTTON_ENABLED, isEnabled);

        if (mCreationMode == TabListEditorCreationMode.ITEM_PICKER) {
            assert mSelectionHandler != null
                    : "ItemPickerSelectionHandler must be set for ITEM_PICKER mode.";
            mSelectionHandler
                    .getEnableDoneButtonSupplier()
                    .addSyncObserverAndCallIfNonNull(mEnableDoneButtonObserver);
        } else {
            assert mSelectionHandler == null
                    : "ItemPickerSelectionHandler must not be set for non-ITEM_PICKER mode.";
        }

        mTabModelObserver =
                new TabModelObserver() {
                    @Override
                    public void didAddTab(
                            Tab tab,
                            @TabLaunchType int type,
                            @TabCreationState int creationState,
                            boolean markedForSelection) {
                        TabModel tabModel = mCurrentTabModelSupplier.get();
                        if (tabModel == null || !tabModel.isTabStateInitialized()) return;
                        if (TabLaunchTypeUtils.shouldNavigateBackFromTabListEditor(type)) {
                            assumeNonNull(mNavigationProvider);
                            mNavigationProvider.goBack();
                        }
                    }

                    @Override
                    public void willCloseTabs(
                            List<Tab> tabs, boolean isAllTabs, boolean allowUndo) {
                        if (mTabActionState != TabProperties.TabActionState.CLOSABLE) {
                            assumeNonNull(mNavigationProvider);
                            mNavigationProvider.goBack();
                        }
                    }

                    @Override
                    public void didSelectTab(Tab tab, @TabSelectionType int type, int lastId) {
                        if (mTabActionState == TabProperties.TabActionState.CLOSABLE
                                && type == TabSelectionType.FROM_USER) {
                            assumeNonNull(mNavigationProvider);
                            mNavigationProvider.goBack();
                        }
                    }
                };

        mSelectionObserver =
                (List<TabListEditorItemSelectionId> selectedItems) -> {
                    // Synchronizes the visual properties of each tab model with the current
                    // state of the selection delegate to update checkmarks.
                    updateModelsFromSelection(selectedItems);
                    updateItemPickerSelectionHandler();
                };
        mSelectionDelegate.addObserver(mSelectionObserver);

        mCurrentTabModelSupplier.addSyncObserverAndCallIfNonNull(mOnTabModelChanged);

        mBackPressChangedSupplier.set(isEditorVisible());
        mModel.addObserver(
                (PropertyObservable<PropertyKey> _, PropertyKey key) -> {
                    if (key == TabListEditorProperties.IS_VISIBLE) {
                        mBackPressChangedSupplier.set(isEditorVisible());
                    }
                });
        if (mDesktopWindowStateManager != null) {
            mDesktopWindowStateManager.addObserver(this);
            if (mDesktopWindowStateManager.getAppHeaderState() != null) {
                onAppHeaderStateChanged(mDesktopWindowStateManager.getAppHeaderState());
            }
        }
        if (mEdgeToEdgeSupplier != null) {
            mEdgeToEdgeSupplier.addSyncObserverAndCallIfNonNull(mEdgeToEdgeControllerCallback);
        }
    }

    private boolean isEditorVisible() {
        if (mTabListCoordinator == null) return false;
        return mModel.get(TabListEditorProperties.IS_VISIBLE);
    }

    private void updateItemPickerSelectionHandler() {
        if (mSelectionHandler != null) {
            mSelectionHandler.onSelectionStateChange(mSelectionDelegate.getSelectedItems());
        }
    }

    private void updateModelsFromSelection(List<TabListEditorItemSelectionId> selectedItems) {
        // If the creation mode is not ITEM_PICKER, the deselection logic is not applied for
        // performance optimization.
        if (mCreationMode != TabListEditorCreationMode.ITEM_PICKER) return;

        TabListModel listModel = mTabListCoordinator.getTabListModel();
        if (listModel == null) return;

        Set<TabListEditorItemSelectionId> selectedSet = new HashSet<>(selectedItems);
        for (MVCListAdapter.ListItem item : listModel) {
            PropertyModel model = item.model;
            // This check ensures that we are filtering out tab groups and messages.
            if (model.containsKey(TabProperties.TAB_ID)) {
                int tabId = model.get(TabProperties.TAB_ID);
                // Because the check above ensures that the model contains a TAB_ID, and
                // TabListModel maintains a strict 1:1 mapping of TabModel to tab-type items, these
                // IDs are guaranteed to not be INVALID_TAB_ID.
                var itemId = TabListEditorItemSelectionId.createTabId(tabId);
                model.set(TabProperties.IS_SELECTED, selectedSet.contains(itemId));
            }
        }
    }

    private void updateColors(boolean isIncognito) {
        @ColorInt
        int primaryColor =
                TabUiThemeProvider.getTabGroupDialogBackgroundColor(
                        mContext, isIncognito, mCreationMode);
        @ColorInt
        int toolbarBackgroundColor =
                TabUiThemeProvider.getTabSelectionToolbarBackground(
                        mContext, isIncognito, mCreationMode);
        ColorStateList toolbarTintColorList =
                TabUiThemeProvider.getTabSelectionToolbarIconTintList(mContext, isIncognito);

        mModel.set(TabListEditorProperties.PRIMARY_COLOR, primaryColor);
        mModel.set(TabListEditorProperties.TOOLBAR_BACKGROUND_COLOR, toolbarBackgroundColor);
        mModel.set(TabListEditorProperties.TOOLBAR_TEXT_TINT, toolbarTintColorList);
        mModel.set(TabListEditorProperties.TOOLBAR_BUTTON_TINT, toolbarTintColorList);
        mModel.set(TabListEditorProperties.IS_INCOGNITO, isIncognito);

        if (mActionListModel == null) return;

        for (PropertyModel model : mActionListModel) {
            model.set(TabListEditorActionProperties.TEXT_TINT, toolbarTintColorList);
            model.set(TabListEditorActionProperties.ICON_TINT, toolbarTintColorList);
        }
    }

    @Initializer
    public void initializeWithTabListCoordinator(
            TabListCoordinator tabListCoordinator,
            TabListEditorCoordinator.ResetHandler resetHandler) {
        mTabListCoordinator = tabListCoordinator;
        mTabListEditorToolbar = mTabListEditorLayout.getToolbar();
        mResetHandler = resetHandler;

        mModel.set(TabListEditorProperties.CREATION_MODE, mCreationMode);

        mModel.set(TabListEditorProperties.TOOLBAR_NAVIGATION_LISTENER, mNavigationClickListener);
        mModel.set(TabListEditorProperties.DONE_BUTTON_CLICK_HANDLER, mDoneButtonClickHandler);
        updateColors(assumeNonNull(mCurrentTabModelSupplier.get()).isIncognito());
    }

    /** {@link TabListEditorCoordinator.TabListEditorController} implementation. */
    @Override
    public void show(
            List<Tab> tabs,
            List<String> tabGroupSyncIds,
            @Nullable RecyclerViewPosition recyclerViewPosition) {
        assert mNavigationProvider != null : "NavigationProvider must be set before calling #show";
        // Reparent the snackbarManager to use the selection editor layout to avoid layering issues.
        if (!mHasSnackbarOverride) {
            mHasSnackbarOverride = true;
            mSnackbarManager.pushParentViewOverride(
                    ParentOverrideSlot.TAB_LIST_EDITOR,
                    mTabListEditorLayout,
                    /* additionalBottomMarginPxSupplier= */ null);
        }
        // Records to a histogram the time since an instance of TabListEditor was last opened
        // within an activity lifespan.
        TabUiMetricsHelper.recordEditorTimeSinceLastShownHistogram();
        mTabListCoordinator.prepareTabListView();
        mTabListCoordinator.attachEmptyView();
        mVisibleTabs.clear();
        mVisibleTabs.addAll(tabs);
        mVisibleTabGroups.clear();
        mVisibleTabGroups.addAll(tabGroupSyncIds);
        mSelectionDelegate.clearSelection();

        mResetHandler.resetWithListOfTabs(
                tabs, tabGroupSyncIds, recyclerViewPosition, /* quickMode= */ false);
        mTabListEditorLayout.hideLoadingUi();

        mModel.set(TabListEditorProperties.IS_VISIBLE, true);
        mModel.set(
                TabListEditorProperties.DONE_BUTTON_VISIBILITY,
                mCreationMode == TabListEditorCreationMode.ITEM_PICKER);

        updateColors(assumeNonNull(mCurrentTabModelSupplier.get()).isIncognito());
    }

    @Override
    public void configureToolbarWithMenuItems(List<TabListEditorAction> actions) {
        // Deferred initialization.
        if (mActionListModel == null) {
            mActionListModel = new PropertyListModel<>();
            TabListEditorMenu menu =
                    new TabListEditorMenu(mContext, mTabListEditorToolbar.getActionViewLayout());
            mSelectionDelegate.addObserver(menu);
            ListModelChangeProcessor<
                            PropertyListModel<PropertyModel, PropertyKey>,
                            TabListEditorMenu,
                            PropertyKey>
                    actionChangeProcessor =
                            new ListModelChangeProcessor<>(
                                    mActionListModel, menu, new TabListEditorMenuAdapter());
            mActionListModel.addObserver(actionChangeProcessor);
        }

        runListDestroyables();
        mActionListModel.clear();
        for (TabListEditorAction action : actions) {
            action.configure(mCurrentTabModelSupplier, mSelectionDelegate, this, mLayoutType);
            mActionListModel.add(action.getPropertyModel());
        }

        updateColors(assumeNonNull(mCurrentTabModelSupplier.get()).isIncognito());
    }

    @Override
    public boolean handleBackPressed() {
        if (!isEditorVisible()) return false;
        assumeNonNull(mNavigationProvider);
        mNavigationProvider.goBack();
        return true;
    }

    @Override
    public @BackPressResult int handleBackPress() {
        int result = isEditorVisible() ? BackPressResult.SUCCESS : BackPressResult.FAILURE;
        assumeNonNull(mNavigationProvider);
        mNavigationProvider.goBack();
        return result;
    }

    @Override
    public void syncRecyclerViewPosition() {
        mResetHandler.syncRecyclerViewPosition();
    }

    @Override
    public NonNullObservableSupplier<Boolean> getHandleBackPressChangedSupplier() {
        return mBackPressChangedSupplier;
    }

    @Override
    public void hide() {
        hideInternal(/* hiddenByAction= */ false);
    }

    @Override
    public void hideByAction() {
        hideInternal(/* hiddenByAction= */ true);
    }

    private void hideInternal(boolean hiddenByAction) {
        if (!isEditorVisible()) return;
        if (mLifecycleObserver != null) mLifecycleObserver.willHide();
        if (mHasSnackbarOverride) {
            mSnackbarManager.popParentViewOverride(ParentOverrideSlot.TAB_LIST_EDITOR);
            mHasSnackbarOverride = false;
        }
        TabUiMetricsHelper.recordSelectionEditorExitMetrics(
                TabListEditorExitMetricGroups.CLOSED, mContext);

        // When hiding by action it is expected that syncRecyclerViewPosition() is called before the
        // action occurs. This is because an action may remove tabs so sync position must happen
        // first so the recyclerViewStat is valid due to the same number of items.
        if (!hiddenByAction) {
            syncRecyclerViewPosition();
        }
        mTabListCoordinator.cleanupTabListView();
        mVisibleTabs.clear();
        mVisibleTabs.trimToSize();
        mVisibleTabGroups.clear();
        mVisibleTabGroups.trimToSize();

        if (mCreationMode != TabListEditorCreationMode.ITEM_PICKER) {
            mResetHandler.resetWithListOfTabs(
                    /* tabs= */ null,
                    /* tabGroupSyncIds= */ null,
                    /* recyclerViewPosition= */ null,
                    /* quickMode= */ false);
            mModel.set(TabListEditorProperties.IS_VISIBLE, false);
            mResetHandler.postHiding();
        }
        if (mLifecycleObserver != null) mLifecycleObserver.didHide();
    }

    @Override
    public boolean isVisible() {
        return isEditorVisible();
    }

    @Override
    public boolean needsCleanUp() {
        return false;
    }

    @Override
    public void setToolbarTitle(String title) {
        mModel.set(TabListEditorProperties.TOOLBAR_TITLE, title);
    }

    @Override
    public void setNavigationProvider(NavigationProvider navigationProvider) {
        mNavigationProvider = navigationProvider;
    }

    @Override
    public void setTabActionState(@TabActionState int tabActionState) {
        mTabActionState = tabActionState;
        mTabListCoordinator.setTabActionState(tabActionState);
    }

    @Override
    public void setLifecycleObserver(@Nullable LifecycleObserver lifecycleObserver) {
        mLifecycleObserver = lifecycleObserver;
    }

    @Override
    public void selectAll() {
        Set<TabListEditorItemSelectionId> selectedItemIds = mSelectionDelegate.getSelectedItems();
        // Group cards in GROUPED layout are keyed by TabGroupId, while FLAT lists show tabs by
        // tab ID.
        for (Tab tab : mVisibleTabs) {
            TabGroupId tabGroupId =
                    mLayoutType == TabListLayoutType.GROUPED ? tab.getTabGroupId() : null;
            selectedItemIds.add(
                    tabGroupId != null
                            ? TabListEditorItemSelectionId.createTabGroupId(tabGroupId)
                            : TabListEditorItemSelectionId.createTabId(tab.getId()));
        }
        selectTabs(selectedItemIds);
    }

    @Override
    public void deselectAll() {
        Set<TabListEditorItemSelectionId> selectedItemIds = mSelectionDelegate.getSelectedItems();
        selectedItemIds.clear();
        mSelectionDelegate.setSelectedItems(selectedItemIds);
        mResetHandler.resetWithListOfTabs(
                mVisibleTabs,
                mVisibleTabGroups.isEmpty() ? null : mVisibleTabGroups,
                /* recyclerViewPosition= */ null,
                /* quickMode= */ true);
    }

    @Override
    public boolean areAllTabsSelected() {
        Set<TabListEditorItemSelectionId> selectedItemIds = mSelectionDelegate.getSelectedItems();
        return selectedItemIds.size() == mVisibleTabs.size();
    }

    @Override
    public SnackbarManager getSnackbarManager() {
        return mSnackbarManager;
    }

    @Override
    public @Nullable BottomSheetController getBottomSheetController() {
        return mBottomSheetController;
    }

    /** AppHeaderObserver implementation */
    @Override
    public void onAppHeaderStateChanged(AppHeaderState newState) {
        mAppHeaderHeight = newState.getAppHeaderHeight();
        updateTopMargin();
    }

    private void onEdgeToEdgeControllerChanged(EdgeToEdgeController edgeToEdgeController) {
        if (mEdgeToEdgeController != null) {
            mEdgeToEdgeController.unregisterAdjuster(mEdgeToEdgePadAdjuster);
        }
        mEdgeToEdgeController = edgeToEdgeController;
        if (mEdgeToEdgeController != null) {
            mEdgeToEdgeController.registerAdjuster(mEdgeToEdgePadAdjuster);
        }
    }

    private void updateTopMargin() {
        mModel.set(TabListEditorProperties.TOP_MARGIN, mAppHeaderHeight + mEdgeToEdgeTopInset);
    }

    @Override
    public void selectTabs(Set<TabListEditorItemSelectionId> itemIds) {
        // Protects selection delegate from immutable sets.
        Set<TabListEditorItemSelectionId> itemIdsModifiable = new HashSet<>(itemIds);
        mSelectionDelegate.setSelectedItems(itemIdsModifiable);
        mResetHandler.resetWithListOfTabs(
                mVisibleTabs,
                mVisibleTabGroups.isEmpty() ? null : mVisibleTabGroups,
                /* recyclerViewPosition= */ null,
                /* quickMode= */ true);
    }

    @Override
    public void setThumbnailSpinnerVisibility(Tab tab, boolean isVisible) {
        mTabListCoordinator.setThumbnailSpinnerVisibility(tab, isVisible);
    }

    /** Destroy any members that needs clean up. */
    public void destroy() {
        runListDestroyables();

        removeTabModelObserver(assumeNonNull(mCurrentTabModelSupplier.get()));
        mCurrentTabModelSupplier.removeObserver(mOnTabModelChanged);

        mSelectionDelegate.removeObserver(mSelectionObserver);

        if (mDesktopWindowStateManager != null) {
            mDesktopWindowStateManager.removeObserver(this);
        }
        if (mEdgeToEdgeSupplier != null) {
            mEdgeToEdgeSupplier.removeObserver(mEdgeToEdgeControllerCallback);
        }
        if (mEdgeToEdgeController != null) {
            mEdgeToEdgeController.unregisterAdjuster(mEdgeToEdgePadAdjuster);
            mEdgeToEdgeController = null;
        }
        if (mSelectionHandler != null) {
            mSelectionHandler
                    .getEnableDoneButtonSupplier()
                    .removeObserver(mEnableDoneButtonObserver);
        }
    }

    private void runListDestroyables() {
        if (mActionListModel == null) return;
        for (PropertyModel model : mActionListModel) {
            @Nullable Destroyable destroyable = model.get(DESTROYABLE);
            if (destroyable != null) {
                destroyable.destroy();
            }
        }
    }

    private void onTabModelChanged(@Nullable TabModel newTabModel, @Nullable TabModel oldTabModel) {
        removeTabModelObserver(oldTabModel);

        if (newTabModel != null) {
            // Incognito in both light/dark theme is the same as non-incognito mode in dark theme.
            // Non-incognito mode and incognito in both light/dark themes in dark theme all look
            // dark.
            updateColors(newTabModel.isIncognito());
            newTabModel.addObserver(mTabModelObserver);
        }
    }

    private void removeTabModelObserver(@Nullable TabModel tabModel) {
        if (tabModel != null) {
            tabModel.removeObserver(mTabModelObserver);
        }
    }
}
