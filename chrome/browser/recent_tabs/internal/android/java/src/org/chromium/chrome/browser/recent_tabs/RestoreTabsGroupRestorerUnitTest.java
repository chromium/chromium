// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.recent_tabs;

import static org.junit.Assert.assertEquals;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.Token;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.recent_tabs.ForeignSessionHelper.ForeignSession;
import org.chromium.chrome.browser.recent_tabs.ForeignSessionHelper.ForeignSessionTab;
import org.chromium.chrome.browser.recent_tabs.RestoreTabsGroupRestorer.RestoreItem;
import org.chromium.chrome.browser.recent_tabs.RestoreTabsGroupRestorer.Result;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.components.sync_device_info.FormFactor;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.OpeningSource;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.SavedTabGroupTab;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_group_sync.TabGroupUiActionHandler;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.url.JUnitTestGURLs;

import java.util.ArrayList;
import java.util.List;

/** Unit tests for {@link RestoreTabsGroupRestorer}. */
@RunWith(BaseRobolectricTestRunner.class)
public class RestoreTabsGroupRestorerUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private ForeignSessionHelper mForeignSessionHelper;
    @Mock private TabModel mRegularTabModel;
    @Mock private TabGroupSyncService mTabGroupSyncService;
    @Mock private TabGroupUiActionHandler mTabGroupUiActionHandler;

    private ForeignSession mSession;
    private RestoreTabsGroupRestorer mRestorer;

    @Before
    public void setUp() {
        mSession = new ForeignSession("tag", "Pixel", 100L, List.of(), FormFactor.PHONE);
        mRestorer =
                new RestoreTabsGroupRestorer(
                        mForeignSessionHelper,
                        mRegularTabModel,
                        mTabGroupSyncService,
                        mTabGroupUiActionHandler);
    }

    @Test
    public void testEmptyItemsDoesNothing() {
        assertResult(mRestorer.restore(mSession, List.of()), 0, 0, 0, 0);
        verify(mForeignSessionHelper, never())
                .openForeignSessionTabsInBackground(any(), any(), any());
        verify(mTabGroupSyncService, never()).getAllGroupIds();
    }

    @Test
    public void testInterleavedItemsPreserveSessionOrder() {
        stubGroups(closedGroup("g1"), closedGroup("g2"));
        List<String> events = new ArrayList<>();
        recordUngroupedBatches(events);
        recordGroupOpens(events, true, true);

        Result result =
                mRestorer.restore(
                        mSession,
                        List.of(
                                RestoreItem.forTab(tab(1)),
                                RestoreItem.forTab(tab(2)),
                                RestoreItem.forGroup("g1", List.of(tab(10), tab(11))),
                                RestoreItem.forTab(tab(3)),
                                RestoreItem.forGroup("g2", List.of(tab(20))),
                                RestoreItem.forTab(tab(4))));

        assertResult(result, 2, 0, 0, 4);
        assertEquals(
                List.of("tabs:[1, 2]", "group:g1", "tabs:[3]", "group:g2", "tabs:[4]"), events);
    }

    @Test
    public void testAlreadyOpenGroupSkippedAndInvalidTabIdsIgnored() {
        SavedTabGroup openGroup = closedGroup("g1");
        openGroup.localId = new LocalTabGroupId(TabGroupId.fromRawToken(new Token(1, 2)));
        stubGroups(openGroup);
        ForeignSessionTab t1 = tab(1);
        ForeignSessionTab t2 = tab(2);
        stubRestoreIds(List.of(t1, t2), 101, Tab.INVALID_TAB_ID);

        Result result =
                mRestorer.restore(
                        mSession,
                        List.of(
                                RestoreItem.forTab(t1),
                                RestoreItem.forGroup("g1", List.of(tab(10))),
                                RestoreItem.forTab(t2)));

        assertResult(result, 0, 1, 0, 1);
        verify(mTabGroupUiActionHandler, never()).openTabGroup(any(), anyInt());
    }

    @Test
    public void testIneligibleGroupsFallBackToUngroupedRestore() {
        SavedTabGroup archived = closedGroup("archived");
        archived.archivalTimeMs = 1L;
        SavedTabGroup shared = closedGroup("shared");
        shared.collaborationId = "collab";
        SavedTabGroup empty = new SavedTabGroup();
        empty.syncId = "empty";
        when(mTabGroupSyncService.getAllGroupIds())
                .thenReturn(new String[] {"deleted", "archived", "shared", "empty"});
        when(mTabGroupSyncService.getGroup("deleted")).thenReturn(null);
        when(mTabGroupSyncService.getGroup("archived")).thenReturn(archived);
        when(mTabGroupSyncService.getGroup("shared")).thenReturn(shared);
        when(mTabGroupSyncService.getGroup("empty")).thenReturn(empty);

        List<ForeignSessionTab> tabs = List.of(tab(1), tab(2), tab(3), tab(4), tab(5));
        stubRestoreIds(tabs, 101, 102, 103, 104, 105);

        Result result =
                mRestorer.restore(
                        mSession,
                        List.of(
                                RestoreItem.forGroup("absent", List.of(tabs.get(0))),
                                RestoreItem.forGroup("deleted", List.of(tabs.get(1))),
                                RestoreItem.forGroup("archived", List.of(tabs.get(2))),
                                RestoreItem.forGroup("shared", List.of(tabs.get(3))),
                                RestoreItem.forGroup("empty", List.of(tabs.get(4)))));

        assertResult(result, 0, 0, 5, 5);
        verify(mTabGroupSyncService, never()).getGroup("absent");
        verify(mTabGroupUiActionHandler, never()).openTabGroup(any(), anyInt());
    }

    @Test
    public void testFailedOpenTabGroupFallsBackInSessionOrder() {
        stubGroups(closedGroup("g1"), closedGroup("g2"));
        List<String> events = new ArrayList<>();
        recordUngroupedBatches(events);
        recordGroupOpens(events, false, true);

        Result result =
                mRestorer.restore(
                        mSession,
                        List.of(
                                RestoreItem.forTab(tab(1)),
                                RestoreItem.forGroup("g1", List.of(tab(10), tab(11))),
                                RestoreItem.forGroup("g2", List.of(tab(20)))));

        assertResult(result, 1, 0, 1, 3);
        assertEquals(List.of("tabs:[1]", "group:g1", "tabs:[10, 11]", "group:g2"), events);
    }

    @Test
    public void testMissingSyncDependenciesFallBackToUngroupedRestore() {
        ForeignSessionTab t1 = tab(10);
        stubRestoreIds(List.of(t1), 110);
        List<RestoreItem> items = List.of(RestoreItem.forGroup("g1", List.of(t1)));

        RestoreTabsGroupRestorer noService =
                new RestoreTabsGroupRestorer(
                        mForeignSessionHelper, mRegularTabModel, null, mTabGroupUiActionHandler);
        assertResult(noService.restore(mSession, items), 0, 0, 1, 1);

        RestoreTabsGroupRestorer noHandler =
                new RestoreTabsGroupRestorer(
                        mForeignSessionHelper, mRegularTabModel, mTabGroupSyncService, null);
        assertResult(noHandler.restore(mSession, items), 0, 0, 1, 1);

        verify(mTabGroupSyncService, never()).getAllGroupIds();
        verify(mTabGroupUiActionHandler, never()).openTabGroup(any(), anyInt());
    }

    @Test
    public void testRestoreIntoEmptyModelSelectsFirstTab() {
        ForeignSessionTab t1 = tab(1);
        stubRestoreIds(List.of(t1), 101);
        when(mRegularTabModel.getCount()).thenReturn(1);
        when(mRegularTabModel.index()).thenReturn(TabList.INVALID_TAB_INDEX);

        mRestorer.restore(mSession, List.of(RestoreItem.forTab(t1)));

        verify(mRegularTabModel).setIndex(0, TabSelectionType.FROM_NEW);
    }

    @Test
    public void testRestoreWithExistingActiveTabPreservesSelection() {
        ForeignSessionTab t1 = tab(1);
        stubRestoreIds(List.of(t1), 101);
        when(mRegularTabModel.getCount()).thenReturn(2);
        when(mRegularTabModel.index()).thenReturn(1);

        mRestorer.restore(mSession, List.of(RestoreItem.forTab(t1)));

        verify(mRegularTabModel, never()).setIndex(anyInt(), anyInt());
    }

    private void stubGroups(SavedTabGroup... groups) {
        String[] ids = new String[groups.length];
        for (int i = 0; i < groups.length; i++) {
            ids[i] = groups[i].syncId;
            when(mTabGroupSyncService.getGroup(groups[i].syncId)).thenReturn(groups[i]);
        }
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(ids);
    }

    private void stubRestoreIds(List<ForeignSessionTab> tabs, int... restoredIds) {
        when(mForeignSessionHelper.openForeignSessionTabsInBackground(
                        eq(tabs), eq(mSession), eq(mRegularTabModel)))
                .thenReturn(restoredIds);
    }

    private void recordUngroupedBatches(List<String> events) {
        when(mForeignSessionHelper.openForeignSessionTabsInBackground(
                        any(), eq(mSession), eq(mRegularTabModel)))
                .thenAnswer(
                        inv -> {
                            List<ForeignSessionTab> tabs = inv.getArgument(0);
                            List<Integer> ids = new ArrayList<>();
                            int[] result = new int[tabs.size()];
                            for (int i = 0; i < tabs.size(); i++) {
                                ids.add(tabs.get(i).id);
                                result[i] = 100 + tabs.get(i).id;
                            }
                            events.add("tabs:" + ids);
                            return result;
                        });
    }

    private void recordGroupOpens(List<String> events, boolean... returnValues) {
        int[] callIndex = {0};
        when(mTabGroupUiActionHandler.openTabGroup(
                        any(), eq(OpeningSource.OPENED_FROM_RESTORE_TABS_PROMO)))
                .thenAnswer(
                        inv -> {
                            events.add("group:" + inv.getArgument(0));
                            return returnValues[callIndex[0]++];
                        });
    }

    private static ForeignSessionTab tab(int id) {
        return new ForeignSessionTab(JUnitTestGURLs.URL_1, "title" + id, 1L, 1L, id);
    }

    private static SavedTabGroup closedGroup(String syncId) {
        SavedTabGroup group = new SavedTabGroup();
        group.syncId = syncId;
        SavedTabGroupTab savedTab = new SavedTabGroupTab();
        savedTab.syncId = syncId + "-tab";
        group.savedTabs.add(savedTab);
        return group;
    }

    private static void assertResult(
            Result result,
            int opened,
            int skippedAlreadyOpen,
            int fallback,
            int restoredUngrouped) {
        assertEquals(opened, result.openedGroupCount);
        assertEquals(skippedAlreadyOpen, result.skippedAlreadyOpenGroupCount);
        assertEquals(fallback, result.fallbackGroupCount);
        assertEquals(restoredUngrouped, result.restoredUngroupedTabCount);
    }
}
