// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.tabmodel.TabGroupUtils.areAnyTabsPartOfSharedGroup;

import android.app.Activity;
import android.graphics.drawable.Drawable;

import androidx.annotation.VisibleForTesting;
import androidx.appcompat.content.res.AppCompatResources;

import org.chromium.base.Token;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tabmodel.TabGroupMergeNotificationType;
import org.chromium.chrome.browser.tabmodel.TabGroupObserver;
import org.chromium.chrome.browser.tabmodel.TabGroupUtils;
import org.chromium.chrome.browser.tabmodel.TabGroupUtils.TabGroupCreationCallback;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelObserver;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.tasks.tab_management.TabListMediator.TabListLayoutType;
import org.chromium.chrome.tab_ui.R;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.util.motion.MotionEventInfo;
import org.chromium.components.browser_ui.widget.selectable_list.SelectionDelegate;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_group_sync.TabGroupUiActionHandler;
import org.chromium.components.tab_groups.TabGroupId;

import java.util.ArrayList;
import java.util.List;
import java.util.function.Supplier;

/** Action to add one or more tabs to a tab group for the {@link TabListEditorMenu}. */
@NullMarked
public class TabListEditorAddToGroupAction extends TabListEditorAction {
    private final Activity mActivity;
    private final TabGroupCreationDialogManager mTabGroupCreationDialogManager;
    private final TabGroupListBottomSheetCoordinatorFactory mFactory;
    private final Supplier<@Nullable TabGroupUiActionHandler> mTabGroupUiActionHandlerSupplier;
    private final TabGroupObserver mFilterObserver =
            new TabGroupObserver() {
                @Override
                public void willCloseTabGroup(TabGroupId tabGroupId, boolean isHiding) {
                    updateText();
                }

                @Override
                public void onTabGroupCreated(TabGroupId tabGroupId) {
                    updateText();
                }
            };

    private final TabModelObserver mTabModelObserver =
            new TabModelObserver() {
                @Override
                public void tabClosureUndone(Tab tab) {
                    if (tab.getTabGroupId() != null) {
                        updateText();
                    }
                }
            };

    private @Nullable TabGroupListBottomSheetCoordinator mTabGroupListBottomSheetCoordinator;

    /**
     * Create an action for adding one or more tabs to a tab group.
     *
     * @param activity The current activity.
     * @param tabGroupCreationDialogManager The manager for showing a dialog on group creation.
     * @param showMode Whether to show an action view.
     * @param buttonType The type of the action view.
     * @param iconPosition The position of the icon in the action view.
     * @param uiActionHandlerSupplier Supplier for the tab group UI action handler.
     */
    public static TabListEditorAction createAction(
            Activity activity,
            TabGroupCreationDialogManager tabGroupCreationDialogManager,
            @ShowMode int showMode,
            @ButtonType int buttonType,
            @IconPosition int iconPosition,
            Supplier<@Nullable TabGroupUiActionHandler> uiActionHandlerSupplier) {
        Drawable drawable = AppCompatResources.getDrawable(activity, R.drawable.ic_widgets);
        return new TabListEditorAddToGroupAction(
                activity,
                tabGroupCreationDialogManager,
                showMode,
                buttonType,
                iconPosition,
                drawable,
                TabGroupListBottomSheetCoordinator::new,
                uiActionHandlerSupplier);
    }

    @VisibleForTesting
    /* package */ TabListEditorAddToGroupAction(
            Activity activity,
            TabGroupCreationDialogManager tabGroupCreationDialogManager,
            @ShowMode int showMode,
            @ButtonType int buttonType,
            @IconPosition int iconPosition,
            Drawable drawable,
            TabGroupListBottomSheetCoordinatorFactory factory,
            Supplier<@Nullable TabGroupUiActionHandler> uiActionHandlerSupplier) {
        super(
                R.id.tab_list_editor_add_tab_to_group_menu_item,
                showMode,
                buttonType,
                iconPosition,
                R.plurals.add_tab_to_group_menu_item,
                R.plurals.accessibility_add_tab_to_group_menu_item,
                drawable);
        mActivity = activity;
        mTabGroupCreationDialogManager = tabGroupCreationDialogManager;
        mFactory = factory;
        mTabGroupUiActionHandlerSupplier = uiActionHandlerSupplier;
        setDestroyable(this::destroy);
    }

