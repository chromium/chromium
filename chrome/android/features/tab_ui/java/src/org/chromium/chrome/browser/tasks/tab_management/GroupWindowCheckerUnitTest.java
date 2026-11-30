// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.mock;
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
import org.chromium.base.Token;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelType;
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

    @Mock private TabGroupSyncService mSyncService;
    @Mock private TabModel mTabModel;
    @Spy private TabList mTabList;
    @Mock private Tab mTab1;
    @Mock private TabWindowManager mTabWindowManager;
    @Mock private TabModelSelector mSelectorWindow2;
    @Mock private TabModel mModelWindow2;
    @Mock private Tab mClosingTabInWindow2;
    @Mock private TabList mComprehensiveModelWindow2;
    private Context mContext;
    private GroupWindowChecker mSyncUtils;

    @Before
    public void setUp() {
        mContext = ContextUtils.getApplicationContext();
        when(mTabModel.getComprehensiveModel()).thenReturn(mTabList);
        when(mTabList.iterator()).thenAnswer(invocation -> Collections.emptyIterator());
        when(mSyncService.getAllGroupIds()).thenReturn(new String[0]);

        mSyncUtils = new GroupWindowChecker(mContext, mSyncService, mTabModel);
    }

    @Test
    public void testGetSortedGroupList() {
        Token token1 = Token.createRandom();
        Token token2 = Token.createRandom();

        SavedTabGroup group1 = createSavedTabGroup(token1, "title1");
        SavedTabGroup group2 = createSavedTabGroup(token2, "title2");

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
        Token token1 = Token.createRandom();
        Token token2 = Token.createRandom();

        SavedTabGroup group1 = createSavedTabGroup(token1, "title1");
        SavedTabGroup group2 = createSavedTabGroup(token2, "title2");

        group1.localId = new LocalTabGroupId(TabGroupId.fromRawToken(token1));
        group2.localId = new LocalTabGroupId(TabGroupId.fromRawToken(token2));
        group1.savedTabs.add(new SavedTabGroupTab());
        group2.savedTabs.add(new SavedTabGroupTab());

        when(mSyncService.getAllGroupIds()).thenReturn(new String[] {"id1", "id2"});
        when(mSyncService.getGroup("id1")).thenReturn(group1);
        when(mSyncService.getGroup("id2")).thenReturn(group2);
        List<Tab> tabList = List.of(mTab1);
        when(mTabList.iterator()).thenAnswer(invocation -> tabList.iterator());
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(token1));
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
        Token localGroupId = Token.createRandom();
        when(mSyncService.getAllGroupIds()).thenReturn(new String[0]);
        when(mTabModel.getAllTabGroupIds())
                .thenReturn(Set.of(TabGroupId.fromRawToken(localGroupId)));
        when(mTabModel.containsTabGroup(TabGroupId.fromOptionalToken(localGroupId)))
                .thenReturn(true);
        when(mTabModel.getTabGroupTitle(TabGroupId.fromRawToken(localGroupId)))
                .thenReturn("Local Group");
        when(mTabModel.getTabsInGroup(TabGroupId.fromOptionalToken(localGroupId)))
                .thenReturn(List.of());

        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(localGroupId));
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
        Token groupId = Token.createRandom();
        SavedTabGroup group = createSavedTabGroup(groupId, "Sync Title");
        group.localId = new LocalTabGroupId(TabGroupId.fromRawToken(groupId));
        group.savedTabs.add(new SavedTabGroupTab());

        when(mSyncService.getAllGroupIds()).thenReturn(new String[] {"sync1"});
        when(mSyncService.getGroup("sync1")).thenReturn(group);

        when(mTabModel.getAllTabGroupIds()).thenReturn(Set.of(TabGroupId.fromRawToken(groupId)));
        when(mTabModel.containsTabGroup(TabGroupId.fromOptionalToken(groupId))).thenReturn(true);
        when(mTabModel.getTabGroupTitle(TabGroupId.fromRawToken(groupId)))
                .thenReturn("Local Title");
        when(mTabModel.getTabsInGroup(TabGroupId.fromOptionalToken(groupId))).thenReturn(List.of());

        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));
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
        Token token = Token.createRandom();
        SavedTabGroup group = createSavedTabGroup(token, "title1");
        group.localId = new LocalTabGroupId(TabGroupId.fromRawToken(token));

        List<Tab> tabList = List.of(mTab1);
        when(mTabList.iterator()).thenAnswer(invocation -> tabList.iterator());
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(token));
        mSyncUtils.invalidate();

        @GroupWindowState int state = mSyncUtils.getState(group);
        assertEquals(GroupWindowState.IN_CURRENT, state);
    }

    @Test
    public void testGetState_InCurrentClosing() {
        Token token = Token.createRandom();
        SavedTabGroup group = createSavedTabGroup(token, "title1");
        List<Tab> tabList = List.of(mTab1);
        when(mTabList.iterator()).thenAnswer(invocation -> tabList.iterator());
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(token));
        when(mTab1.isClosing()).thenReturn(true);
        mSyncUtils.invalidate();

        @GroupWindowState int state = mSyncUtils.getState(group);
        assertEquals(GroupWindowState.IN_CURRENT_CLOSING, state);
    }

    @Test
    public void testGetState_InAnother() {
        Token token = Token.createRandom();
        SavedTabGroup group = createSavedTabGroup(token, "title1");

        List<Tab> tabList = List.of(mTab1);
        when(mTabList.iterator()).thenAnswer(invocation -> tabList.iterator());
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromRawToken(new Token(200L, 1L)));
        mSyncUtils.invalidate();

        @GroupWindowState int state = mSyncUtils.getState(group);
        assertEquals(GroupWindowState.IN_ANOTHER, state);
    }

    @Test
    public void testGetState_HeadlessWindow() {
        TabWindowManager tabWindowManager = mock(TabWindowManager.class);
        TabWindowManagerSingleton.setTabWindowManagerForTesting(tabWindowManager);

        Token token = Token.createRandom();
        SavedTabGroup group = createSavedTabGroup(token, "title1");

        List<Tab> tabList = List.of(mTab1);
        when(mTabList.iterator()).thenAnswer(invocation -> tabList.iterator());
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromRawToken(new Token(200L, 1L)));

        when(tabWindowManager.findWindowIdForTabGroup(
                        eq(TabGroupId.fromRawToken(token)), anyBoolean()))
                .thenReturn(1);
        TabModelSelector selector = mock(TabModelSelector.class);
        TabModel headlessModel = mock(TabModel.class);
        when(headlessModel.getTabModelType()).thenReturn(TabModelType.HEADLESS);
        when(headlessModel.containsTabGroup(TabGroupId.fromOptionalToken(token))).thenReturn(true);
        when(selector.getModel(false)).thenReturn(headlessModel);
        when(tabWindowManager.getTabModelSelectorById(1)).thenReturn(selector);
        mSyncUtils.invalidate();

        @GroupWindowState int state = mSyncUtils.getState(group);
        assertEquals(GroupWindowState.IN_ANOTHER, state);
    }

    @Test
    public void testGetState_Token_inCurrent() {
        Token token = Token.createRandom();
        List<Tab> tabList = List.of(mTab1);
        when(mTabList.iterator()).thenAnswer(invocation -> tabList.iterator());
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(token));
        when(mTab1.isClosing()).thenReturn(false);
        mSyncUtils.invalidate();

        @GroupWindowState int state = mSyncUtils.getState(token);
        assertEquals(GroupWindowState.IN_CURRENT, state);
    }

    @Test
    public void testGetState_Token_inCurrentClosing() {
        Token token = Token.createRandom();
        List<Tab> tabList = List.of(mTab1);
        when(mTabList.iterator()).thenAnswer(invocation -> tabList.iterator());
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(token));
        when(mTab1.isClosing()).thenReturn(true);
        mSyncUtils.invalidate();

        @GroupWindowState int state = mSyncUtils.getState(token);
        assertEquals(GroupWindowState.IN_CURRENT_CLOSING, state);
    }

    @Test
    public void testGetState_Token_inAnother() {
        Token token = Token.createRandom();
        List<Tab> tabList = List.of(mTab1);
        when(mTabList.iterator()).thenAnswer(invocation -> tabList.iterator());
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.generateNew());
        mSyncUtils.invalidate();

        @GroupWindowState int state = mSyncUtils.getState(token);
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
    public void testGetState_Token_headlessWindow() {
        TabWindowManager tabWindowManager = mock(TabWindowManager.class);
        TabWindowManagerSingleton.setTabWindowManagerForTesting(tabWindowManager);

        Token token = Token.createRandom();
        List<Tab> tabList = List.of(mTab1);
        when(mTabList.iterator()).thenAnswer(invocation -> tabList.iterator());
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.generateNew());

        when(tabWindowManager.findWindowIdForTabGroup(
                        eq(TabGroupId.fromRawToken(token)), anyBoolean()))
                .thenReturn(1);
        TabModelSelector selector = mock(TabModelSelector.class);
        TabModel headlessModel = mock(TabModel.class);
        when(headlessModel.getTabModelType()).thenReturn(TabModelType.HEADLESS);
        when(headlessModel.containsTabGroup(TabGroupId.fromOptionalToken(token))).thenReturn(true);
        when(selector.getModel(false)).thenReturn(headlessModel);
        when(tabWindowManager.getTabModelSelectorById(1)).thenReturn(selector);
        mSyncUtils.invalidate();

        @GroupWindowState int state = mSyncUtils.getState(token);
        assertEquals(GroupWindowState.IN_ANOTHER, state);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS)
    public void testGetSortedGroupList_incognitoMultiWindow() {
        TabWindowManager tabWindowManager = mock(TabWindowManager.class);
        TabWindowManagerSingleton.setTabWindowManagerForTesting(tabWindowManager);

        when(mTabModel.isIncognito()).thenReturn(true);
        TabGroupId group1 = TabGroupId.generateNew();
        Token group2 = Token.createRandom();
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
        when(otherIncognitoModel.getAllTabGroupIds())
                .thenReturn(Set.of(TabGroupId.fromRawToken(group2)));
        when(otherIncognitoModel.getTabGroupTitle(TabGroupId.fromRawToken(group2)))
                .thenReturn("Incognito Group 2");
        when(otherIncognitoModel.getTabsInGroup(TabGroupId.fromOptionalToken(group2)))
                .thenReturn(List.of());
        when(otherIncognitoModel.containsTabGroup(TabGroupId.fromOptionalToken(group2)))
                .thenReturn(true);

        TabModelSelector selector1 = mock(TabModelSelector.class);
        when(selector1.getModel(true)).thenReturn(mTabModel);
        TabModelSelector selector2 = mock(TabModelSelector.class);
        when(selector2.getModel(true)).thenReturn(otherIncognitoModel);
        when(tabWindowManager.getAllTabModelSelectors()).thenReturn(List.of(selector1, selector2));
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
        TabWindowManager tabWindowManager = mock(TabWindowManager.class);
        TabWindowManagerSingleton.setTabWindowManagerForTesting(tabWindowManager);

        when(mTabModel.isIncognito()).thenReturn(true);
        TabGroupId group1 = TabGroupId.generateNew();
        Token group2 = Token.createRandom();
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
        when(otherIncognitoModel.getAllTabGroupIds())
                .thenReturn(Set.of(TabGroupId.fromRawToken(group2)));
        when(otherIncognitoModel.getTabGroupTitle(TabGroupId.fromRawToken(group2)))
                .thenReturn("Incognito Group 2");
        when(otherIncognitoModel.getTabsInGroup(TabGroupId.fromOptionalToken(group2)))
                .thenReturn(List.of());
        when(otherIncognitoModel.containsTabGroup(TabGroupId.fromOptionalToken(group2)))
                .thenReturn(true);

        TabModelSelector selector1 = mock(TabModelSelector.class);
        when(selector1.getModel(true)).thenReturn(mTabModel);
        TabModelSelector selector2 = mock(TabModelSelector.class);
        when(selector2.getModel(true)).thenReturn(otherIncognitoModel);
        when(tabWindowManager.getAllTabModelSelectors()).thenReturn(List.of(selector1, selector2));
        mSyncUtils.invalidate();

        List<GroupWindowInfo> sortedList =
                mSyncUtils.getSortedGroupList(
                        state -> true, (g1, g2) -> g1.title.compareToIgnoreCase(g2.title));

        assertEquals(1, sortedList.size());
        assertEquals("Incognito Group 1", sortedList.get(0).title);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS)
    public void testGetSortedGroupList_incognitoSingleWindow_emptyWindowManager() {
        TabWindowManager tabWindowManager = mock(TabWindowManager.class);
        TabWindowManagerSingleton.setTabWindowManagerForTesting(tabWindowManager);

        when(mTabModel.isIncognito()).thenReturn(true);
        TabGroupId group1 = TabGroupId.generateNew();
        when(mTabModel.getAllTabGroupIds()).thenReturn(Set.of(group1));
        when(mTabModel.getTabGroupTitle(group1)).thenReturn("Incognito Group 1");
        when(mTabModel.containsTabGroup(group1)).thenReturn(true);
        when(mTabModel.getTabsInGroup(group1)).thenReturn(List.of());
        when(mTab1.getTabGroupId()).thenReturn(group1);
        List<Tab> tabList1 = List.of(mTab1);
        when(mTabList.iterator()).thenAnswer(invocation -> tabList1.iterator());

        when(tabWindowManager.getAllTabModelSelectors()).thenReturn(List.of());
        mSyncUtils.invalidate();

        List<GroupWindowInfo> sortedList =
                mSyncUtils.getSortedGroupList(
                        state -> true, (g1, g2) -> g1.title.compareToIgnoreCase(g2.title));

        assertEquals(1, sortedList.size());
        assertEquals("Incognito Group 1", sortedList.get(0).title);
    }

    private SavedTabGroup createSavedTabGroup(Token token, String title) {
        SavedTabGroup tabGroup = new SavedTabGroup();
        tabGroup.syncId = "sync_" + title;
        tabGroup.localId =
                token != null ? new LocalTabGroupId(TabGroupId.fromRawToken(token)) : null;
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
        Token token1 = Token.createRandom();
        Token token2 = Token.createRandom();

        SavedTabGroup group1 = createSavedTabGroup(token1, "title1");
        group1.updateTimeMs = 100L;
        SavedTabGroup group2 = createSavedTabGroup(token2, "title2");
        group2.updateTimeMs = 200L;

        group1.localId = new LocalTabGroupId(TabGroupId.fromRawToken(token1));
        group2.localId = new LocalTabGroupId(TabGroupId.fromRawToken(token2));
        group1.savedTabs.add(new SavedTabGroupTab());
        group2.savedTabs.add(new SavedTabGroupTab());

        when(mSyncService.getAllGroupIds()).thenReturn(new String[] {"id1", "id2"});
        when(mSyncService.getGroup("id1")).thenReturn(group1);
        when(mSyncService.getGroup("id2")).thenReturn(group2);

        Tab tab2 = mock(Tab.class);
        when(tab2.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(token2));
        List<Tab> tabList = List.of(mTab1, tab2);
        when(mTabList.iterator()).thenAnswer(invocation -> tabList.iterator());
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(token1));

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
        Token token1 = Token.createRandom();
        when(mTabModel.getAllTabGroupIds()).thenReturn(Set.of(TabGroupId.fromRawToken(token1)));
        when(mTabModel.getTabGroupTitle(TabGroupId.fromRawToken(token1))).thenReturn("title1");
        when(mTabModel.containsTabGroup(TabGroupId.fromOptionalToken(token1))).thenReturn(true);
        Tab tab1 = mock(Tab.class);
        when(mTabModel.getTabsInGroup(TabGroupId.fromOptionalToken(token1)))
                .thenReturn(List.of(tab1));
        mSyncUtils.invalidate();

        assertFalse(mSyncUtils.hasOtherGroups(token1));
        assertTrue(mSyncUtils.hasOtherGroups(null));

        Token token2 = Token.createRandom();
        when(mTabModel.getAllTabGroupIds())
                .thenReturn(
                        Set.of(TabGroupId.fromRawToken(token1), TabGroupId.fromRawToken(token2)));
        when(mTabModel.getTabGroupTitle(TabGroupId.fromRawToken(token2))).thenReturn("title2");
        when(mTabModel.containsTabGroup(TabGroupId.fromOptionalToken(token2))).thenReturn(true);
        Tab tab2 = mock(Tab.class);
        when(mTabModel.getTabsInGroup(TabGroupId.fromOptionalToken(token2)))
                .thenReturn(List.of(tab2));
        mSyncUtils.invalidate();

        assertTrue(mSyncUtils.hasOtherGroups(token1));
    }

    @Test
    public void testHasOtherGroups_regularModel_unsyncedLocalGroups() {
        Token token1 = Token.createRandom();
        when(mTabModel.getAllTabGroupIds()).thenReturn(Set.of(TabGroupId.fromRawToken(token1)));
        when(mTabModel.getTabGroupTitle(TabGroupId.fromRawToken(token1))).thenReturn("title1");
        when(mTabModel.containsTabGroup(TabGroupId.fromOptionalToken(token1))).thenReturn(true);
        Tab tab1 = mock(Tab.class);
        when(mTabModel.getTabsInGroup(TabGroupId.fromOptionalToken(token1)))
                .thenReturn(List.of(tab1));
        mSyncUtils.invalidate();

        assertFalse(mSyncUtils.hasOtherGroups(token1));
        assertTrue(mSyncUtils.hasOtherGroups(null));

        Token token2 = Token.createRandom();
        when(mTabModel.getAllTabGroupIds())
                .thenReturn(
                        Set.of(TabGroupId.fromRawToken(token1), TabGroupId.fromRawToken(token2)));
        when(mTabModel.getTabGroupTitle(TabGroupId.fromRawToken(token2))).thenReturn("title2");
        when(mTabModel.containsTabGroup(TabGroupId.fromOptionalToken(token2))).thenReturn(true);
        Tab tab2 = mock(Tab.class);
        when(mTabModel.getTabsInGroup(TabGroupId.fromOptionalToken(token2)))
                .thenReturn(List.of(tab2));
        mSyncUtils.invalidate();

        assertTrue(mSyncUtils.hasOtherGroups(token1));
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

        Token token1 = Token.createRandom();
        assertTrue(mSyncUtils.hasOtherGroups(null));
        assertTrue(mSyncUtils.hasOtherGroups(token1));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS)
    public void testHasOtherGroups_remoteGroup_flagDisabled() {
        SavedTabGroup remoteGroup = createSavedTabGroup(null, "remoteTitle");
        remoteGroup.localId = null;
        remoteGroup.savedTabs.add(new SavedTabGroupTab());

        when(mSyncService.getAllGroupIds()).thenReturn(new String[] {"remoteId"});
        when(mSyncService.getGroup("remoteId")).thenReturn(remoteGroup);

        Token token1 = Token.createRandom();
        assertFalse(mSyncUtils.hasOtherGroups(null));
        assertFalse(mSyncUtils.hasOtherGroups(token1));

        SavedTabGroup localGroup = createSavedTabGroup(token1, "localTitle");
        localGroup.savedTabs.add(new SavedTabGroupTab());
        when(mSyncService.getAllGroupIds()).thenReturn(new String[] {"remoteId", "localId"});
        when(mSyncService.getGroup("localId")).thenReturn(localGroup);
        when(mTabList.iterator()).thenAnswer(invocation -> List.of(mTab1).iterator());
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(token1));
        mSyncUtils.invalidate();

        assertFalse(mSyncUtils.hasOtherGroups(token1));
        assertTrue(mSyncUtils.hasOtherGroups(null));
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true")
    public void testHasOtherGroups_closingSyncedGroup_flagEnabled() {
        Token closingToken = Token.createRandom();
        SavedTabGroup closingGroup = createSavedTabGroup(closingToken, "closingSyncedTitle");
        closingGroup.savedTabs.add(new SavedTabGroupTab());

        when(mSyncService.getAllGroupIds()).thenReturn(new String[] {"closingSyncId"});
        when(mSyncService.getGroup("closingSyncId")).thenReturn(closingGroup);
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(closingToken));
        when(mTab1.isClosing()).thenReturn(true);
        when(mTabList.iterator()).thenAnswer(invocation -> List.of(mTab1).iterator());
        mSyncUtils.invalidate();

        assertTrue(mSyncUtils.hasOtherGroups(null));
        assertTrue(mSyncUtils.hasOtherGroups(Token.createRandom()));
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

        Token closingToken = Token.createRandom();
        SavedTabGroup closingGroup = createSavedTabGroup(closingToken, "closingSyncedTitle");
        closingGroup.savedTabs.add(new SavedTabGroupTab());

        when(mSyncService.getAllGroupIds()).thenReturn(new String[] {"closingSyncId"});
        when(mSyncService.getGroup("closingSyncId")).thenReturn(closingGroup);

        when(mTabList.iterator()).thenAnswer(invocation -> Collections.emptyIterator());

        when(mTabWindowManager.findWindowIdForTabGroup(
                        eq(TabGroupId.fromRawToken(closingToken)), eq(false)))
                .thenReturn(TabWindowManager.INVALID_WINDOW_ID);
        when(mTabWindowManager.findWindowIdForTabGroup(
                        eq(TabGroupId.fromRawToken(closingToken)), eq(true)))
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

        Token closingToken = Token.createRandom();
        SavedTabGroup closingGroup = createSavedTabGroup(closingToken, "staleRemoteTitle");
        closingGroup.savedTabs.add(new SavedTabGroupTab());

        when(mSyncService.getAllGroupIds()).thenReturn(new String[] {"closingSyncId"});
        when(mSyncService.getGroup("closingSyncId")).thenReturn(closingGroup);

        when(mTabList.iterator()).thenAnswer(invocation -> Collections.emptyIterator());

        when(mTabWindowManager.findWindowIdForTabGroup(
                        eq(TabGroupId.fromRawToken(closingToken)), eq(false)))
                .thenReturn(TabWindowManager.INVALID_WINDOW_ID);
        when(mTabWindowManager.findWindowIdForTabGroup(
                        eq(TabGroupId.fromRawToken(closingToken)), eq(true)))
                .thenReturn(2);

        when(mModelWindow2.getTabModelType()).thenReturn(TabModelType.STANDARD);
        when(mModelWindow2.isIncognito()).thenReturn(false);
        when(mSelectorWindow2.getModel(false)).thenReturn(mModelWindow2);
        when(mTabWindowManager.getTabModelSelectorById(2)).thenReturn(mSelectorWindow2);

        when(mClosingTabInWindow2.getTabGroupId())
                .thenReturn(TabGroupId.fromOptionalToken(closingToken));
        when(mClosingTabInWindow2.isClosing()).thenReturn(true);
        when(mComprehensiveModelWindow2.iterator())
                .thenAnswer(inv -> List.of(mClosingTabInWindow2).iterator());
        when(mModelWindow2.getComprehensiveModel()).thenReturn(mComprehensiveModelWindow2);
        when(mModelWindow2.getTabsInGroup(TabGroupId.fromOptionalToken(closingToken)))
                .thenReturn(Collections.emptyList());
        when(mModelWindow2.getTabGroupTitle(TabGroupId.fromRawToken(closingToken)))
                .thenReturn("Live Window 2 Closing Title");
        TabModelSelector selectorWindow1 = mock(TabModelSelector.class);
        when(selectorWindow1.getModel(false)).thenReturn(mTabModel);
        when(mTabWindowManager.getAllTabModelSelectors())
                .thenReturn(List.of(selectorWindow1, mSelectorWindow2));
        when(mModelWindow2.getAllTabGroupIds()).thenReturn(Collections.emptySet());
        when(mModelWindow2.getTabGroupColorWithFallback(TabGroupId.fromRawToken(closingToken)))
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

        Token token1 = Token.createRandom();
        SavedTabGroup headlessGroup = createSavedTabGroup(token1, "headlessGroupTitle");
        headlessGroup.savedTabs.add(new SavedTabGroupTab());

        when(mSyncService.getAllGroupIds()).thenReturn(new String[] {"syncId1"});
        when(mSyncService.getGroup("syncId1")).thenReturn(headlessGroup);

        when(mTabList.iterator()).thenAnswer(invocation -> Collections.emptyIterator());

        when(mTabWindowManager.findWindowIdForTabGroup(
                        eq(TabGroupId.fromRawToken(token1)), anyBoolean()))
                .thenReturn(2);
        when(mTabWindowManager.getTabModelSelectorById(2)).thenReturn(mSelectorWindow2);
        when(mSelectorWindow2.getModel(false)).thenReturn(mModelWindow2);
        when(mModelWindow2.getTabModelType()).thenReturn(TabModelType.HEADLESS);
        when(mModelWindow2.containsTabGroup(TabGroupId.fromOptionalToken(token1))).thenReturn(true);

        assertEquals(GroupWindowState.IN_ANOTHER, mSyncUtils.getState(headlessGroup));
        assertTrue(mSyncUtils.hasOtherGroups(null));
        assertTrue(mSyncUtils.hasOtherGroups(Token.createRandom()));
        assertFalse(mSyncUtils.hasOtherGroups(token1));
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true")
    public void testHasOtherGroups_groupInHeadlessWindow_remoteEnabled_returnsTrue() {
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);

        Token token1 = Token.createRandom();
        SavedTabGroup headlessGroup = createSavedTabGroup(token1, "headlessGroupTitle");
        headlessGroup.savedTabs.add(new SavedTabGroupTab());

        when(mSyncService.getAllGroupIds()).thenReturn(new String[] {"syncId1"});
        when(mSyncService.getGroup("syncId1")).thenReturn(headlessGroup);

        when(mTabList.iterator()).thenAnswer(invocation -> Collections.emptyIterator());

        when(mTabWindowManager.findWindowIdForTabGroup(
                        eq(TabGroupId.fromRawToken(token1)), anyBoolean()))
                .thenReturn(2);
        when(mTabWindowManager.getTabModelSelectorById(2)).thenReturn(mSelectorWindow2);
        when(mSelectorWindow2.getModel(false)).thenReturn(mModelWindow2);
        when(mModelWindow2.getTabModelType()).thenReturn(TabModelType.HEADLESS);
        when(mModelWindow2.containsTabGroup(TabGroupId.fromOptionalToken(token1))).thenReturn(true);

        assertEquals(GroupWindowState.IN_ANOTHER, mSyncUtils.getState(headlessGroup));
        assertTrue(mSyncUtils.hasOtherGroups(null));
        assertTrue(mSyncUtils.hasOtherGroups(Token.createRandom()));
        assertFalse(mSyncUtils.hasOtherGroups(token1));
    }

    @Test
    public void testFromSavedTabGroup() {
        Token token = Token.createRandom();
        SavedTabGroup group = createSavedTabGroup(token, "Test Group");
        group.collaborationId = "collab-1";
        group.archivalTimeMs = 12345L;
        group.savedTabs.add(new SavedTabGroupTab());

        List<Tab> tabList = List.of(mTab1);
        when(mTabList.iterator()).thenAnswer(invocation -> tabList.iterator());
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(token));
        mSyncUtils.invalidate();

        GroupWindowInfo info = mSyncUtils.fromSavedTabGroup(group);
        assertEquals(GroupWindowState.IN_CURRENT, info.groupWindowState);
        assertEquals("collab-1", info.collaborationId);
        assertTrue(info.isArchived);
        assertEquals("Test Group", info.title);
    }

    @Test
    public void testInvalidate_rebuildsSnapshot() {
        Token token = Token.createRandom();
        SavedTabGroup group = createSavedTabGroup(token, "title1");
        group.localId = new LocalTabGroupId(TabGroupId.fromRawToken(token));
        group.savedTabs.add(new SavedTabGroupTab());

        when(mSyncService.getAllGroupIds()).thenReturn(new String[] {"id1"});
        when(mSyncService.getGroup("id1")).thenReturn(group);

        List<Tab> tabList = List.of(mTab1);
        when(mTabList.iterator()).thenAnswer(invocation -> tabList.iterator());
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(token));
        when(mTab1.isClosing()).thenReturn(false);

        mSyncUtils.invalidate();
        assertEquals(GroupWindowState.IN_CURRENT, mSyncUtils.getState(group));

        // Tab becomes closing in model
        when(mTab1.isClosing()).thenReturn(true);
        // Before invalidate, snapshot still has active token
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
    public void testFromSavedTabGroup_closingInAnotherWindow_withSelectorsStubbed() {
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);

        Token closingToken = Token.createRandom();
        SavedTabGroup closingGroup = createSavedTabGroup(closingToken, "staleRemoteTitle");
        closingGroup.color = TabGroupColorId.BLUE;
        closingGroup.localId = new LocalTabGroupId(TabGroupId.fromRawToken(closingToken));
        closingGroup.savedTabs.add(new SavedTabGroupTab());

        when(mTabWindowManager.findWindowIdForTabGroup(TabGroupId.fromRawToken(closingToken), true))
                .thenReturn(1);
        TabModelSelector selectorWindow2 = mock(TabModelSelector.class);
        when(mTabWindowManager.getTabModelSelectorById(1)).thenReturn(selectorWindow2);
        when(selectorWindow2.getModel(false)).thenReturn(mModelWindow2);
        TabModelSelector selectorWindow1 = mock(TabModelSelector.class);
        when(selectorWindow1.getModel(false)).thenReturn(mTabModel);
        when(mTabWindowManager.getAllTabModelSelectors())
                .thenReturn(List.of(selectorWindow1, selectorWindow2));
        when(mClosingTabInWindow2.getTabGroupId())
                .thenReturn(TabGroupId.fromOptionalToken(closingToken));
        when(mClosingTabInWindow2.isClosing()).thenReturn(true);
        when(mComprehensiveModelWindow2.iterator())
                .thenAnswer(inv -> List.of(mClosingTabInWindow2).iterator());
        when(mModelWindow2.getComprehensiveModel()).thenReturn(mComprehensiveModelWindow2);
        when(mModelWindow2.getAllTabGroupIds()).thenReturn(Collections.emptySet());

        when(mModelWindow2.getTabGroupTitle(TabGroupId.fromRawToken(closingToken)))
                .thenReturn("Live Window 2 Closing Title");
        when(mModelWindow2.getTabGroupColorWithFallback(TabGroupId.fromRawToken(closingToken)))
                .thenReturn(TabGroupColorId.RED);
        mSyncUtils.invalidate();

        GroupWindowInfo info = mSyncUtils.fromSavedTabGroup(closingGroup);
        assertEquals(GroupWindowState.HIDDEN, info.groupWindowState);
        assertEquals("Live Window 2 Closing Title", info.title);
        assertEquals(TabGroupColorId.RED, info.color);
        assertEquals(1, info.tabCount);
    }
}
