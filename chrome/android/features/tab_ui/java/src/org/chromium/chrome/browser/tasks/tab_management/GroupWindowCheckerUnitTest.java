// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Context;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.Spy;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelType;
import org.chromium.chrome.browser.tabwindow.ProfileTabWindowLookup;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.SavedTabGroupTab;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupId;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Set;

/** Tests for {@link GroupWindowChecker}. */
@RunWith(BaseRobolectricTestRunner.class)
public class GroupWindowCheckerUnitTest {

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Profile mProfile;
    @Mock private TabGroupSyncService mSyncService;
    @Mock private TabModel mTabModel;
    @Spy private TabList mTabList;
    @Mock private Tab mTab1;
    @Mock private TabWindowManager mTabWindowManager;
    @Mock private ProfileTabWindowLookup mProfileTabWindowLookup;
    @Mock private TabModel mModelWindow2;
    @Mock private Tab mClosingTabInWindow2;
    @Mock private TabList mComprehensiveModelWindow2;
    private Context mContext;
    private GroupWindowChecker mSyncUtils;

    @Before
    public void setUp() {
        mContext = ContextUtils.getApplicationContext();
        when(mTabModel.getComprehensiveModel()).thenReturn(mTabList);
        when(mTabModel.getProfile()).thenReturn(mProfile);
        when(mTabWindowManager.forProfile(mProfile)).thenReturn(mProfileTabWindowLookup);
        when(mTabList.iterator()).thenAnswer(invocation -> Collections.emptyIterator());
        when(mSyncService.getAllGroupIds()).thenReturn(new String[0]);

        mSyncUtils = new GroupWindowChecker(mContext, mSyncService, mTabModel);
    }

    @Test
    public void testGetSortedGroupList() {
        TabGroupId groupId1 = TabGroupId.generateNew();
        TabGroupId groupId2 = TabGroupId.generateNew();

        SavedTabGroup group1 = createSavedTabGroup(groupId1, "title1");
        SavedTabGroup group2 = createSavedTabGroup(groupId2, "title2");

        group1.localId = null;
        group2.localId = null;
        group1.savedTabs.add(new SavedTabGroupTab());
        group2.savedTabs.add(new SavedTabGroupTab());

        when(mSyncService.getAllGroupIds()).thenReturn(new String[] {"id1", "id2"});
        when(mSyncService.getGroup("id1")).thenReturn(group1);
        when(mSyncService.getGroup("id2")).thenReturn(group2);

        List<GroupWindowInfo> sortedList =
                mSyncUtils.getSortedGroupList(
                        this::tabGroupSelectionPredicate,
                        (g1, g2) -> g1.title.compareToIgnoreCase(g2.title));

        assertEquals(2, sortedList.size());
        assertEquals("title1", sortedList.get(0).title);
        assertEquals("title2", sortedList.get(1).title);
    }

    @Test
    public void testGetSortedGroupListMultipleWindows() {
        TabGroupId groupId1 = TabGroupId.generateNew();
        TabGroupId groupId2 = TabGroupId.generateNew();

        SavedTabGroup group1 = createSavedTabGroup(groupId1, "title1");
        SavedTabGroup group2 = createSavedTabGroup(groupId2, "title2");

        group1.localId = new LocalTabGroupId(groupId1);
        group2.localId = new LocalTabGroupId(groupId2);
        group1.savedTabs.add(new SavedTabGroupTab());
        group2.savedTabs.add(new SavedTabGroupTab());

        when(mSyncService.getAllGroupIds()).thenReturn(new String[] {"id1", "id2"});
        when(mSyncService.getGroup("id1")).thenReturn(group1);
        when(mSyncService.getGroup("id2")).thenReturn(group2);
        List<Tab> tabList = List.of(mTab1);
        when(mTabList.iterator()).thenAnswer(invocation -> tabList.iterator());
        when(mTab1.getTabGroupId()).thenReturn(groupId1);
        mSyncUtils.invalidate();

        List<GroupWindowInfo> sortedList =
                mSyncUtils.getSortedGroupList(
                        this::tabGroupSelectionPredicate,
                        (g1, g2) -> g1.title.compareToIgnoreCase(g2.title));

        assertEquals(1, sortedList.size());
        assertEquals("title1", sortedList.get(0).title);
    }

    @Test
    public void testGetSortedGroupList_empty() {
        when(mSyncService.getAllGroupIds()).thenReturn(new String[] {});
        List<GroupWindowInfo> sortedList =
                mSyncUtils.getSortedGroupList(
                        this::tabGroupSelectionPredicate,
                        (g1, g2) -> g1.title.compareToIgnoreCase(g2.title));
        assertEquals(0, sortedList.size());
    }

    @Test
    public void testGetSortedGroupList_zeroSyncGroupsIncludesLocalGroups() {
        TabGroupId localGroupId = TabGroupId.generateNew();
        when(mSyncService.getAllGroupIds()).thenReturn(new String[0]);
        when(mTabModel.getAllTabGroupIds()).thenReturn(Set.of(localGroupId));
        when(mTabModel.containsTabGroup(localGroupId)).thenReturn(true);
        when(mTabModel.getTabGroupTitle(localGroupId)).thenReturn("Local Group");
        when(mTabModel.getTabsInGroup(localGroupId)).thenReturn(List.of());

        when(mTab1.getTabGroupId()).thenReturn(localGroupId);
        when(mTab1.isClosing()).thenReturn(false);
        List<Tab> tabList = List.of(mTab1);
        when(mTabList.iterator()).thenAnswer(invocation -> tabList.iterator());
        mSyncUtils.invalidate();

        List<GroupWindowInfo> sortedList =
                mSyncUtils.getSortedGroupList(
                        this::tabGroupSelectionPredicate,
                        (g1, g2) -> g1.title.compareToIgnoreCase(g2.title));
        assertEquals(1, sortedList.size());
        assertEquals(localGroupId, sortedList.get(0).localId);
        assertTrue(mSyncUtils.hasOtherGroups(/* currentGroupId= */ null));
    }

