// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.data_sharing;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import androidx.annotation.Nullable;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.data_sharing.DataSharingTabGroupUtils.GroupsPendingDestroy;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tabmodel.EmptyTabModel;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModel;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModel.ComprehensiveTabList;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.SavedTabGroupTab;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_groups.TabGroupId;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/** Unit tests for {@link DataSharingTabGroupUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class DataSharingTabGroupUtilsUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    private static final String SYNC_SUFFIX = "_sync";
    private static final String COLLABORATION_SUFFIX = "_collaboration";

    private static final int TAB_ID_1 = 123;
    private static final int TAB_ID_2 = 456;
    private static final int TAB_ID_3 = 789;
    private static final int TAB_ID_4 = 433289;
    private static final LocalTabGroupId LOCAL_TAB_GROUP_ID_1 =
            new LocalTabGroupId(TabGroupId.generateNew());
    private static final LocalTabGroupId LOCAL_TAB_GROUP_ID_2 =
            new LocalTabGroupId(TabGroupId.generateNew());
    private static final LocalTabGroupId LOCAL_TAB_GROUP_ID_3 =
            new LocalTabGroupId(TabGroupId.generateNew());

    @Mock private Profile mRegularProfile;
    @Mock private Profile mOtrProfile;
    @Mock private TabGroupSyncService mTabGroupSyncService;
    @Mock private TabCreator mTabCreator;
    @Mock private Tab mTab;
    @Mock private TabModel mOtrTabModel;

    @Before
    public void setUp() {
        when(mRegularProfile.isOffTheRecord()).thenReturn(false);
        when(mOtrProfile.isOffTheRecord()).thenReturn(true);

        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
    }

    @Test
    public void testGetSyncedGroupsDestroyedByTabRemoval_NullList() {
        var tabModel = createCollaborationTabModel();

        GroupsPendingDestroy result =
                DataSharingTabGroupUtils.getSyncedGroupsDestroyedByTabRemoval(
                        tabModel, /* tabsToRemove= */ null);
        assertTrue(result.isEmpty());
    }

    @Test
    public void testGetSyncedGroupsDestroyedByTabRemoval_EmptyList() {
        var tabModel = createCollaborationTabModel();

        GroupsPendingDestroy result =
                DataSharingTabGroupUtils.getSyncedGroupsDestroyedByTabRemoval(
                        tabModel, /* tabsToRemove= */ Collections.emptyList());
        assertTrue(result.isEmpty());
    }

    @Test
    public void testGetSyncedGroupsDestroyedByTabRemoval_IncognitoTabModel() {
        List<TabGroupData> tabGroups = new ArrayList<>();
        tabGroups.add(
                new TabGroupData(
                        LOCAL_TAB_GROUP_ID_1, List.of(TAB_ID_1), /* isCollaboration= */ true));
        var tabModel = createTabGroups(tabGroups, /* isIncognito= */ true);

        GroupsPendingDestroy result =
                DataSharingTabGroupUtils.getSyncedGroupsDestroyedByTabRemoval(
                        tabModel, List.of(tabModel.getTabById(TAB_ID_1)));
        assertTrue(result.isEmpty());
    }

    @Test
    public void testGetSyncedGroupsDestroyedByTabRemoval_NullProfile() {
        TabGroupSyncServiceFactory.setForTesting(null);
        TabModel tabModel = EmptyTabModel.getInstance(/* isIncognito= */ false);

        GroupsPendingDestroy result =
                DataSharingTabGroupUtils.getSyncedGroupsDestroyedByTabRemoval(
                        tabModel, List.of(mTab));
        assertTrue(result.isEmpty());
    }

    @Test
    public void testOffTheRecordTabModel_ReturnsEarlyBeforeProfileLookup() {
        when(mOtrTabModel.isOffTheRecord()).thenReturn(true);

        GroupsPendingDestroy destroyed =
                DataSharingTabGroupUtils.getSyncedGroupsDestroyedByTabRemoval(
                        mOtrTabModel, List.of(mTab));
        assertTrue(destroyed.isEmpty());

        List<Tab> placeholders =
                DataSharingTabGroupUtils.createPlaceholderTabInGroups(
                        mOtrTabModel, List.of(LOCAL_TAB_GROUP_ID_1));
        assertTrue(placeholders.isEmpty());
        verify(mOtrTabModel, never()).getProfile();
    }

    @Test
    public void testGetSyncedGroupsDestroyedByTabRemoval_NoLocalGroup() {
        List<TabGroupData> tabGroups = new ArrayList<>();
        tabGroups.add(
                new TabGroupData(
                        /* localTabGroupId= */ null,
                        List.of(TAB_ID_1),
                        /* isCollaboration= */ true));
        var tabModel = createTabGroups(tabGroups, /* isIncognito= */ false);

        GroupsPendingDestroy result =
                DataSharingTabGroupUtils.getSyncedGroupsDestroyedByTabRemoval(
                        tabModel, List.of(tabModel.getTabById(TAB_ID_1)));
        assertTrue(result.isEmpty());
    }

    @Test
    public void testGetSyncedGroupsDestroyedByTabRemoval_NoCollaboration() {
        List<TabGroupData> tabGroups = new ArrayList<>();
        tabGroups.add(
                new TabGroupData(
                        LOCAL_TAB_GROUP_ID_1, List.of(TAB_ID_1), /* isCollaboration= */ false));
        var tabModel = createTabGroups(tabGroups, /* isIncognito= */ false);

        GroupsPendingDestroy result =
                DataSharingTabGroupUtils.getSyncedGroupsDestroyedByTabRemoval(
                        tabModel, List.of(tabModel.getTabById(TAB_ID_1)));
        assertEquals(1, result.syncedGroupsDestroyed.size());
        assertEquals(LOCAL_TAB_GROUP_ID_1, result.syncedGroupsDestroyed.get(0));
        assertTrue(result.collaborationGroupsDestroyed.isEmpty());
    }

    // Regression test for https://crbug.com/381335056.
    @Test
    public void testGetSyncedGroupsDestroyedByTabRemoval_GroupInAnotherWindow() {
        List<TabGroupData> tabGroups = new ArrayList<>();
        tabGroups.add(
                new TabGroupData(
                        LOCAL_TAB_GROUP_ID_1,
                        List.of(TAB_ID_1, TAB_ID_2),
                        /* isCollaboration= */ false));
        var tabModel = createTabGroups(tabGroups, /* isIncognito= */ false);
        ComprehensiveTabList comprehensiveList = tabModel.getComprehensiveTabList();
        while (tabModel.getCount() > 0) {
            tabModel.removeTab(tabModel.getTabAt(0));
            comprehensiveList.getTabList().remove(0);
        }
        Tab tab3 = tabModel.addTab(TAB_ID_3);
        comprehensiveList.getTabList().add(tab3);

        GroupsPendingDestroy result =
                DataSharingTabGroupUtils.getSyncedGroupsDestroyedByTabRemoval(
                        tabModel, List.of(tab3));
        assertTrue(result.isEmpty());
    }

    @Test
    public void testGetSyncedGroupsDestroyedByTabRemoval_TabAlreadyClosing() {
        List<TabGroupData> tabGroups = new ArrayList<>();
        tabGroups.add(
                new TabGroupData(
                        LOCAL_TAB_GROUP_ID_1,
                        List.of(TAB_ID_1, TAB_ID_2),
                        /* isCollaboration= */ false));
        var tabModel = createTabGroups(tabGroups, /* isIncognito= */ false);
        // Remove a tab from the model to simulate that it is in the pending closure state.
        Tab tab1 = tabModel.getTabAt(1);
        tab1.setClosing(true);
        tabModel.removeTab(tab1);

        GroupsPendingDestroy result =
                DataSharingTabGroupUtils.getSyncedGroupsDestroyedByTabRemoval(
                        tabModel, List.of(tabModel.getTabById(TAB_ID_1)));
        assertEquals(1, result.syncedGroupsDestroyed.size());
        assertEquals(LOCAL_TAB_GROUP_ID_1, result.syncedGroupsDestroyed.get(0));
        assertTrue(result.collaborationGroupsDestroyed.isEmpty());
    }

    @Test
    public void testGetSyncedGroupsDestroyedByTabRemoval_TabGroupClosing() {
        List<TabGroupData> tabGroups = new ArrayList<>();
        tabGroups.add(
                new TabGroupData(
                        LOCAL_TAB_GROUP_ID_1, List.of(TAB_ID_1), /* isCollaboration= */ false));
        var tabModel = createTabGroups(tabGroups, /* isIncognito= */ false);
        // Create a new single tab.
        tabModel.addTab(TAB_ID_2);
        // Remove all tabs in the tab group from the model to simulate that it is in the pending
        // closure state.
        Tab tab1 = tabModel.getTabAt(0);
        tab1.setClosing(true);
        tabModel.removeTab(tab1);

        GroupsPendingDestroy result =
                DataSharingTabGroupUtils.getSyncedGroupsDestroyedByTabRemoval(
                        tabModel, List.of(tabModel.getTabById(TAB_ID_2)));
        // Group that is already completely closing should not be counted.
        assertEquals(0, result.syncedGroupsDestroyed.size());
    }

    @Test
    public void testGetSyncedGroupsDestroyedByTabRemoval_NotAllClosing() {
        List<TabGroupData> tabGroups = new ArrayList<>();
        tabGroups.add(
                new TabGroupData(
                        LOCAL_TAB_GROUP_ID_1,
                        List.of(TAB_ID_1, TAB_ID_2),
                        /* isCollaboration= */ true));
        var tabModel = createTabGroups(tabGroups, /* isIncognito= */ false);

        GroupsPendingDestroy result =
                DataSharingTabGroupUtils.getSyncedGroupsDestroyedByTabRemoval(
                        tabModel, List.of(tabModel.getTabById(TAB_ID_1)));
        assertTrue(result.isEmpty());
    }

    @Test
    public void testGetSyncedGroupsDestroyedByTabRemoval_AllClosing_1Tab() {
        var tabModel = createCollaborationTabModel();

        GroupsPendingDestroy result =
                DataSharingTabGroupUtils.getSyncedGroupsDestroyedByTabRemoval(
                        tabModel, List.of(tabModel.getTabById(TAB_ID_1)));
        assertEquals(1, result.collaborationGroupsDestroyed.size());
        assertEquals(LOCAL_TAB_GROUP_ID_1, result.collaborationGroupsDestroyed.get(0));
        assertTrue(result.syncedGroupsDestroyed.isEmpty());
    }

    @Test
    public void testGetSyncedGroupsDestroyedByTabRemoval_AllClosing_2Tab() {
        List<TabGroupData> tabGroups = new ArrayList<>();
        tabGroups.add(
                new TabGroupData(
                        LOCAL_TAB_GROUP_ID_1,
                        List.of(TAB_ID_1, TAB_ID_2),
                        /* isCollaboration= */ true));
        var tabModel = createTabGroups(tabGroups, /* isIncognito= */ false);

        GroupsPendingDestroy result =
                DataSharingTabGroupUtils.getSyncedGroupsDestroyedByTabRemoval(
                        tabModel,
                        List.of(tabModel.getTabById(TAB_ID_1), tabModel.getTabById(TAB_ID_2)));
        assertEquals(1, result.collaborationGroupsDestroyed.size());
        assertEquals(LOCAL_TAB_GROUP_ID_1, result.collaborationGroupsDestroyed.get(0));
        assertTrue(result.syncedGroupsDestroyed.isEmpty());
    }

    @Test
    public void testGetSyncedGroupsDestroyedByTabClosure_NoTabs() {
        var tabModel = createCollaborationTabModel();
        var params = TabClosureParams.closeTabs(Collections.emptyList()).build();

        GroupsPendingDestroy result =
                DataSharingTabGroupUtils.getSyncedGroupsDestroyedByTabClosure(tabModel, params);

        assertTrue(result.isEmpty());
    }

    @Test
    public void testGetSyncedGroupsDestroyedByTabClosure_SomeTabs_NotHiding() {
        var tabModel = createCollaborationTabModel();
        var params = TabClosureParams.closeTabs(List.of(tabModel.getTabById(TAB_ID_1))).build();

        GroupsPendingDestroy result =
                DataSharingTabGroupUtils.getSyncedGroupsDestroyedByTabClosure(tabModel, params);

        assertEquals(1, result.collaborationGroupsDestroyed.size());
        assertEquals(LOCAL_TAB_GROUP_ID_1, result.collaborationGroupsDestroyed.get(0));
        assertTrue(result.syncedGroupsDestroyed.isEmpty());
    }

    @Test
    public void testGetSyncedGroupsDestroyedByTabClosure_SomeTabs_Hiding() {
        var tabModel = createCollaborationTabModel();
        var params =
                TabClosureParams.closeTabs(List.of(tabModel.getTabById(TAB_ID_1)))
                        .hideTabGroups(true)
                        .build();

        GroupsPendingDestroy result =
                DataSharingTabGroupUtils.getSyncedGroupsDestroyedByTabClosure(tabModel, params);

        assertTrue(result.isEmpty());
    }

    @Test
    public void testGetSyncedGroupsDestroyedByTabClosure_AllTabs() {
        List<TabGroupData> tabGroups = new ArrayList<>();
        tabGroups.add(
                new TabGroupData(
                        LOCAL_TAB_GROUP_ID_1,
                        List.of(TAB_ID_1, TAB_ID_2),
                        /* isCollaboration= */ true));
        tabGroups.add(
                new TabGroupData(
                        LOCAL_TAB_GROUP_ID_2, List.of(TAB_ID_3), /* isCollaboration= */ false));
        tabGroups.add(
                new TabGroupData(
                        LOCAL_TAB_GROUP_ID_3, List.of(TAB_ID_4), /* isCollaboration= */ true));
        var tabModel = createTabGroups(tabGroups, /* isIncognito= */ false);
        var params = TabClosureParams.closeAllTabs().build();

        GroupsPendingDestroy result =
                DataSharingTabGroupUtils.getSyncedGroupsDestroyedByTabClosure(tabModel, params);

        assertEquals(1, result.syncedGroupsDestroyed.size());
        assertEquals(LOCAL_TAB_GROUP_ID_2, result.syncedGroupsDestroyed.get(0));
        assertEquals(2, result.collaborationGroupsDestroyed.size());
        assertEquals(LOCAL_TAB_GROUP_ID_1, result.collaborationGroupsDestroyed.get(0));
        assertEquals(LOCAL_TAB_GROUP_ID_3, result.collaborationGroupsDestroyed.get(1));
    }

    @Test
    public void testGetSyncedGroupsDestroyedByTabClosure_NullProfile() {
        TabGroupSyncServiceFactory.setForTesting(null);
        TabModel tabModel = EmptyTabModel.getInstance(/* isIncognito= */ false);
        TabClosureParams params = TabClosureParams.closeTabs(List.of(mTab)).build();

        GroupsPendingDestroy result =
                DataSharingTabGroupUtils.getSyncedGroupsDestroyedByTabClosure(tabModel, params);
        assertTrue(result.isEmpty());
    }

    @Test
    public void testGetSyncedGroupsDestroyedByTabClosure_ShutdownStarted() {
        var tabModel = createCollaborationTabModel();
        when(mRegularProfile.shutdownStarted()).thenReturn(true);
        TabClosureParams params =
                TabClosureParams.closeTabs(List.of(tabModel.getTabById(TAB_ID_1))).build();

        GroupsPendingDestroy result =
                DataSharingTabGroupUtils.getSyncedGroupsDestroyedByTabClosure(tabModel, params);
        assertTrue(result.isEmpty());
    }

    @Test
    public void testGetSyncedGroupsDestroyedByTabClosure_ProfileOffTheRecord() {
        var tabModel = createCollaborationTabModel();
        when(mRegularProfile.isOffTheRecord()).thenReturn(true);
        TabClosureParams params =
                TabClosureParams.closeTabs(List.of(tabModel.getTabById(TAB_ID_1))).build();

        GroupsPendingDestroy result =
                DataSharingTabGroupUtils.getSyncedGroupsDestroyedByTabClosure(tabModel, params);
        assertTrue(result.isEmpty());
    }

    @Test
    public void testCreatePlaceholderTabInGroups_NullProfile() {
        TabModel tabModel = EmptyTabModel.getInstance(/* isIncognito= */ false);
        List<Tab> result =
                DataSharingTabGroupUtils.createPlaceholderTabInGroups(
                        tabModel, List.of(LOCAL_TAB_GROUP_ID_1));
        assertTrue(result.isEmpty());
    }

    @Test
    public void testCreatePlaceholderTabInGroups_ShutdownStarted() {
        var tabModel = createCollaborationTabModel();
        when(mRegularProfile.shutdownStarted()).thenReturn(true);

        List<Tab> result =
                DataSharingTabGroupUtils.createPlaceholderTabInGroups(
                        tabModel, List.of(LOCAL_TAB_GROUP_ID_1));
        assertTrue(result.isEmpty());
    }

    @Test
    public void testCreatePlaceholderTabInGroups_ProfileOffTheRecord() {
        var tabModel = createCollaborationTabModel();
        when(mRegularProfile.isOffTheRecord()).thenReturn(true);

        List<Tab> result =
                DataSharingTabGroupUtils.createPlaceholderTabInGroups(
                        tabModel, List.of(LOCAL_TAB_GROUP_ID_1));
        assertTrue(result.isEmpty());
    }

    @Test
    public void testCreatePlaceholderTabInGroups_Incognito() {
        List<TabGroupData> tabGroups = new ArrayList<>();
        tabGroups.add(
                new TabGroupData(
                        LOCAL_TAB_GROUP_ID_1, List.of(TAB_ID_1), /* isCollaboration= */ true));
        var tabModel = createTabGroups(tabGroups, /* isIncognito= */ true);
        List<Tab> result =
                DataSharingTabGroupUtils.createPlaceholderTabInGroups(
                        tabModel, List.of(LOCAL_TAB_GROUP_ID_1));
        assertTrue(result.isEmpty());
    }

    @Test
    public void testCreatePlaceholderTabInGroups_EmptyOrNullOrMismatch() {
        var tabModel = createCollaborationTabModel();
        List<Tab> result =
                DataSharingTabGroupUtils.createPlaceholderTabInGroups(
                        tabModel, /* localTabGroupIds= */ null);
        assertTrue(result.isEmpty());

        result =
                DataSharingTabGroupUtils.createPlaceholderTabInGroups(
                        tabModel, Collections.emptyList());
        assertTrue(result.isEmpty());

        result =
                DataSharingTabGroupUtils.createPlaceholderTabInGroups(
                        tabModel, List.of(LOCAL_TAB_GROUP_ID_2));
        assertTrue(result.isEmpty());
    }

    @Test
    public void testCreatePlaceholderTabInGroups() {
        List<TabGroupData> tabGroups = new ArrayList<>();
        tabGroups.add(
                new TabGroupData(
                        LOCAL_TAB_GROUP_ID_1,
                        List.of(TAB_ID_1, TAB_ID_2),
                        /* isCollaboration= */ true));
        tabGroups.add(
                new TabGroupData(
                        LOCAL_TAB_GROUP_ID_2, List.of(TAB_ID_3), /* isCollaboration= */ true));
        tabGroups.add(
                new TabGroupData(
                        LOCAL_TAB_GROUP_ID_3, List.of(TAB_ID_4), /* isCollaboration= */ true));
        var tabModel = createTabGroups(tabGroups, /* isIncognito= */ false);
        List<Tab> result =
                DataSharingTabGroupUtils.createPlaceholderTabInGroups(
                        tabModel, List.of(LOCAL_TAB_GROUP_ID_1, LOCAL_TAB_GROUP_ID_3));
        assertEquals(2, result.size());

        verify(mTabCreator)
                .createNewTab(
                        any(),
                        eq(TabLaunchType.FROM_COLLABORATION_BACKGROUND_IN_GROUP),
                        eq(tabModel.getTabById(TAB_ID_2)));
        verify(mTabCreator)
                .createNewTab(
                        any(),
                        eq(TabLaunchType.FROM_COLLABORATION_BACKGROUND_IN_GROUP),
                        eq(tabModel.getTabById(TAB_ID_4)));
    }

    private static class TabGroupData {
        public final @Nullable LocalTabGroupId localTabGroupId;
        public final List<Integer> tabIds;
        public final boolean isCollaboration;

        TabGroupData(
                @Nullable LocalTabGroupId localTabGroupId,
                List<Integer> tabIds,
                boolean isCollaboration) {
            this.localTabGroupId = localTabGroupId;
            this.tabIds = tabIds;
            this.isCollaboration = isCollaboration;
        }
    }

    private MockTabModel createCollaborationTabModel() {
        List<TabGroupData> tabGroups = new ArrayList<>();
        tabGroups.add(
                new TabGroupData(
                        LOCAL_TAB_GROUP_ID_1, List.of(TAB_ID_1), /* isCollaboration= */ true));
        return createTabGroups(tabGroups, /* isIncognito= */ false);
    }

    private MockTabModel createTabGroups(List<TabGroupData> groups, boolean isIncognito) {
        MockTabModel mockTabModel =
                new MockTabModel(isIncognito ? mOtrProfile : mRegularProfile, /* delegate= */ null);
        mockTabModel.setTabCreatorForTesting(mTabCreator);

        List<SavedTabGroup> savedGroups = new ArrayList<>();
        List<String> savedGroupSyncIds = new ArrayList<>();
        for (TabGroupData group : groups) {
            List<SavedTabGroupTab> savedTabs = new ArrayList<>();
            for (int tabId : group.tabIds) {
                Tab tab = mockTabModel.addTab(tabId);
                if (group.localTabGroupId != null) {
                    tab.setTabGroupId(group.localTabGroupId.tabGroupId);
                }

                SavedTabGroupTab savedTab = new SavedTabGroupTab();
                savedTab.localId = tabId;
                savedTabs.add(savedTab);
            }

            SavedTabGroup savedGroup = new SavedTabGroup();
            // Use hashcode as unique placeholder if non-local group.
            String groupIdString =
                    group.localTabGroupId != null
                            ? group.localTabGroupId.tabGroupId.toString()
                            : String.valueOf(group.hashCode());
            savedGroup.syncId = groupIdString + SYNC_SUFFIX;
            savedGroup.localId = group.localTabGroupId;
            savedGroup.savedTabs = savedTabs;
            if (group.isCollaboration) {
                savedGroup.collaborationId = groupIdString + COLLABORATION_SUFFIX;
            }

            savedGroupSyncIds.add(savedGroup.syncId);
            savedGroups.add(savedGroup);
        }

        if (!isIncognito) {
            when(mTabGroupSyncService.getAllGroupIds())
                    .thenReturn(savedGroupSyncIds.toArray(new String[0]));
            for (int i = 0; i < savedGroupSyncIds.size(); i++) {
                when(mTabGroupSyncService.getGroup(savedGroupSyncIds.get(i)))
                        .thenReturn(savedGroups.get(i));
            }
        } else {
            when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {});
        }
        when(mTabGroupSyncService.isObservingLocalChanges()).thenReturn(true);

        return mockTabModel;
    }
}
