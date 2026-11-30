// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;

import androidx.annotation.IntDef;
import androidx.annotation.StringRes;

import org.chromium.base.Token;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.IntentHandler.BringToFrontSource;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.NewWindowAppSource;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestratorFactory;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabGroupMergeNotificationType;
import org.chromium.chrome.browser.tabmodel.TabGroupMetadata;
import org.chromium.chrome.browser.tabmodel.TabGroupMetadataExtractor;
import org.chromium.chrome.browser.tabmodel.TabGroupUtils;
import org.chromium.chrome.browser.tabmodel.TabGroupUtils.TabMovedCallback;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelType;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.browser.tabwindow.WindowId;
import org.chromium.chrome.tab_ui.R;
import org.chromium.components.tab_group_sync.ClosingSource;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.OpeningSource;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.SavedTabGroupTab;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_group_sync.TabGroupUiActionHandler;
import org.chromium.components.tab_groups.TabGroupId;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Objects;

/** Helper methods for Tab Group UI components and string resources. */
@NullMarked
public class TabGroupUiUtils {
    /** Result of attempting to open a saved tab group via {@link #openTabGroup}. */
    @IntDef({
        OpenTabGroupResult.NONE,
        OpenTabGroupResult.CURRENT_WINDOW,
        OpenTabGroupResult.ANOTHER_WINDOW
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface OpenTabGroupResult {
        /**
         * The group could not be opened, or could not be brought to the foreground in another
         * window.
         */
        int NONE = 0;

        /** The group was restored or opened in the current window's {@link TabModel}. */
        int CURRENT_WINDOW = 1;

        /**
         * The group was already open in another window and that window was brought to the front.
         */
        int ANOTHER_WINDOW = 2;
    }

    /** Returns whether cross-window tab group operations are enabled. */
    public static boolean isCrossWindowTabGroupOperationsEnabled() {
        return ChromeFeatureList.sCrossWindowTabGroupOperations.isEnabled();
    }

    /** Returns whether remote group operations are enabled. */
    public static boolean isRemoteGroupOperationsEnabled() {
        return isCrossWindowTabGroupOperationsEnabled()
                && ChromeFeatureList.sCrossWindowTabGroupOperationsRemoteGroupOperations.getValue();
    }

    /**
     * Returns the string resource ID for the 'add to group' menu item ("Add tab to group" vs "Add
     * tab to new group" vs "Move tab to group").
     *
     * @param currentTabGroupId The tab group ID of the current tab if already in a group, or null.
     * @param hasTabGroups Whether any tab groups exist.
     */
    public static @StringRes int getAddToGroupMenuItemString(
            @Nullable Token currentTabGroupId, boolean hasTabGroups) {
        if (currentTabGroupId != null) {
            return R.string.menu_move_tab_to_group;
        }
        return hasTabGroups ? R.string.menu_add_tab_to_group : R.string.menu_add_tab_to_new_group;
    }

    /**
     * Returns the string title for adding/moving tab(s) to a tab group.
     *
     * @param context The current context.
     * @param currentGroupId The group ID of the current tab group, or null if outside a group.
     * @param hasOtherGroups Whether any tab groups other than {@code currentGroupId} exist.
     * @param tabCount The number of tabs to add or move.
     * @return The string title for the menu item.
     */
    public static String getAddToGroupMenuItemTitle(
            Context context, @Nullable Token currentGroupId, boolean hasOtherGroups, int tabCount) {
        if (!hasOtherGroups) {
            return context.getResources()
                    .getQuantityString(R.plurals.add_tab_to_new_group_menu_item, tabCount);
        }
        if (currentGroupId != null) {
            return context.getString(R.string.menu_move_tab_to_group);
        }
        return context.getResources()
                .getQuantityString(R.plurals.add_tab_to_group_menu_item, tabCount);
    }

    /**
     * Resolves the {@link GroupWindowInfo} for a group given a local tab group ID or a sync group
     * ID.
     *
     * @param context The current context.
     * @param tabModel The current tab model.
     * @param syncService The tab group sync service, or null.
     * @param groupId The local tab group ID, or null.
     * @param syncGroupId The sync tab group ID, or null.
     * @return The resolved {@link GroupWindowInfo}, or null if neither ID was resolvable.
     */
    public static @Nullable GroupWindowInfo getGroupWindowInfo(
            Context context,
            TabModel tabModel,
            @Nullable TabGroupSyncService syncService,
            @Nullable Token groupId,
            @Nullable String syncGroupId) {
        GroupWindowChecker checker = new GroupWindowChecker(context, syncService, tabModel);
        if (isRemoteGroupOperationsEnabled() && syncService != null) {
            SavedTabGroup savedGroup = null;
            if (syncGroupId != null) {
                savedGroup = syncService.getGroup(syncGroupId);
            } else if (groupId != null) {
                savedGroup =
                        syncService.getGroup(new LocalTabGroupId(TabGroupId.fromRawToken(groupId)));
            }
            if (savedGroup != null) {
                if (savedGroup.localId == null && groupId != null) {
                    savedGroup.localId = new LocalTabGroupId(TabGroupId.fromRawToken(groupId));
                }
                Token effectiveGroupId =
                        groupId != null
                                ? groupId
                                : (savedGroup.localId != null
                                        ? savedGroup.localId.tabGroupId.getToken()
                                        : null);
                TabModel localTabModel = getTabModelForGroup(tabModel, effectiveGroupId);
                return GroupWindowInfo.forSyncedGroup(
                        context,
                        localTabModel,
                        savedGroup,
                        checker.getState(savedGroup),
                        Collections.emptyList());
            }
        }
        if (groupId != null) {
            TabModel localTabModel = getTabModelForGroup(tabModel, groupId);
            return GroupWindowInfo.forLocalGroup(
                    context,
                    localTabModel,
                    groupId,
                    checker.getState(groupId),
                    Collections.emptyList());
        } else if (syncGroupId != null && syncService != null) {
            SavedTabGroup group = syncService.getGroup(syncGroupId);
            if (group != null) {
                return GroupWindowInfo.forSyncedGroup(
                        context, tabModel, group, checker.getState(group), Collections.emptyList());
            }
        }
        return null;
    }

    /**
     * Returns the list of local {@link Tab}s belonging to {@code groupId}. If the group is
     * detached/pending closure (so {@link TabModel#getTabsInGroup(TabGroupId)} returns empty),
     * falls back to filtering {@link TabModel#getComprehensiveModel()}.
     *
     * @param tabModel The tab model containing tabs.
     * @param groupId The target tab group ID.
     * @return List of tabs belonging to the group.
     */
    public static List<Tab> getLocalTabsInGroup(TabModel tabModel, @Nullable Token groupId) {
        if (groupId == null) {
            return Collections.emptyList();
        }
        List<Tab> tabs = tabModel.getTabsInGroup(TabGroupId.fromOptionalToken(groupId));
        if (!tabs.isEmpty() || !isRemoteGroupOperationsEnabled()) {
            return tabs;
        }
        List<Tab> allGroupTabs = new ArrayList<>();
        TabList comprehensiveModel = tabModel.getComprehensiveModel();
        if (comprehensiveModel != null) {
            if (comprehensiveModel.iterator() != null) {
                for (Tab tab : comprehensiveModel) {
                    if (groupId.equals(TabGroupId.toOptionalToken(tab.getTabGroupId()))) {
                        allGroupTabs.add(tab);
                    }
                }
            } else {
                for (int i = 0; i < comprehensiveModel.getCount(); i++) {
                    Tab tab = comprehensiveModel.getTabAt(i);
                    if (tab != null
                            && groupId.equals(TabGroupId.toOptionalToken(tab.getTabGroupId()))) {
                        allGroupTabs.add(tab);
                    }
                }
            }
        }
        return allGroupTabs;
    }

    /**
     * Returns the {@link TabModel} containing {@code groupId}, checking {@code currentTabModel}
     * first, then searching across other windows if cross-window tab group operations are enabled.
     *
     * @param currentTabModel The current {@link TabModel}.
     * @param groupId The target tab group ID.
     * @return The {@link TabModel} containing the group, or {@code currentTabModel} if not found
     *     elsewhere.
     */
    public static TabModel getTabModelForGroup(TabModel currentTabModel, @Nullable Token groupId) {
        if (groupId == null) {
            return currentTabModel;
        }
        if (!getLocalTabsInGroup(currentTabModel, groupId).isEmpty()) {
            return currentTabModel;
        }
        if (isCrossWindowTabGroupOperationsEnabled()) {
            TabWindowManager windowManager = TabWindowManagerSingleton.getInstance();
            if (windowManager != null) {
                @WindowId
                int windowId =
                        windowManager.findWindowIdForTabGroup(
                                TabGroupId.fromRawToken(groupId),
                                /* includeClosingGroups= */ isRemoteGroupOperationsEnabled());
                if (windowId != TabWindowManager.INVALID_WINDOW_ID) {
                    TabModelSelector selector = windowManager.getTabModelSelectorById(windowId);
                    if (selector != null) {
                        TabModel otherModel = selector.getModel(currentTabModel.isIncognito());
                        if (otherModel != null) {
                            return otherModel;
                        }
                    }
                }
            }
        }
        return currentTabModel;
    }

    /**
     * Returns all tabs belonging to {@code groupId}, checking {@code currentTabModel} first, and
     * querying other windows if cross-window operations are enabled and the group is not present
     * locally.
     *
     * @param currentTabModel The current {@link TabModel}.
     * @param groupId The target tab group ID.
     * @return List of tabs belonging to the group, or empty list if none found.
     */
    public static List<Tab> getLocalOrCrossWindowTabsInGroup(
            TabModel currentTabModel, @Nullable Token groupId) {
        if (groupId == null) {
            return Collections.emptyList();
        }
        List<Tab> localTabs = getLocalTabsInGroup(currentTabModel, groupId);
        if (!localTabs.isEmpty()) {
            return localTabs;
        }
        if (isCrossWindowTabGroupOperationsEnabled()) {
            TabWindowManager windowManager = TabWindowManagerSingleton.getInstance();
            if (windowManager != null) {
                @WindowId
                int windowId =
                        windowManager.findWindowIdForTabGroup(
                                TabGroupId.fromRawToken(groupId),
                                /* includeClosingGroups= */ isRemoteGroupOperationsEnabled());
                if (windowId != TabWindowManager.INVALID_WINDOW_ID) {
                    List<Tab> windowTabs =
                            windowManager.getGroupedTabsByWindow(
                                    windowId,
                                    TabGroupId.fromRawToken(groupId),
                                    currentTabModel.isIncognito());
                    if (windowTabs != null && !windowTabs.isEmpty()) {
                        return windowTabs;
                    }
                    TabModel otherModel = getTabModelForGroup(currentTabModel, groupId);
                    if (otherModel != currentTabModel) {
                        return getLocalTabsInGroup(otherModel, groupId);
                    }
                }
            }
        }
        return Collections.emptyList();
    }

    /**
     * Commits pending closures for all closing tabs belonging to {@code groupId} in the {@link
     * TabModel} that owns them (checking {@code tabModel} first, and searching other windows if
     * cross-window operations are enabled).
     *
     * @param tabModel The local {@link TabModel}.
     * @param groupId The target tab group ID whose closing tabs should be committed.
     */
    public static void commitClosingTabsForGroup(TabModel tabModel, @Nullable Token groupId) {
        if (groupId == null) {
            return;
        }
        TabGroupId tabGroupId = TabGroupId.fromRawToken(groupId);
        if (isRemoteGroupOperationsEnabled()) {
            TabModel targetModel = getTabModelForGroup(tabModel, groupId);
            if (targetModel != null) {
                commitClosingTabsForModel(targetModel, tabGroupId);
            }
        } else {
            commitClosingTabsForModel(tabModel, tabGroupId);
        }
    }

    /**
     * Commits all closing tabs belonging to {@code groupId} in {@code targetModel}.
     *
     * @param targetModel The {@link TabModel} containing the tabs to commit.
     * @param groupId The target tab group ID.
     */
    private static void commitClosingTabsForModel(TabModel targetModel, TabGroupId groupId) {
        TabList comprehensiveModel = targetModel.getComprehensiveModel();
        if (comprehensiveModel == null) {
            return;
        }
        List<Tab> tabsToCommit = new ArrayList<>();
        if (comprehensiveModel.iterator() != null) {
            for (Tab tab : comprehensiveModel) {
                if (tab.isClosing() && groupId.equals(tab.getTabGroupId())) {
                    tabsToCommit.add(tab);
                }
            }
        } else {
            for (int i = 0; i < comprehensiveModel.getCount(); i++) {
                Tab tab = comprehensiveModel.getTabAt(i);
                if (tab != null && tab.isClosing() && groupId.equals(tab.getTabGroupId())) {
                    tabsToCommit.add(tab);
                }
            }
        }
        for (Tab tab : tabsToCommit) {
            targetModel.commitTabClosure(tab.getId());
        }
    }

    /**
     * Commits pending closures for the group containing {@code tabId} if the tab is currently
     * closing.
     *
     * @param tabModel The {@link TabModel} to search.
     * @param tabId The ID of the tab.
     */
    public static void commitClosingTabsForTab(TabModel tabModel, @TabId int tabId) {
        if (!isRemoteGroupOperationsEnabled() || tabId == Tab.INVALID_TAB_ID) {
            return;
        }
        for (Tab tab : tabModel.getComprehensiveModel()) {
            if (tab.getId() == tabId && tab.isClosing() && tab.getTabGroupId() != null) {
                commitClosingTabsForGroup(
                        tabModel, TabGroupId.toOptionalToken(tab.getTabGroupId()));
                return;
            }
        }
    }

    private static boolean isGroupActiveInAnotherWindow(@Nullable Token groupId) {
        if (groupId == null) {
            return false;
        }
        TabWindowManager windowManager = TabWindowManagerSingleton.getInstance();
        @WindowId
        int windowId =
                windowManager.findWindowIdForTabGroup(
                        TabGroupId.fromRawToken(groupId), /* includeClosingGroups= */ false);
        if (windowId == TabWindowManager.INVALID_WINDOW_ID) {
            return false;
        }
        TabModelSelector selector = windowManager.getTabModelSelectorById(windowId);
        if (selector == null) {
            return false;
        }
        TabModel incognitoModel = selector.getModel(/* incognito= */ true);
        assert getLocalTabsInGroup(incognitoModel, groupId).isEmpty()
                : "isGroupActiveInAnotherWindow is only meant for non-incognito groups.";

        TabModel otherModel = selector.getModel(/* incognito= */ false);
        return otherModel.containsTabGroup(TabGroupId.fromOptionalToken(groupId));
    }

    static boolean isGroupClosingInAnotherWindow(Token groupId) {
        TabWindowManager windowManager = TabWindowManagerSingleton.getInstance();
        @WindowId
        int windowId =
                windowManager.findWindowIdForTabGroup(
                        TabGroupId.fromRawToken(groupId), /* includeClosingGroups= */ true);
        if (windowId == TabWindowManager.INVALID_WINDOW_ID) {
            return false;
        }
        return !isGroupActiveInAnotherWindow(groupId);
    }

    private static boolean shouldRestoreFromSync(GroupWindowInfo group) {
        if (!isRemoteGroupOperationsEnabled() || group.syncId == null) {
            return false;
        }
        if (group.groupWindowState == GroupWindowState.HIDDEN || group.localId == null) {
            return true;
        }
        if (group.groupWindowState == GroupWindowState.IN_CURRENT_CLOSING) {
            return true;
        }
        if (group.groupWindowState == GroupWindowState.IN_ANOTHER) {
            return !isGroupActiveInAnotherWindow(group.localId);
        }
        return false;
    }

    private static boolean isValidAnotherWindowDestination(GroupWindowInfo destinationGroup) {
        if (!isCrossWindowTabGroupOperationsEnabled() || destinationGroup.localId == null) {
            return false;
        }
        if (!isRemoteGroupOperationsEnabled()) {
            boolean isClosing =
                    destinationGroup.syncId != null
                            && isGroupClosingInAnotherWindow(destinationGroup.localId);
            return !isClosing;
        }
        if (destinationGroup.syncId == null) {
            return TabWindowManagerSingleton.getInstance()
                            .findWindowIdForTabGroup(
                                    TabGroupId.fromRawToken(destinationGroup.localId),
                                    /* includeClosingGroups= */ false)
                    != TabWindowManager.INVALID_WINDOW_ID;
        }
        return true;
    }

    /**
     * Determines whether tabs can be added to the destination group based on feature flags, group
     * window state, and required service dependencies.
     *
     * @param destinationGroup The target group information.
     * @param syncService The sync service required to resolve restored remote groups.
     * @param uiActionHandler The UI handler required to restore remote groups.
     * @return True if tabs can be added to the destination group, false otherwise.
     */
    public static boolean isValidDestination(
            @Nullable GroupWindowInfo destinationGroup,
            @Nullable TabGroupSyncService syncService,
            @Nullable TabGroupUiActionHandler uiActionHandler) {
        if (destinationGroup == null) {
            return false;
        }
        if (shouldRestoreFromSync(destinationGroup)) {
            return isRemoteGroupOperationsEnabled()
                    && destinationGroup.syncId != null
                    && syncService != null
                    && uiActionHandler != null;
        }
        if (destinationGroup.groupWindowState == GroupWindowState.HIDDEN
                || destinationGroup.groupWindowState == GroupWindowState.IN_CURRENT_CLOSING) {
            return false;
        }
        if (destinationGroup.groupWindowState == GroupWindowState.IN_ANOTHER) {
            return isValidAnotherWindowDestination(destinationGroup);
        }
        return destinationGroup.localId != null;
    }

    /**
     * Opens the tab group in another window by bringing that window to the foreground if
     * cross-window operations are enabled and the group exists in another active window.
     *
     * @param context The current {@link Context}, or null if window activation is not supported.
     * @param groupId The {@link Token} ID of the tab group.
     * @param syncId The sync ID of the tab group.
     * @return True if the intent to open the tab group in the other window was launched; false
     *     otherwise.
     */
    private static boolean openTabGroupInOtherWindow(
            @Nullable Context context, Token groupId, String syncId) {
        if (!isCrossWindowTabGroupOperationsEnabled() || context == null) {
            return false;
        }
        TabWindowManager windowManager = TabWindowManagerSingleton.getInstance();
        @WindowId
        int windowId = windowManager.findWindowIdForTabGroup(TabGroupId.fromRawToken(groupId));
        if (windowId == TabWindowManager.INVALID_WINDOW_ID) {
            return false;
        }
        Intent intent =
                IntentHandler.createTrustedBringTabGroupToFrontIntent(
                        syncId, BringToFrontSource.ACTIVATE_TAB);
        MultiWindowUtils.launchIntentInMaybeClosedWindow(context, intent, windowId);
        return true;
    }

    /**
     * Opens a synced tab group, bringing the target window to the foreground if the group exists in
     * another window and cross-window operations are enabled. Otherwise, opens the group in the
     * current window after committing any pending closures and cleaning up stale local mappings.
     *
     * @param context The current {@link Context}, or null if window activation is not supported.
     * @param tabModel The current {@link TabModel}.
     * @param syncService The {@link TabGroupSyncService}.
     * @param uiActionHandler The {@link TabGroupUiActionHandler}.
     * @param syncId The sync ID of the tab group to open.
     * @return The {@link OpenTabGroupResult} indicating how/where the group was opened.
     */
    public static @OpenTabGroupResult int openTabGroup(
            @Nullable Context context,
            TabModel tabModel,
            @Nullable TabGroupSyncService syncService,
            @Nullable TabGroupUiActionHandler uiActionHandler,
            String syncId) {
        if (syncService == null || uiActionHandler == null) {
            return OpenTabGroupResult.NONE;
        }
        SavedTabGroup savedGroup = syncService.getGroup(syncId);
        if (savedGroup != null && savedGroup.localId != null) {
            Token groupId = savedGroup.localId.tabGroupId.getToken();
            commitClosingTabsForGroup(tabModel, groupId);
            TabModel targetModel = getTabModelForGroup(tabModel, groupId);
            if (targetModel != tabModel
                    && targetModel.containsTabGroup(TabGroupId.fromOptionalToken(groupId))) {
                return openTabGroupInOtherWindow(context, groupId, syncId)
                        ? OpenTabGroupResult.ANOTHER_WINDOW
                        : OpenTabGroupResult.NONE;
            }
            if (!targetModel.containsTabGroup(TabGroupId.fromOptionalToken(groupId))) {
                savedGroup = syncService.getGroup(syncId);
                if (savedGroup != null && savedGroup.localId != null) {
                    syncService.removeLocalTabGroupMapping(
                            savedGroup.localId, ClosingSource.CLOSED_BY_USER);
                }
            }
        }
        uiActionHandler.openTabGroup(syncId, OpeningSource.OPENED_FROM_REVISIT_UI);
        return OpenTabGroupResult.CURRENT_WINDOW;
    }

    /**
     * Deletes a tab group across local, cross-window, and remote/hidden states.
     *
     * @param currentTabModel The current {@link TabModel}.
     * @param syncService The {@link TabGroupSyncService}.
     * @param groupInfo The {@link GroupWindowInfo} representing the group to delete.
     * @param state The re-determined {@link GroupWindowState} of the group.
     * @param allowDialog Whether confirmation dialogs may be shown by the TabRemover.
     */
    public static void deleteTabGroup(
            TabModel currentTabModel,
            @Nullable TabGroupSyncService syncService,
            GroupWindowInfo groupInfo,
            @GroupWindowState int state,
            boolean allowDialog) {
        Token localId = groupInfo.localId;
        if (localId == null && syncService != null && groupInfo.syncId != null) {
            SavedTabGroup savedGroup = syncService.getGroup(groupInfo.syncId);
            if (savedGroup != null && savedGroup.localId != null) {
                localId = savedGroup.localId.tabGroupId.getToken();
            }
        }

        if (localId != null) {
            RecordUserAction.record("SyncedTabGroup.DeleteWithLocal");
        } else {
            RecordUserAction.record("SyncedTabGroup.DeleteWithoutLocal");
        }

        switch (state) {
            case GroupWindowState.IN_CURRENT -> {
                if (localId == null || !closeTabGroup(currentTabModel, localId, allowDialog)) {
                    if (localId != null) {
                        commitClosingTabsForGroup(currentTabModel, localId);
                    }
                    maybeRemoveSyncGroup(syncService, groupInfo.syncId);
                }
            }
            case GroupWindowState.IN_CURRENT_CLOSING -> {
                if (localId != null) {
                    commitClosingTabsForGroup(currentTabModel, localId);
                }
                maybeRemoveSyncGroup(syncService, groupInfo.syncId);
            }
            case GroupWindowState.IN_ANOTHER -> {
                if (!isCrossWindowTabGroupOperationsEnabled()) {
                    return;
                }
                if (localId != null) {
                    TabModel targetModel = getTabModelForGroup(currentTabModel, localId);
                    if (targetModel != null) {
                        if (closeTabGroup(targetModel, localId, /* allowDialog= */ false)) {
                            break;
                        }
                        commitClosingTabsForGroup(targetModel, localId);
                    }
                }
                maybeRemoveSyncGroup(syncService, groupInfo.syncId);
            }
            default -> {
                assert !allowDialog : "A dialog should have already been shown.";
                if (localId != null) {
                    commitClosingTabsForGroup(currentTabModel, localId);
                }
                maybeRemoveSyncGroup(syncService, groupInfo.syncId);
            }
        }
    }

    /**
     * Adds the given tabs to the destination tab group. Handles local tab group merge within the
     * same window, cross-window move to another window, and restoring remote tab groups.
     *
     * @param sourceTabModel The source {@link TabModel}.
     * @param tabs The list of {@link Tab}s to add to the group.
     * @param destinationGroup The {@link GroupWindowInfo} representing the target tab group.
     * @param syncService The sync service used to look up restored tab groups.
     * @param uiActionHandler The UI action handler used to restore remote tab groups.
     * @param tabMovedCallback Optional callback invoked when tabs are moved.
     * @param bringToFront Whether to bring the destination window to the front if cross-window.
     */
    public static void addTabsToGroup(
            TabModel sourceTabModel,
            List<Tab> tabs,
            @Nullable GroupWindowInfo destinationGroup,
            @Nullable TabGroupSyncService syncService,
            @Nullable TabGroupUiActionHandler uiActionHandler,
            @Nullable TabMovedCallback tabMovedCallback,
            boolean bringToFront) {
        if (tabs == null || tabs.isEmpty()) {
            return;
        }
        Token destinationGroupId =
                getOrRestoreLocalGroupId(
                        sourceTabModel, destinationGroup, syncService, uiActionHandler);
        if (destinationGroupId == null) {
            return;
        }
        TabGroupId destinationTabGroupId = TabGroupId.fromRawToken(destinationGroupId);
        if (areTabsAlreadyInGroup(tabs, destinationTabGroupId)) {
            return;
        }

        if (sourceTabModel.containsTabGroup(destinationTabGroupId)) {
            mergeTabsToCurrentWindowGroup(
                    sourceTabModel, tabs, destinationGroupId, tabMovedCallback);
            return;
        }

        if (isCrossWindowTabGroupOperationsEnabled()) {
            moveTabsToAnotherWindow(
                    sourceTabModel,
                    tabs,
                    destinationGroup,
                    syncService,
                    tabMovedCallback,
                    bringToFront);
        }
    }

    private static @Nullable Token getOrRestoreLocalGroupId(
            TabModel tabModel,
            @Nullable GroupWindowInfo groupInfo,
            @Nullable TabGroupSyncService syncService,
            @Nullable TabGroupUiActionHandler uiActionHandler) {
        if (groupInfo == null || !isValidDestination(groupInfo, syncService, uiActionHandler)) {
            return null;
        }
        if (shouldRestoreFromSync(groupInfo)) {
            return maybeRestoreFromSync(tabModel, groupInfo, syncService, uiActionHandler);
        }
        return groupInfo.groupWindowState != GroupWindowState.HIDDEN ? groupInfo.localId : null;
    }

    private static @Nullable Token maybeRestoreFromSync(
            TabModel sourceTabModel,
            GroupWindowInfo destinationGroup,
            @Nullable TabGroupSyncService syncService,
            @Nullable TabGroupUiActionHandler uiActionHandler) {
        if (!isRemoteGroupOperationsEnabled()) {
            return null;
        }
        if (syncService == null) {
            return null;
        }
        if (uiActionHandler == null) {
            return null;
        }
        if (destinationGroup.syncId == null) {
            return null;
        }
        if (destinationGroup.localId != null) {
            commitClosingTabsForGroup(sourceTabModel, destinationGroup.localId);
        }
        String syncId = destinationGroup.syncId;
        openTabGroup(/* context= */ null, sourceTabModel, syncService, uiActionHandler, syncId);
        SavedTabGroup savedGroup = syncService.getGroup(syncId);
        return (savedGroup != null && savedGroup.localId != null)
                ? savedGroup.localId.tabGroupId.getToken()
                : null;
    }

    private static void mergeTabsToCurrentWindowGroup(
            TabModel sourceTabModel,
            List<Tab> tabs,
            Token destinationGroupId,
            @Nullable TabMovedCallback tabMovedCallback) {
        sourceTabModel.mergeListOfTabsToExistingGroup(
                tabs,
                TabGroupId.fromRawToken(destinationGroupId),
                /* indexInGroup= */ null,
                TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
        if (tabMovedCallback != null) {
            tabMovedCallback.onTabMoved();
        }
    }

    /**
     * Resolves the destination tab ID for a cross-window move. If the window's TabModelSelector is
     * not yet active or initialized, falls back to TabGroupSyncService to look up a constituent tab
     * ID from the persisted saved group.
     */
    private static @TabId int resolveDestTabId(
            @WindowId int windowId,
            GroupWindowInfo destinationGroup,
            @Nullable TabGroupSyncService syncService,
            boolean isIncognito) {
        Token localId = destinationGroup.localId;
        if (localId == null) {
            return Tab.INVALID_TAB_ID;
        }
        TabModelSelector selector =
                TabWindowManagerSingleton.getInstance().getTabModelSelectorById(windowId);
        if (selector != null) {
            @TabId
            int destTabId =
                    TabGroupUtils.getFirstTabIdInGroup(
                            selector.getModel(isIncognito), TabGroupId.fromOptionalToken(localId));
            if (destTabId != Tab.INVALID_TAB_ID) {
                return destTabId;
            }
            if (selector.isTabStateInitialized()) {
                // If the selector is active and initialized, the live TabModel is authoritative.
                return Tab.INVALID_TAB_ID;
            }
        }
        if (isIncognito || syncService == null) {
            return Tab.INVALID_TAB_ID;
        }
        SavedTabGroup savedGroup =
                destinationGroup.syncId != null
                        ? syncService.getGroup(destinationGroup.syncId)
                        : syncService.getGroup(
                                new LocalTabGroupId(TabGroupId.fromRawToken(localId)));
        if (savedGroup == null) {
            return Tab.INVALID_TAB_ID;
        }
        for (SavedTabGroupTab savedTab : savedGroup.savedTabs) {
            if (savedTab.localId != null) {
                return savedTab.localId;
            }
        }
        // If constituent tabs do not have local tab IDs assigned yet, we cannot target
        // a specific tab in the uninitialized destination model.
        return Tab.INVALID_TAB_ID;
    }

    private static void moveTabsToAnotherWindow(
            TabModel sourceTabModel,
            List<Tab> tabs,
            @Nullable GroupWindowInfo destinationGroup,
            @Nullable TabGroupSyncService syncService,
            @Nullable TabMovedCallback tabMovedCallback,
            boolean bringToFront) {
        if (destinationGroup == null || destinationGroup.localId == null) {
            return;
        }
        Token localId = destinationGroup.localId;
        TabWindowManager windowManager = TabWindowManagerSingleton.getInstance();
        @WindowId
        int windowId = windowManager.findWindowIdForTabGroup(TabGroupId.fromRawToken(localId));
        if (windowId == TabWindowManager.INVALID_WINDOW_ID) {
            return;
        }
        @TabId
        int destTabId =
                resolveDestTabId(
                        windowId, destinationGroup, syncService, sourceTabModel.isIncognito());
        if (destTabId == Tab.INVALID_TAB_ID) {
            return;
        }
        Activity destActivity = MultiWindowUtils.getActivityById(windowId);
        if (destActivity != null && destActivity.isFinishing()) {
            return;
        }
        maybeUngroupTabs(sourceTabModel, tabs);
        MultiInstanceOrchestratorFactory.getInstance()
                .moveTabsToWindowByIdChecked(
                        windowId, tabs, TabList.INVALID_TAB_INDEX, destTabId, bringToFront);
        if (tabMovedCallback != null) {
            tabMovedCallback.onTabMoved();
        }
    }

    private static void maybeUngroupTabs(TabModel tabModel, List<Tab> tabs) {
        List<Tab> groupedTabs = new ArrayList<>();
        for (Tab tab : tabs) {
            if (tabModel.isTabInTabGroup(tab)) {
                groupedTabs.add(tab);
            }
        }
        if (!groupedTabs.isEmpty()) {
            tabModel.getTabUngrouper()
                    .ungroupTabs(groupedTabs, /* trailing= */ true, /* allowDialog= */ false);
        }
    }

    private static boolean areTabsAlreadyInGroup(List<Tab> tabs, TabGroupId destinationGroupId) {
        boolean areTabsAlreadyInGroup = true;
        for (Tab tab : tabs) {
            areTabsAlreadyInGroup &= Objects.equals(destinationGroupId, tab.getTabGroupId());
        }
        return areTabsAlreadyInGroup;
    }

    private static boolean closeTabGroup(TabModel tabModel, Token groupId, boolean allowDialog) {
        TabClosureParams.Builder builder =
                TabClosureParams.forCloseTabGroup(tabModel, TabGroupId.fromRawToken(groupId));
        if (builder == null) {
            return false;
        }
        TabClosureParams params = builder.allowUndo(/* allowUndo= */ false).build();
        tabModel.getTabRemover().closeTabs(params, allowDialog);
        return true;
    }

    private static void maybeRemoveSyncGroup(
            @Nullable TabGroupSyncService syncService, @Nullable String syncId) {
        if (syncService != null && syncId != null) {
            syncService.removeGroup(syncId);
        }
    }

    /**
     * Opens a tab group in a new window. If the group is remote or closing, it is first restored
     * locally before moving.
     *
     * @param tabModel The current {@link TabModel}.
     * @param groupInfo The {@link GroupWindowInfo} representing the tab group, or null.
     * @param syncService The {@link TabGroupSyncService}, or null.
     * @param uiActionHandler The {@link TabGroupUiActionHandler} to restore remote groups, or null.
     * @param multiInstanceManager The {@link MultiInstanceManager} to close the source window if
     *     empty, or null.
     * @return True if the group was moved to a new window; false otherwise.
     */
    public static boolean openTabGroupInNewWindow(
            TabModel tabModel,
            @Nullable GroupWindowInfo groupInfo,
            @Nullable TabGroupSyncService syncService,
            @Nullable TabGroupUiActionHandler uiActionHandler,
            @Nullable MultiInstanceManager multiInstanceManager) {
        Token groupId = getOrRestoreLocalGroupId(tabModel, groupInfo, syncService, uiActionHandler);
        if (groupId == null) {
            return false;
        }
        TabModel targetModel = getTabModelForGroup(tabModel, groupId);
        if (targetModel.getTabModelType() == TabModelType.HEADLESS) {
            return false;
        }
        @WindowId
        int windowId =
                TabWindowManagerSingleton.getInstance()
                        .findWindowIdForTabGroup(TabGroupId.fromRawToken(groupId));
        if (windowId == TabWindowManager.INVALID_WINDOW_ID) {
            return false;
        }
        Tab selectedTab =
                TabGroupUtils.getSelectedOrFirstTabInGroup(
                        targetModel, TabGroupId.fromOptionalToken(groupId));
        TabGroupMetadata metadata =
                TabGroupMetadataExtractor.extractTabGroupMetadata(
                        targetModel,
                        targetModel.getTabsInGroup(TabGroupId.fromOptionalToken(groupId)),
                        windowId,
                        selectedTab != null ? selectedTab.getId() : Tab.INVALID_TAB_ID);
        if (metadata == null) {
            return false;
        }
        MultiInstanceOrchestratorFactory.getInstance()
                .moveTabGroupToNewWindow(metadata, NewWindowAppSource.MENU);
        if (multiInstanceManager != null) {
            multiInstanceManager.closeChromeWindowIfEmpty(windowId);
        }
        return true;
    }
}