    @Test
    public void testGetSortedGroupList_deduplicatesGroupInBothSyncAndLocal() {
        TabGroupId groupId = TabGroupId.generateNew();
        SavedTabGroup group = createSavedTabGroup(groupId, "Sync Title");
        group.localId = new LocalTabGroupId(groupId);
        group.savedTabs.add(new SavedTabGroupTab());

        when(mSyncService.getAllGroupIds()).thenReturn(new String[] {"sync1"});
        when(mSyncService.getGroup("sync1")).thenReturn(group);

        when(mTabModel.getAllTabGroupIds()).thenReturn(Set.of(groupId));
        when(mTabModel.containsTabGroup(groupId)).thenReturn(true);
        when(mTabModel.getTabGroupTitle(groupId)).thenReturn("Local Title");
        when(mTabModel.getTabsInGroup(groupId)).thenReturn(List.of());

        when(mTab1.getTabGroupId()).thenReturn(groupId);
        when(mTab1.isClosing()).thenReturn(false);
        List<Tab> tabList = List.of(mTab1);
        when(mTabList.iterator()).thenAnswer(invocation -> tabList.iterator());
        mSyncUtils.invalidate();

        List<GroupWindowInfo> sortedList =
                mSyncUtils.getSortedGroupList(
                        this::tabGroupSelectionPredicate,
                        (g1, g2) -> g1.title.compareToIgnoreCase(g2.title));
        assertEquals(1, sortedList.size());
        assertEquals(groupId, sortedList.get(0).localId);
    }

    @Test
    public void testGetState_hidden() {
        SavedTabGroup group = new SavedTabGroup();
        group.localId = null;

        @GroupWindowState int state = mSyncUtils.getState(group);
        assertEquals(GroupWindowState.HIDDEN, state);
    }

    @Test
    public void testGetState_InCurrent() {
        TabGroupId groupId = TabGroupId.generateNew();
        SavedTabGroup group = createSavedTabGroup(groupId, "title1");
        group.localId = new LocalTabGroupId(groupId);

        List<Tab> tabList = List.of(mTab1);
        when(mTabList.iterator()).thenAnswer(invocation -> tabList.iterator());
        when(mTab1.getTabGroupId()).thenReturn(groupId);
        mSyncUtils.invalidate();

        @GroupWindowState int state = mSyncUtils.getState(group);
        assertEquals(GroupWindowState.IN_CURRENT, state);
    }

    @Test
    public void testGetState_InCurrentClosing() {
        TabGroupId groupId = TabGroupId.generateNew();
        SavedTabGroup group = createSavedTabGroup(groupId, "title1");
        List<Tab> tabList = List.of(mTab1);
        when(mTabList.iterator()).thenAnswer(invocation -> tabList.iterator());
        when(mTab1.getTabGroupId()).thenReturn(groupId);
        when(mTab1.isClosing()).thenReturn(true);
        mSyncUtils.invalidate();

        @GroupWindowState int state = mSyncUtils.getState(group);
        assertEquals(GroupWindowState.IN_CURRENT_CLOSING, state);
    }

    @Test
    public void testGetState_InAnother() {
        TabGroupId groupId = TabGroupId.generateNew();
        SavedTabGroup group = createSavedTabGroup(groupId, "title1");

        List<Tab> tabList = List.of(mTab1);
        when(mTabList.iterator()).thenAnswer(invocation -> tabList.iterator());
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.generateNew());
        mSyncUtils.invalidate();