    @Override
    public void onSelectionStateChange(List<TabListEditorItemSelectionId> itemIds) {
        TabModel tabModel = getTabModel();
        List<Integer> tabIds = new ArrayList<>();
        for (TabListEditorItemSelectionId itemId : itemIds) {
            assert !itemId.isTabGroupSyncId();
            if (itemId.isTabId()) {
                tabIds.add(itemId.getTabId());
            }
        }
        List<Tab> tabs = TabModelUtils.getTabsById(tabIds, tabModel, false);
        int numTabs = getSelectedTabCount(itemIds);

        setEnabledAndItemCount(
                !areAnyTabsPartOfSharedGroup(tabModel, tabs, null) && !itemIds.isEmpty(), numTabs);
        updateText(tabs);
    }

    @Override
    public boolean performAction(
            List<Tab> tabs,
            List<String> tabGroupSyncIds,
            @Nullable MotionEventInfo triggeringMotion) {
        assert !tabs.isEmpty() : "Add tab to group action should not be enabled for no tabs.";
        BottomSheetController controller = getActionDelegate().getBottomSheetController();
        assumeNonNull(controller);
        TabModel tabModel = getTabModel();

        Tab destinationTab = tabs.get(0);
        if (hasTabGroups(tabs)) {
            showBottomSheet(tabs, tabModel, destinationTab.getProfile(), controller);
            RecordUserAction.record("TabGroupParity.TabListEditorMenuActions.GroupsExist");
        } else {
            createNewTabGroup(tabs, tabModel, destinationTab);
            RecordUserAction.record("TabGroupParity.TabListEditorMenuActions.NoGroupsExist");
        }

        return true;
    }

    @Override
    public boolean shouldHideEditorAfterAction() {
        return true;
    }

    @Override
    void configure(
            Supplier<@Nullable TabModel> currentTabModelSupplier,
            SelectionDelegate<TabListEditorItemSelectionId> selectionDelegate,
            ActionDelegate actionDelegate,
            @TabListLayoutType int layoutType) {
        super.configure(currentTabModelSupplier, selectionDelegate, actionDelegate, layoutType);
        TabModel tabModel = getTabModel();
        assumeNonNull(tabModel);
        tabModel.addTabGroupObserver(mFilterObserver);
        tabModel.addObserver(mTabModelObserver);
        updateText();
    }

    private void showBottomSheet(
            List<Tab> tabs, TabModel tabModel, Profile profile, BottomSheetController controller) {
        assert !tabs.isEmpty();
        TabGroupCreationCallback groupCreationCallback =
                tabGroupId ->
                        mTabGroupCreationDialogManager.showDialog(tabGroupId.getToken(), tabModel);

        mTabGroupListBottomSheetCoordinator =
                mFactory.create(
                        mActivity,
                        profile,
                        groupCreationCallback,
                        /* tabMovedCallback= */ null,
                        tabModel,
                        controller,
                        /* supportsShowNewGroup= */ true,
                        /* destroyOnHide= */ true,
                        tabs.get(0).getWindowAndroid(),
                        mTabGroupUiActionHandlerSupplier.get());
        mTabGroupListBottomSheetCoordinator.showBottomSheet(tabs);
    }

    private void createNewTabGroup(List<Tab> tabs, TabModel tabModel, Tab destinationTab) {
        if (tabs.size() == 1) {
            tabModel.createSingleTabGroup(destinationTab);
        } else {
            tabModel.mergeListOfTabsToGroup(
                    tabs,
                    destinationTab,
                    /* notify= */ TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
        }
        mTabGroupCreationDialogManager.showDialog(
                assumeNonNull(TabGroupId.toOptionalToken(destinationTab.getTabGroupId())),
                tabModel);
    }

    private void destroy() {
        TabModel tabModel = getTabModel();
        tabModel.removeTabGroupObserver(mFilterObserver);
        tabModel.removeObserver(mTabModelObserver);
    }

    private boolean hasTabGroups(List<Tab> tabs) {
        TabModel tabModel = getTabModel();
        Profile profile = tabModel.getProfile();
        TabGroupSyncService syncService =
                profile != null && !profile.isOffTheRecord()
                        ? TabGroupSyncServiceFactory.getForProfile(profile)
                        : null;
        GroupWindowChecker checker = new GroupWindowChecker(mActivity, syncService, tabModel);
        Token commonGroupId =
                TabGroupId.toOptionalToken(TabGroupUtils.findSingleTabGroupIfPresent(tabs));
        return checker.hasOtherGroups(commonGroupId);
    }

    private void updateText() {
        updateText(getTabsOrTabsAndRelatedTabsFromSelection());
    }

    private void updateText(List<Tab> tabs) {
        if (hasTabGroups(tabs)) {
            setActionText(
                    R.plurals.add_tab_to_group_menu_item,
                    R.plurals.accessibility_add_tab_to_group_menu_item);
        } else {
            setActionText(
                    R.plurals.add_tab_to_new_group_menu_item,
                    R.plurals.accessibility_add_tab_to_new_group_menu_item);
        }
    }
}
