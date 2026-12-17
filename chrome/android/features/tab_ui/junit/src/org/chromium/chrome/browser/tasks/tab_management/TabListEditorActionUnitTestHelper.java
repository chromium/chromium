// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.mockito.Mockito.when;

import androidx.annotation.Nullable;

import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tasks.tab_management.TabListMediator.TabListLayoutType;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModel;
import org.chromium.components.browser_ui.widget.selectable_list.SelectionDelegate;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.SavedTabGroupTab;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_groups.TabGroupId;

import java.util.ArrayList;
import java.util.HashSet;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Set;

/** Helper for setting up mock tabs and groups for TabListEditor*ActionUnitTests. */
public class TabListEditorActionUnitTestHelper {
    /** Defines a group of tabs and its selection state. */
    public static class TabIdGroup {
        private final int[] mTabIds;
        private final boolean mIsGroup;
        private final boolean mSelected;
        private final boolean mIsCollaboration;
        private final @Nullable TabGroupId mTabGroupId;

        /**
         * @param tabIds the tab ids.
         * @param isGroup whether the tab is a group.
         * @param selected whether the group is selected.
         * @param isCollaboration whether the tab group is a collaboration.
         */
        TabIdGroup(int[] tabIds, boolean isGroup, boolean selected, boolean isCollaboration) {
            mTabIds = tabIds;
            mIsGroup = isGroup;
            mSelected = selected;
            mIsCollaboration = isCollaboration;
            mTabGroupId = isGroup ? TabGroupId.generateNew() : null;
        }

        boolean isSelected() {
            return mSelected;
        }

        boolean isGroup() {
            return mIsGroup;
        }

        @Nullable
        String getCollaborationId() {
            return mIsCollaboration ? getTabGroupId().toString() + "_collaboration" : null;
        }

        @Nullable
        TabGroupId getTabGroupId() {
            return mTabGroupId;
        }

        int[] getTabIds() {
            return mTabIds;
        }

        int getTabIdAt(int i) {
            return mTabIds[i];
        }
    }

    /**
     * Holds lists of selected tabs that may be needed by the test and that will be used by the
     * {@link TabListEditorAction}.
     */
    public static class TabListHolder {
        private final List<Tab> mSelectedTabs;
        private final List<Tab> mSelectedAndRelatedTabs;
        private final List<TabListEditorItemSelectionId> mSelectedItemIds;

        /**
         * @param selectedTabs the selected tabs in the TabListEditor.
         * @param selectedAndRelatedTabs the selected tabs and their related tabs.
         * @param selectedItemIds the selection IDs for selected items.
         */
        TabListHolder(
                List<Tab> selectedTabs,
                List<Tab> selectedAndRelatedTabs,
                List<TabListEditorItemSelectionId> selectedItemIds) {
            mSelectedTabs = selectedTabs;
            mSelectedAndRelatedTabs = selectedAndRelatedTabs;
            mSelectedItemIds = selectedItemIds;
        }

        List<Tab> getSelectedTabs() {
            return mSelectedTabs;
        }

        List<Tab> getSelectedAndRelatedTabs() {
            return mSelectedAndRelatedTabs;
        }

        List<TabListEditorItemSelectionId> getSelectedItemIds() {
            return mSelectedItemIds;
        }
    }

    /**
     * Adds the tabs described tabs to mock objects to set up an Action unit test.
     *
     * @param tabModel a {@link MockTabModel} (used as both the tab container and the tab-group stub
     *     target).
     * @param tabGroupSyncService a mocked {@link TabGroupSyncService}.
     * @param selectionDelegate a mocked {@link SelectionDelegate}.
     * @param tabIdGroups defining the tab structure.
     * @param layoutType the {@link TabListLayoutType} for the editor.
     * @param deterministicSetOrder allow arbitrary selection order.
     */
    public static TabListHolder configureTabs(
            MockTabModel tabModel,
            TabGroupSyncService tabGroupSyncService,
            SelectionDelegate<TabListEditorItemSelectionId> selectionDelegate,
            List<TabIdGroup> tabIdGroups,
            @TabListLayoutType int layoutType,
            boolean deterministicSetOrder) {
        boolean useGroupIds = layoutType == TabListLayoutType.GROUPED;
        List<Tab> selectedTabs = new ArrayList<>();
        List<Tab> selectedAndRelatedTabs = new ArrayList<>();
        Set<TabListEditorItemSelectionId> selectedItemIds =
                deterministicSetOrder ? new LinkedHashSet<>() : new HashSet<>();

        for (TabIdGroup group : tabIdGroups) {
            List<Tab> groupTabs = new ArrayList<>();
            List<SavedTabGroupTab> savedTabs = new ArrayList<>();
            for (int tabId : group.getTabIds()) {
                Tab tab = tabModel.addTab(tabId);
                tab.setTabGroupId(group.getTabGroupId());
                if (group.isSelected() && groupTabs.isEmpty()) {
                    selectedTabs.add(tab);
                }
                when(tabModel.isTabInTabGroup(tab)).thenReturn(group.getTabGroupId() != null);
                groupTabs.add(tab);

                SavedTabGroupTab savedTab = new SavedTabGroupTab();
                savedTab.localId = tabId;
                savedTabs.add(savedTab);
            }
            TabGroupId tabGroupId = group.getTabGroupId();
            if (group.isSelected()) {
                selectedItemIds.add(
                        useGroupIds && tabGroupId != null
                                ? TabListEditorItemSelectionId.createTabGroupId(tabGroupId)
                                : TabListEditorItemSelectionId.createTabId(group.getTabIdAt(0)));
                selectedAndRelatedTabs.addAll(groupTabs);
            }
            if (tabGroupId != null) {
                when(tabModel.getTabsInGroup(tabGroupId)).thenReturn(groupTabs);
                when(tabModel.getTabCountForGroup(tabGroupId)).thenReturn(groupTabs.size());
            }

            if (!group.isGroup() || tabGroupSyncService == null) continue;

            LocalTabGroupId localTabGroupId = new LocalTabGroupId(group.getTabGroupId());
            SavedTabGroup savedGroup = new SavedTabGroup();
            savedGroup.localId = localTabGroupId;
            savedGroup.savedTabs = savedTabs;
            savedGroup.collaborationId = group.getCollaborationId();

            when(tabGroupSyncService.getGroup(localTabGroupId)).thenReturn(savedGroup);
        }
        when(selectionDelegate.getSelectedItems()).thenReturn(selectedItemIds);
        return new TabListHolder(
                selectedTabs, selectedAndRelatedTabs, new ArrayList<>(selectedItemIds));
    }
}