        @GroupWindowState int state = mSyncUtils.getState(group);
        assertEquals(GroupWindowState.IN_ANOTHER, state);
    }

    @Test
    public void testGetState_HeadlessWindow() {
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);

        TabGroupId groupId = TabGroupId.generateNew();
        SavedTabGroup group = createSavedTabGroup(groupId, "title1");

        List<Tab> tabList = List.of(mTab1);
        when(mTabList.iterator()).thenAnswer(invocation -> tabList.iterator());
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.generateNew());

        when(mProfileTabWindowLookup.findWindowIdForTabGroup(eq(groupId), anyBoolean()))
                .thenReturn(1);
        TabModel headlessModel = mock(TabModel.class);
        when(headlessModel.getTabModelType()).thenReturn(TabModelType.HEADLESS);
        when(headlessModel.containsTabGroup(groupId)).thenReturn(true);
        when(mProfileTabWindowLookup.getTabModelByWindowId(1)).thenReturn(headlessModel);
        mSyncUtils.invalidate();

        @GroupWindowState int state = mSyncUtils.getState(group);
        assertEquals(GroupWindowState.IN_ANOTHER, state);
    }

    @Test
    public void testGetState_TabGroupId_inCurrent() {
        TabGroupId groupId = TabGroupId.generateNew();
        List<Tab> tabList = List.of(mTab1);
        when(mTabList.iterator()).thenAnswer(invocation -> tabList.iterator());
        when(mTab1.getTabGroupId()).thenReturn(groupId);
        when(mTab1.isClosing()).thenReturn(false);
        mSyncUtils.invalidate();

        @GroupWindowState int state = mSyncUtils.getState(groupId);
        assertEquals(GroupWindowState.IN_CURRENT, state);
    }

    @Test
    public void testGetState_TabGroupId_inCurrentClosing() {
        TabGroupId groupId = TabGroupId.generateNew();
        List<Tab> tabList = List.of(mTab1);
        when(mTabList.iterator()).thenAnswer(invocation -> tabList.iterator());
        when(mTab1.getTabGroupId()).thenReturn(groupId);
        when(mTab1.isClosing()).thenReturn(true);
        mSyncUtils.invalidate();

        @GroupWindowState int state = mSyncUtils.getState(groupId);
        assertEquals(GroupWindowState.IN_CURRENT_CLOSING, state);
    }

    @Test
    public void testGetState_TabGroupId_inAnother() {
        TabGroupId groupId = TabGroupId.generateNew();
        List<Tab> tabList = List.of(mTab1);
        when(mTabList.iterator()).thenAnswer(invocation -> tabList.iterator());
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.generateNew());
        mSyncUtils.invalidate();

        @GroupWindowState int state = mSyncUtils.getState(groupId);
        assertEquals(GroupWindowState.IN_ANOTHER, state);
    }

    @Test
    public void testGetState_SavedTabGroup_nullLocalId() {
        SavedTabGroup group = new SavedTabGroup();
        group.localId = null;

        @GroupWindowState int state = mSyncUtils.getState(group);
        assertEquals(GroupWindowState.HIDDEN, state);
    }

    @Test
    public void testGetState_TabGroupId_headlessWindow() {
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);

        TabGroupId groupId = TabGroupId.generateNew();
        List<Tab> tabList = List.of(mTab1);
        when(mTabList.iterator()).thenAnswer(invocation -> tabList.iterator());
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.generateNew());

        when(mProfileTabWindowLookup.findWindowIdForTabGroup(eq(groupId), anyBoolean()))
                .thenReturn(1);
        TabModel headlessModel = mock(TabModel.class);
        when(headlessModel.getTabModelType()).thenReturn(TabModelType.HEADLESS);
        when(headlessModel.containsTabGroup(groupId)).thenReturn(true);
        when(mProfileTabWindowLookup.getTabModelByWindowId(1)).thenReturn(headlessModel);
        mSyncUtils.invalidate();

        @GroupWindowState int state = mSyncUtils.getState(groupId);
        assertEquals(GroupWindowState.IN_ANOTHER, state);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS)
    public void testGetSortedGroupList_incognitoMultiWindow() {
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);

        when(mTabModel.isIncognito()).thenReturn(true);
        TabGroupId group1 = TabGroupId.generateNew();
        TabGroupId group2 = TabGroupId.generateNew();
        when(mTabModel.getAllTabGroupIds()).thenReturn(Set.of(group1));
        when(mTabModel.getTabGroupTitle(group1)).thenReturn("Incognito Group 1");
        when(mTabModel.containsTabGroup(group1)).thenReturn(true);
        when(mTabModel.getTabsInGroup(group1)).thenReturn(List.of());
        when(mTab1.getTabGroupId()).thenReturn(group1);
        List<Tab> tabList1 = List.of(mTab1);
        when(mTabList.iterator()).thenAnswer(invocation -> tabList1.iterator());

        TabModel otherIncognitoModel = mock(TabModel.class);
        TabList otherTabList = mock(TabList.class);
        when(otherIncognitoModel.getComprehensiveModel()).thenReturn(otherTabList);
        when(otherIncognitoModel.isIncognito()).thenReturn(true);
        when(otherIncognitoModel.getAllTabGroupIds()).thenReturn(Set.of(group2));
        when(otherIncognitoModel.getTabGroupTitle(group2)).thenReturn("Incognito Group 2");
        when(otherIncognitoModel.getTabsInGroup(group2)).thenReturn(List.of());
        when(otherIncognitoModel.containsTabGroup(group2)).thenReturn(true);

        when(mProfileTabWindowLookup.getAllTabModels())
                .thenReturn(List.of(mTabModel, otherIncognitoModel));
        mSyncUtils.invalidate();

        List<GroupWindowInfo> sortedList =
                mSyncUtils.getSortedGroupList(
                        state -> true, (g1, g2) -> g1.title.compareToIgnoreCase(g2.title));

        assertEquals(2, sortedList.size());
        assertEquals("Incognito Group 1", sortedList.get(0).title);
        assertEquals("Incognito Group 2", sortedList.get(1).title);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS)
    public void testGetSortedGroupList_incognitoSingleWindow_flagDisabled() {
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);

        when(mTabModel.isIncognito()).thenReturn(true);
        TabGroupId group1 = TabGroupId.generateNew();
        TabGroupId group2 = TabGroupId.generateNew();
        when(mTabModel.getAllTabGroupIds()).thenReturn(Set.of(group1));
        when(mTabModel.getTabGroupTitle(group1)).thenReturn("Incognito Group 1");
        when(mTabModel.containsTabGroup(group1)).thenReturn(true);
        when(mTabModel.getTabsInGroup(group1)).thenReturn(List.of());
        when(mTab1.getTabGroupId()).thenReturn(group1);
        List<Tab> tabList1 = List.of(mTab1);
        when(mTabList.iterator()).thenAnswer(invocation -> tabList1.iterator());

        TabModel otherIncognitoModel = mock(TabModel.class);
        TabList otherTabList = mock(TabList.class);
        when(otherIncognitoModel.getComprehensiveModel()).thenReturn(otherTabList);
        when(otherIncognitoModel.isIncognito()).thenReturn(true);
        when(otherIncognitoModel.getAllTabGroupIds()).thenReturn(Set.of(group2));
        when(otherIncognitoModel.getTabGroupTitle(group2)).thenReturn("Incognito Group 2");
        when(otherIncognitoModel.getTabsInGroup(group2)).thenReturn(List.of());
        when(otherIncognitoModel.containsTabGroup(group2)).thenReturn(true);

        when(mProfileTabWindowLookup.getAllTabModels())
                .thenReturn(List.of(mTabModel, otherIncognitoModel));
        mSyncUtils.invalidate();

        List<GroupWindowInfo> sortedList =
                mSyncUtils.getSortedGroupList(
                        state -> true, (g1, g2) -> g1.title.compareToIgnoreCase(g2.title));

        assertEquals(1, sortedList.size());
        assertEquals("Incognito Group 1", sortedList.get(0).title);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS)
    public void testGetSortedGroupList_incognitoSingleWindow_emptyLookup() {
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);

        when(mTabModel.isIncognito()).thenReturn(true);
        TabGroupId group1 = TabGroupId.generateNew();
        when(mTabModel.getAllTabGroupIds()).thenReturn(Set.of(group1));
        when(mTabModel.getTabGroupTitle(group1)).thenReturn("Incognito Group 1");
        when(mTabModel.containsTabGroup(group1)).thenReturn(true);
        when(mTabModel.getTabsInGroup(group1)).thenReturn(List.of());
        when(mTab1.getTabGroupId()).thenReturn(group1);
        List<Tab> tabList1 = List.of(mTab1);
        when(mTabList.iterator()).thenAnswer(invocation -> tabList1.iterator());

        when(mProfileTabWindowLookup.getAllTabModels()).thenReturn(List.of());
        mSyncUtils.invalidate();

        List<GroupWindowInfo> sortedList =
                mSyncUtils.getSortedGroupList(
                        state -> true, (g1, g2) -> g1.title.compareToIgnoreCase(g2.title));

        assertEquals(1, sortedList.size());
        assertEquals("Incognito Group 1", sortedList.get(0).title);
    }

    private SavedTabGroup createSavedTabGroup(TabGroupId groupId, String title) {
        SavedTabGroup tabGroup = new SavedTabGroup();
        tabGroup.syncId = "sync_" + title;
        tabGroup.localId = groupId != null ? new LocalTabGroupId(groupId) : null;
        tabGroup.savedTabs = new ArrayList<>();
        tabGroup.title = title;
        return tabGroup;
    }

    private boolean tabGroupSelectionPredicate(@GroupWindowState int groupWindowState) {
        return groupWindowState != GroupWindowState.IN_ANOTHER;
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS)
    public void testShouldShowGroupByState() {
        assertFalse(GroupWindowChecker.shouldShowGroupByState(GroupWindowState.IN_CURRENT_CLOSING));
        assertFalse(GroupWindowChecker.shouldShowGroupByState(GroupWindowState.HIDDEN));
        assertTrue(GroupWindowChecker.shouldShowGroupByState(GroupWindowState.IN_CURRENT));
        assertFalse(GroupWindowChecker.shouldShowGroupByState(GroupWindowState.IN_ANOTHER));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS)
    public void testShouldShowGroupByState_crossWindowEnabled() {
        assertFalse(GroupWindowChecker.shouldShowGroupByState(GroupWindowState.IN_CURRENT_CLOSING));
        assertFalse(GroupWindowChecker.shouldShowGroupByState(GroupWindowState.HIDDEN));
        assertTrue(GroupWindowChecker.shouldShowGroupByState(GroupWindowState.IN_CURRENT));
        assertTrue(GroupWindowChecker.shouldShowGroupByState(GroupWindowState.IN_ANOTHER));
    }

    @Test
    public void testGetDefaultSortedGroupList() {
        TabGroupId groupId1 = TabGroupId.generateNew();
        TabGroupId groupId2 = TabGroupId.generateNew();

        SavedTabGroup group1 = createSavedTabGroup(groupId1, "title1");
        group1.updateTimeMs = 100L;
        SavedTabGroup group2 = createSavedTabGroup(groupId2, "title2");
        group2.updateTimeMs = 200L;

        group1.localId = new LocalTabGroupId(groupId1);
        group2.localId = new LocalTabGroupId(groupId2);
        group1.savedTabs.add(new SavedTabGroupTab());
        group2.savedTabs.add(new SavedTabGroupTab());

        when(mSyncService.getAllGroupIds()).thenReturn(new String[] {"id1", "id2"});
        when(mSyncService.getGroup("id1")).thenReturn(group1);
        when(mSyncService.getGroup("id2")).thenReturn(group2);

        Tab tab2 = mock(Tab.class);
        when(tab2.getTabGroupId()).thenReturn(groupId2);
        List<Tab> tabList = List.of(mTab1, tab2);
        when(mTabList.iterator()).thenAnswer(invocation -> tabList.iterator());
        when(mTab1.getTabGroupId()).thenReturn(groupId1);

        List<GroupWindowInfo> sortedList = mSyncUtils.getDefaultSortedGroupList();

        assertEquals(2, sortedList.size());
        assertEquals("title2", sortedList.get(0).title);
        assertEquals("title1", sortedList.get(1).title);
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true")
    public void testShouldShowGroupByState_remoteGroupOperationsEnabled() {
        assertTrue(GroupWindowChecker.shouldShowGroupByState(GroupWindowState.IN_CURRENT_CLOSING));
        assertTrue(GroupWindowChecker.shouldShowGroupByState(GroupWindowState.HIDDEN));
        assertTrue(GroupWindowChecker.shouldShowGroupByState(GroupWindowState.IN_CURRENT));
        assertTrue(GroupWindowChecker.shouldShowGroupByState(GroupWindowState.IN_ANOTHER));
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true")
    public void testHasOtherGroups() {
        when(mTabModel.isIncognito()).thenReturn(true);
        TabGroupId groupId1 = TabGroupId.generateNew();
        when(mTabModel.getAllTabGroupIds()).thenReturn(Set.of(groupId1));
        when(mTabModel.getTabGroupTitle(groupId1)).thenReturn("title1");
        when(mTabModel.containsTabGroup(groupId1)).thenReturn(true);
        Tab tab1 = mock(Tab.class);
        when(mTabModel.getTabsInGroup(groupId1)).thenReturn(List.of(tab1));
        mSyncUtils.invalidate();

        assertFalse(mSyncUtils.hasOtherGroups(groupId1));
        assertTrue(mSyncUtils.hasOtherGroups(null));

        TabGroupId groupId2 = TabGroupId.generateNew();
        when(mTabModel.getAllTabGroupIds()).thenReturn(Set.of(groupId1, groupId2));
        when(mTabModel.getTabGroupTitle(groupId2)).thenReturn("title2");
        when(mTabModel.containsTabGroup(groupId2)).thenReturn(true);
        Tab tab2 = mock(Tab.class);
        when(mTabModel.getTabsInGroup(groupId2)).thenReturn(List.of(tab2));
        mSyncUtils.invalidate();

        assertTrue(mSyncUtils.hasOtherGroups(groupId1));
    }

    @Test
    public void testHasOtherGroups_regularModel_unsyncedLocalGroups() {
        TabGroupId groupId1 = TabGroupId.generateNew();
        when(mTabModel.getAllTabGroupIds()).thenReturn(Set.of(groupId1));
        when(mTabModel.getTabGroupTitle(groupId1)).thenReturn("title1");
        when(mTabModel.containsTabGroup(groupId1)).thenReturn(true);
        Tab tab1 = mock(Tab.class);
        when(mTabModel.getTabsInGroup(groupId1)).thenReturn(List.of(tab1));
        mSyncUtils.invalidate();

        assertFalse(mSyncUtils.hasOtherGroups(groupId1));
        assertTrue(mSyncUtils.hasOtherGroups(null));

        TabGroupId groupId2 = TabGroupId.generateNew();
        when(mTabModel.getAllTabGroupIds()).thenReturn(Set.of(groupId1, groupId2));
        when(mTabModel.getTabGroupTitle(groupId2)).thenReturn("title2");
        when(mTabModel.containsTabGroup(groupId2)).thenReturn(true);
        Tab tab2 = mock(Tab.class);
        when(mTabModel.getTabsInGroup(groupId2)).thenReturn(List.of(tab2));
        mSyncUtils.invalidate();

        assertTrue(mSyncUtils.hasOtherGroups(groupId1));
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true")
    public void testHasOtherGroups_remoteGroup_flagEnabled() {
        SavedTabGroup remoteGroup = createSavedTabGroup(null, "remoteTitle");
        remoteGroup.localId = null;
        remoteGroup.savedTabs.add(new SavedTabGroupTab());

        when(mSyncService.getAllGroupIds()).thenReturn(new String[] {"remoteId"});
        when(mSyncService.getGroup("remoteId")).thenReturn(remoteGroup);

        TabGroupId groupId1 = TabGroupId.generateNew();
        assertTrue(mSyncUtils.hasOtherGroups(null));
        assertTrue(mSyncUtils.hasOtherGroups(groupId1));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS)
    public void testHasOtherGroups_remoteGroup_flagDisabled() {
        SavedTabGroup remoteGroup = createSavedTabGroup(null, "remoteTitle");
        remoteGroup.localId = null;
        remoteGroup.savedTabs.add(new SavedTabGroupTab());

        when(mSyncService.getAllGroupIds()).thenReturn(new String[] {"remoteId"});
        when(mSyncService.getGroup("remoteId")).thenReturn(remoteGroup);

        TabGroupId groupId1 = TabGroupId.generateNew();
        assertFalse(mSyncUtils.hasOtherGroups(null));
        assertFalse(mSyncUtils.hasOtherGroups(groupId1));

        SavedTabGroup localGroup = createSavedTabGroup(groupId1, "localTitle");
        localGroup.savedTabs.add(new SavedTabGroupTab());
        when(mSyncService.getAllGroupIds()).thenReturn(new String[] {"remoteId", "localId"});
        when(mSyncService.getGroup("localId")).thenReturn(localGroup);
        when(mTabList.iterator()).thenAnswer(invocation -> List.of(mTab1).iterator());
        when(mTab1.getTabGroupId()).thenReturn(groupId1);
        mSyncUtils.invalidate();

        assertFalse(mSyncUtils.hasOtherGroups(groupId1));
        assertTrue(mSyncUtils.hasOtherGroups(null));
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true")
    public void testHasOtherGroups_closingSyncedGroup_flagEnabled() {
        TabGroupId closingGroupId = TabGroupId.generateNew();
        SavedTabGroup closingGroup = createSavedTabGroup(closingGroupId, "closingSyncedTitle");
        closingGroup.savedTabs.add(new SavedTabGroupTab());

        when(mSyncService.getAllGroupIds()).thenReturn(new String[] {"closingSyncId"});
        when(mSyncService.getGroup("closingSyncId")).thenReturn(closingGroup);
        when(mTab1.getTabGroupId()).thenReturn(closingGroupId);
        when(mTab1.isClosing()).thenReturn(true);
        when(mTabList.iterator()).thenAnswer(invocation -> List.of(mTab1).iterator());
        mSyncUtils.invalidate();

        assertTrue(mSyncUtils.hasOtherGroups(null));
        assertTrue(mSyncUtils.hasOtherGroups(TabGroupId.generateNew()));
        List<GroupWindowInfo> groups = mSyncUtils.getDefaultSortedGroupList();
        assertEquals(1, groups.size());
        assertEquals(GroupWindowState.IN_CURRENT_CLOSING, groups.get(0).groupWindowState);
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true")
    public void testGetDefaultSortedGroupList_closingLocalGroupExcluded() {
        when(mTabModel.isIncognito()).thenReturn(true);
        TabGroupId closingGroupId = TabGroupId.generateNew();
        when(mTabModel.getAllTabGroupIds()).thenReturn(Set.of(closingGroupId));
        when(mTab1.getTabGroupId()).thenReturn(closingGroupId);
        when(mTab1.isClosing()).thenReturn(true);
        when(mTabList.iterator()).thenAnswer(invocation -> List.of(mTab1).iterator());
        mSyncUtils.invalidate();

        assertFalse(mSyncUtils.hasOtherGroups(null));
        assertEquals(0, mSyncUtils.getDefaultSortedGroupList().size());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS)
    @DisableFeatures(
            ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations")
    public void testGroupClosingInAnotherWindow_remoteGroupOperationsDisabled() {
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);

        TabGroupId closingGroupId = TabGroupId.generateNew();
        SavedTabGroup closingGroup = createSavedTabGroup(closingGroupId, "closingSyncedTitle");
        closingGroup.savedTabs.add(new SavedTabGroupTab());

        when(mSyncService.getAllGroupIds()).thenReturn(new String[] {"closingSyncId"});
        when(mSyncService.getGroup("closingSyncId")).thenReturn(closingGroup);

        when(mTabList.iterator()).thenAnswer(invocation -> Collections.emptyIterator());

        when(mProfileTabWindowLookup.findWindowIdForTabGroup(eq(closingGroupId), eq(false)))
                .thenReturn(TabWindowManager.INVALID_WINDOW_ID);
        when(mProfileTabWindowLookup.findWindowIdForTabGroup(eq(closingGroupId), eq(true)))
                .thenReturn(2);

        assertEquals(GroupWindowState.IN_ANOTHER, mSyncUtils.getState(closingGroup));
        List<GroupWindowInfo> groups = mSyncUtils.getDefaultSortedGroupList();
        assertEquals(1, groups.size());
        assertEquals(GroupWindowState.IN_ANOTHER, groups.get(0).groupWindowState);
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true")
    public void testGroupClosingInAnotherWindow_remoteGroupOperationsEnabled() {
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);

        TabGroupId closingGroupId = TabGroupId.generateNew();
        SavedTabGroup closingGroup = createSavedTabGroup(closingGroupId, "staleRemoteTitle");
        closingGroup.savedTabs.add(new SavedTabGroupTab());

        when(mSyncService.getAllGroupIds()).thenReturn(new String[] {"closingSyncId"});
        when(mSyncService.getGroup("closingSyncId")).thenReturn(closingGroup);

        when(mTabList.iterator()).thenAnswer(invocation -> Collections.emptyIterator());

        when(mProfileTabWindowLookup.findWindowIdForTabGroup(eq(closingGroupId), eq(false)))
                .thenReturn(TabWindowManager.INVALID_WINDOW_ID);
        when(mProfileTabWindowLookup.findWindowIdForTabGroup(eq(closingGroupId), eq(true)))
                .thenReturn(2);

        when(mModelWindow2.getTabModelType()).thenReturn(TabModelType.STANDARD);
        when(mModelWindow2.isIncognito()).thenReturn(false);
        when(mProfileTabWindowLookup.getTabModelByWindowId(2)).thenReturn(mModelWindow2);

        when(mClosingTabInWindow2.getTabGroupId()).thenReturn(closingGroupId);
        when(mClosingTabInWindow2.isClosing()).thenReturn(true);
        when(mComprehensiveModelWindow2.iterator())
                .thenAnswer(inv -> List.of(mClosingTabInWindow2).iterator());
        when(mModelWindow2.getComprehensiveModel()).thenReturn(mComprehensiveModelWindow2);
        when(mModelWindow2.getTabsInGroup(closingGroupId)).thenReturn(Collections.emptyList());
        when(mModelWindow2.getTabGroupTitle(closingGroupId))
                .thenReturn("Live Window 2 Closing Title");
        when(mProfileTabWindowLookup.getAllTabModels())
                .thenReturn(List.of(mTabModel, mModelWindow2));
        when(mModelWindow2.getAllTabGroupIds()).thenReturn(Collections.emptySet());
        when(mModelWindow2.getTabGroupColorWithFallback(closingGroupId))
                .thenReturn(TabGroupColorId.RED);
        mSyncUtils.invalidate();

        assertEquals(GroupWindowState.HIDDEN, mSyncUtils.getState(closingGroup));

        List<GroupWindowInfo> groups = mSyncUtils.getDefaultSortedGroupList();
        assertEquals(1, groups.size());
        assertEquals(GroupWindowState.HIDDEN, groups.get(0).groupWindowState);
        assertEquals("Live Window 2 Closing Title", groups.get(0).title);
        assertEquals(TabGroupColorId.RED, groups.get(0).color);
        assertEquals(1, groups.get(0).tabCount);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS)
    @DisableFeatures(
            ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations")
    public void testHasOtherGroups_groupInHeadlessWindow_remoteDisabled_returnsTrue() {
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);

        TabGroupId groupId1 = TabGroupId.generateNew();
        SavedTabGroup headlessGroup = createSavedTabGroup(groupId1, "headlessGroupTitle");
        headlessGroup.savedTabs.add(new SavedTabGroupTab());

        when(mSyncService.getAllGroupIds()).thenReturn(new String[] {"syncId1"});
        when(mSyncService.getGroup("syncId1")).thenReturn(headlessGroup);

        when(mTabList.iterator()).thenAnswer(invocation -> Collections.emptyIterator());

        when(mProfileTabWindowLookup.findWindowIdForTabGroup(eq(groupId1), anyBoolean()))
                .thenReturn(2);
        when(mProfileTabWindowLookup.getTabModelByWindowId(2)).thenReturn(mModelWindow2);
        when(mModelWindow2.getTabModelType()).thenReturn(TabModelType.HEADLESS);
        when(mModelWindow2.containsTabGroup(groupId1)).thenReturn(true);

        assertEquals(GroupWindowState.IN_ANOTHER, mSyncUtils.getState(headlessGroup));
        assertTrue(mSyncUtils.hasOtherGroups(null));
        assertTrue(mSyncUtils.hasOtherGroups(TabGroupId.generateNew()));
        assertFalse(mSyncUtils.hasOtherGroups(groupId1));
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true")
    public void testHasOtherGroups_groupInHeadlessWindow_remoteEnabled_returnsTrue() {
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);

        TabGroupId groupId1 = TabGroupId.generateNew();
        SavedTabGroup headlessGroup = createSavedTabGroup(groupId1, "headlessGroupTitle");
        headlessGroup.savedTabs.add(new SavedTabGroupTab());

        when(mSyncService.getAllGroupIds()).thenReturn(new String[] {"syncId1"});
        when(mSyncService.getGroup("syncId1")).thenReturn(headlessGroup);

        when(mTabList.iterator()).thenAnswer(invocation -> Collections.emptyIterator());

        when(mProfileTabWindowLookup.findWindowIdForTabGroup(eq(groupId1), anyBoolean()))
                .thenReturn(2);
        when(mProfileTabWindowLookup.getTabModelByWindowId(2)).thenReturn(mModelWindow2);
        when(mModelWindow2.getTabModelType()).thenReturn(TabModelType.HEADLESS);
        when(mModelWindow2.containsTabGroup(groupId1)).thenReturn(true);

        assertEquals(GroupWindowState.IN_ANOTHER, mSyncUtils.getState(headlessGroup));
        assertTrue(mSyncUtils.hasOtherGroups(null));
        assertTrue(mSyncUtils.hasOtherGroups(TabGroupId.generateNew()));
        assertFalse(mSyncUtils.hasOtherGroups(groupId1));
    }

    @Test
    public void testFromSavedTabGroup() {
        TabGroupId groupId = TabGroupId.generateNew();
        SavedTabGroup group = createSavedTabGroup(groupId, "Test Group");
        group.collaborationId = "collab-1";
        group.archivalTimeMs = 12345L;
        group.savedTabs.add(new SavedTabGroupTab());

        List<Tab> tabList = List.of(mTab1);
        when(mTabList.iterator()).thenAnswer(invocation -> tabList.iterator());
        when(mTab1.getTabGroupId()).thenReturn(groupId);
        mSyncUtils.invalidate();

        GroupWindowInfo info = mSyncUtils.fromSavedTabGroup(group);
        assertEquals(GroupWindowState.IN_CURRENT, info.groupWindowState);
        assertEquals("collab-1", info.collaborationId);
        assertTrue(info.isArchived);
        assertEquals("Test Group", info.title);
    }

    @Test
    public void testInvalidate_rebuildsSnapshot() {
        TabGroupId groupId = TabGroupId.generateNew();
        SavedTabGroup group = createSavedTabGroup(groupId, "title1");
        group.localId = new LocalTabGroupId(groupId);
        group.savedTabs.add(new SavedTabGroupTab());

        when(mSyncService.getAllGroupIds()).thenReturn(new String[] {"id1"});
        when(mSyncService.getGroup("id1")).thenReturn(group);

        List<Tab> tabList = List.of(mTab1);
        when(mTabList.iterator()).thenAnswer(invocation -> tabList.iterator());
        when(mTab1.getTabGroupId()).thenReturn(groupId);
        when(mTab1.isClosing()).thenReturn(false);

        mSyncUtils.invalidate();
        assertEquals(GroupWindowState.IN_CURRENT, mSyncUtils.getState(group));

        // Tab becomes closing in model
        when(mTab1.isClosing()).thenReturn(true);
        // Before invalidate, snapshot still has active group ID
        assertEquals(GroupWindowState.IN_CURRENT, mSyncUtils.getState(group));

        // After invalidate, snapshot is rebuilt reflecting IN_CURRENT_CLOSING
        mSyncUtils.invalidate();
        assertEquals(GroupWindowState.IN_CURRENT_CLOSING, mSyncUtils.getState(group));
    }

    @Test
    public void testGetSortedGroupList_activeTabsExcludeClosingTabs() {
        TabGroupId localGroupId = TabGroupId.generateNew();
        Tab activeTab = mock(Tab.class);
        when(activeTab.getTabGroupId()).thenReturn(localGroupId);
        when(activeTab.isClosing()).thenReturn(false);

        Tab closingTab = mock(Tab.class);
        when(closingTab.getTabGroupId()).thenReturn(localGroupId);
        when(closingTab.isClosing()).thenReturn(true);

        when(mSyncService.getAllGroupIds()).thenReturn(new String[0]);
        when(mTabModel.getAllTabGroupIds()).thenReturn(Set.of(localGroupId));
        when(mTabModel.containsTabGroup(localGroupId)).thenReturn(true);
        when(mTabModel.getTabGroupTitle(localGroupId)).thenReturn("Local Group");

        List<Tab> comprehensiveTabs = List.of(activeTab, closingTab);
        when(mTabList.iterator()).thenAnswer(invocation -> comprehensiveTabs.iterator());

        mSyncUtils.invalidate();

        List<GroupWindowInfo> sortedList =
                mSyncUtils.getSortedGroupList(
                        this::tabGroupSelectionPredicate,
                        (g1, g2) -> g1.title.compareToIgnoreCase(g2.title));

        assertEquals(1, sortedList.size());
        assertEquals(1, sortedList.get(0).tabCount);
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true")
    public void testFromSavedTabGroup_closingInAnotherWindow_withLookupStubbed() {
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);

        TabGroupId closingGroupId = TabGroupId.generateNew();
        SavedTabGroup closingGroup = createSavedTabGroup(closingGroupId, "staleRemoteTitle");
        closingGroup.color = TabGroupColorId.BLUE;
        closingGroup.localId = new LocalTabGroupId(closingGroupId);
        closingGroup.savedTabs.add(new SavedTabGroupTab());

        when(mProfileTabWindowLookup.findWindowIdForTabGroup(closingGroupId, true)).thenReturn(1);
        when(mProfileTabWindowLookup.getTabModelByWindowId(1)).thenReturn(mModelWindow2);
        when(mProfileTabWindowLookup.getAllTabModels())
                .thenReturn(List.of(mTabModel, mModelWindow2));
        when(mClosingTabInWindow2.getTabGroupId()).thenReturn(closingGroupId);
        when(mClosingTabInWindow2.isClosing()).thenReturn(true);
        when(mComprehensiveModelWindow2.iterator())
                .thenAnswer(inv -> List.of(mClosingTabInWindow2).iterator());
        when(mModelWindow2.getComprehensiveModel()).thenReturn(mComprehensiveModelWindow2);
        when(mModelWindow2.getAllTabGroupIds()).thenReturn(Collections.emptySet());

        when(mModelWindow2.getTabGroupTitle(closingGroupId))
                .thenReturn("Live Window 2 Closing Title");
        when(mModelWindow2.getTabGroupColorWithFallback(closingGroupId))
                .thenReturn(TabGroupColorId.RED);
        mSyncUtils.invalidate();

        GroupWindowInfo info = mSyncUtils.fromSavedTabGroup(closingGroup);
        assertEquals(GroupWindowState.HIDDEN, info.groupWindowState);
        assertEquals("Live Window 2 Closing Title", info.title);
        assertEquals(TabGroupColorId.RED, info.color);
        assertEquals(1, info.tabCount);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS)
    public void testNullProfile_doesNotQueryOtherWindows() {
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);

        TabGroupId currentGroup = TabGroupId.generateNew();
        when(mTabModel.getProfile()).thenReturn(null);
        when(mTabModel.getAllTabGroupIds()).thenReturn(Set.of(currentGroup));
        when(mTabModel.getTabGroupTitle(currentGroup)).thenReturn("Current");
        when(mTab1.getTabGroupId()).thenReturn(currentGroup);
        when(mTabList.iterator()).thenAnswer(_ -> List.of(mTab1).iterator());

        GroupWindowChecker checker =
                new GroupWindowChecker(mContext, /* syncService= */ null, mTabModel);
        List<GroupWindowInfo> groups = checker.getDefaultSortedGroupList();
        assertEquals(1, groups.size());
        assertEquals(currentGroup, groups.get(0).localId);
        assertEquals(GroupWindowState.IN_CURRENT, groups.get(0).groupWindowState);
        assertEquals(GroupWindowState.IN_ANOTHER, checker.getState(TabGroupId.generateNew()));
        verify(mTabWindowManager, never()).forProfile(any());
    }
}
