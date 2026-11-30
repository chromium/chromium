// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab_group_sync;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.Token;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab_group_sync.TabGroupRestoreMatcher.GroupMatch;
import org.chromium.chrome.browser.tab_group_sync.TabGroupRestoreMatcher.SessionTabRef;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.SavedTabGroupTab;
import org.chromium.components.tab_groups.TabGroupId;

import java.util.List;

/** Unit tests for {@link TabGroupRestoreMatcher}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabGroupRestoreMatcherUnitTest {
    @Test
    public void testMatchesTaggedTabsInSessionOrder() {
        List<SessionTabRef> tabs = List.of(tab(null), tab("t1"), tab("t2"));
        GroupMatch match = match(tabs, group("g1", "t1", "t2")).get(0);
        assertEquals("g1", match.syncId);
        assertEquals(List.of(1, 2), match.tabIndices);
    }

    @Test
    public void testStaleSavedTabGuidDoesNotMatch() {
        List<SessionTabRef> tabs = List.of(tab("t1"), tab("deleted"), tab("t2"));
        GroupMatch match = match(tabs, group("g1", "t1", "t2")).get(0);
        assertEquals(List.of(0, 2), match.tabIndices);
    }

    @Test
    public void testMatchesWhenSessionHasFewerTabsThanSyncedGroup() {
        List<SessionTabRef> tabs = List.of(tab("t1"));
        GroupMatch match = match(tabs, group("g1", "t1", "t2", "t3")).get(0);
        assertEquals(List.of(0), match.tabIndices);
    }

    @Test
    public void testDuplicateSavedTabGuidsStayInSameGroup() {
        List<SessionTabRef> tabs = List.of(tab("t1"), tab("t1"));
        GroupMatch match = match(tabs, group("g1", "t1")).get(0);
        assertEquals(List.of(0, 1), match.tabIndices);
    }

    @Test
    public void testPinnedTaggedTabIsExcluded() {
        List<SessionTabRef> tabs = List.of(pinned("t1"), tab("t2"));
        GroupMatch match = match(tabs, group("g1", "t1", "t2")).get(0);
        assertEquals(List.of(1), match.tabIndices);
    }

    @Test
    public void testInterleavedGroupsOrderedByFirstForeignTab() {
        List<SessionTabRef> tabs = List.of(tab("t1"), tab("t3"), tab("t2"), tab("t4"));
        List<GroupMatch> matches = match(tabs, group("g2", "t3", "t4"), group("g1", "t1", "t2"));
        assertEquals("g1", matches.get(0).syncId);
        assertEquals(List.of(0, 2), matches.get(0).tabIndices);
        assertEquals("g2", matches.get(1).syncId);
        assertEquals(List.of(1, 3), matches.get(1).tabIndices);
    }

    @Test
    public void testAlreadyOpenGroupIsFlagged() {
        SavedTabGroup group = group("g1", "t1");
        group.localId = new LocalTabGroupId(TabGroupId.fromRawToken(new Token(1, 2)));
        assertTrue(match(List.of(tab("t1")), group).get(0).alreadyOpen);
    }

    @Test
    public void testClosedGroupIsNotFlaggedOpen() {
        assertFalse(match(List.of(tab("t1")), group("g1", "t1")).get(0).alreadyOpen);
    }

    @Test
    public void testSharedGroupDoesNotMatch() {
        SavedTabGroup group = group("g1", "t1");
        group.collaborationId = "collaboration";
        assertTrue(match(List.of(tab("t1")), group).isEmpty());
    }

    @Test
    public void testArchivedGroupDoesNotMatch() {
        SavedTabGroup group = group("g1", "t1");
        group.archivalTimeMs = 1L;
        assertTrue(match(List.of(tab("t1")), group).isEmpty());
    }

    @Test
    public void testGroupWithoutMatchingTabsDoesNotMatch() {
        List<SessionTabRef> tabs = List.of(tab(null), tab("other"));
        assertTrue(match(tabs, group("g1", "t1", "t2")).isEmpty());
    }

    @Test
    public void testGroupWithoutSyncedTabsDoesNotMatch() {
        assertTrue(match(List.of(tab("t1")), group("g1")).isEmpty());
    }

    @Test
    public void testGroupWithoutSyncIdDoesNotMatch() {
        SavedTabGroup group = group("g1", "t1");
        group.syncId = null;
        assertTrue(match(List.of(tab("t1")), group).isEmpty());
    }

    @Test
    public void testGroupWithEmptySyncIdDoesNotMatch() {
        SavedTabGroup group = group("g1", "t1");
        group.syncId = "";
        assertTrue(match(List.of(tab("t1")), group).isEmpty());
    }

    @Test
    public void testSyncedTabWithNullOrEmptySyncIdIsIgnored() {
        SavedTabGroup group = group("g1", (String) null, "");
        assertTrue(match(List.of(tab(null), tab("")), group).isEmpty());
    }

    private static List<GroupMatch> match(List<SessionTabRef> tabs, SavedTabGroup... groups) {
        return TabGroupRestoreMatcher.match(tabs, List.of(groups));
    }

    private static SessionTabRef tab(@Nullable String savedTabGuid) {
        return new SessionTabRef(/* pinned= */ false, savedTabGuid);
    }

    private static SessionTabRef pinned(String savedTabGuid) {
        return new SessionTabRef(/* pinned= */ true, savedTabGuid);
    }

    private static SavedTabGroup group(String syncId, @Nullable String... tabSyncIds) {
        SavedTabGroup group = new SavedTabGroup();
        group.syncId = syncId;
        for (String tabSyncId : tabSyncIds) {
            SavedTabGroupTab savedTab = new SavedTabGroupTab();
            savedTab.syncId = tabSyncId;
            group.savedTabs.add(savedTab);
        }
        return group;
    }
}
