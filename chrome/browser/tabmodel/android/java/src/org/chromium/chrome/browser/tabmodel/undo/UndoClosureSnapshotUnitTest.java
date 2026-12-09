// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel.undo;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import static org.chromium.chrome.browser.tabmodel.undo.UndoClosureSnapshot.forArchived;
import static org.chromium.chrome.browser.tabmodel.undo.UndoClosureSnapshot.forTabModel;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.annotation.Config;

import org.chromium.base.lifetime.LifetimeAssert;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.BuildConfig;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.TabRestoreEntryId;
import org.chromium.chrome.browser.tabmodel.TabClosingSource;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureSnapshot.ClosedTab;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureSnapshot.ClosureKind;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureSnapshot.GroupData;
import org.chromium.components.tab_groups.TabGroupId;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/** Tests for {@link UndoClosureSnapshot}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(manifest = Config.NONE)
public class UndoClosureSnapshotUnitTest {
    private static final TabGroupId GROUP_1 = TabGroupId.generateNew();

    @Test
    public void testConstruction() {
        UndoClosureCallback undoCallback = oldToNewTabIds -> {};
        UndoClosureSnapshot snapshot =
                forTabModel(
                        List.of(
                                new ClosedTab(
                                        /* id= */ 1,
                                        "Tab 1",
                                        GROUP_1,
                                        /* indexInGroup= */ 2,
                                        /* modelIndex= */ TabList.INVALID_TAB_INDEX,
                                        /* pinned= */ true,
                                        /* wasSelected= */ false)),
                        Map.of(
                                GROUP_1,
                                new GroupData(
                                        "Group 1",
                                        /* color= */ 2,
                                        /* collapsed= */ true,
                                        /* isHiding= */ true,
                                        /* survivesInModel= */ false,
                                        /* savedTabGroupSyncId= */ "sync-1")),
                        /* isTabGroupSyncEnabled= */ true,
                        /* isAllTabs= */ false,
                        /* entryId= */ 42,
                        /* closingSource= */ TabClosingSource.TABLET_TAB_STRIP,
                        undoCallback);

        assertEquals(ClosureKind.TAB_MODEL, snapshot.kind);
        assertEquals(1, snapshot.tabs.size());
        assertEquals("Tab 1", snapshot.tabs.get(0).title);
        assertEquals(GROUP_1, snapshot.tabs.get(0).groupId);
        assertTrue(snapshot.tabs.get(0).pinned);
        assertFalse(snapshot.tabs.get(0).wasSelected);
        assertEquals(TabList.INVALID_TAB_INDEX, snapshot.tabs.get(0).modelIndex);
        assertEquals(2, snapshot.tabs.get(0).indexInGroup);

        GroupData groupData = snapshot.groups.get(GROUP_1);
        assertNotNull(groupData);
        assertEquals("Group 1", groupData.title);
        assertEquals(2, groupData.color);
        assertTrue(groupData.collapsed);
        assertTrue(groupData.isHiding);
        assertFalse(groupData.survivesInModel);
        assertEquals("sync-1", groupData.savedTabGroupSyncId);
        assertTrue(snapshot.hasReopenableHiddenGroups());

        assertEquals(42, snapshot.entryId);
        assertEquals(TabClosingSource.TABLET_TAB_STRIP, snapshot.closingSource);
        assertSame(undoCallback, snapshot.undoCallback);
    }

    @Test
    public void testForArchived() {
        UndoClosureSnapshot snapshot =
                forArchived(
                        List.of(
                                new ClosedTab(
                                        /* id= */ 1,
                                        "Tab 1",
                                        /* groupId= */ null,
                                        /* indexInGroup= */ TabList.INVALID_TAB_INDEX,
                                        /* modelIndex= */ TabList.INVALID_TAB_INDEX,
                                        /* pinned= */ false,
                                        /* wasSelected= */ false)),
                        /* savedTabGroupSyncIds= */ List.of("sync-1"),
                        /* savedGroupTitle= */ "Saved 1",
                        /* savedGroupTabCount= */ 3,
                        /* entryId= */ TabRestoreEntryId.INVALID_TAB_RESTORE_ENTRY_ID);

        assertEquals(ClosureKind.ARCHIVED, snapshot.kind);
        assertTrue(snapshot.groups.isEmpty());
        assertFalse(snapshot.isTabGroupSyncEnabled);
        assertFalse(snapshot.isAllTabs);
        assertEquals(List.of("sync-1"), snapshot.savedTabGroupSyncIds);
        assertEquals("Saved 1", snapshot.savedGroupTitle);
        assertEquals(3, snapshot.savedGroupTabCount);
        assertEquals(TabRestoreEntryId.INVALID_TAB_RESTORE_ENTRY_ID, snapshot.entryId);
        assertEquals(TabClosingSource.UNKNOWN, snapshot.closingSource);
        assertNull(snapshot.undoCallback);
    }

    @Test
    public void testCollectionsAreUnmodifiable() {
        List<ClosedTab> tabs = new ArrayList<>();
        tabs.add(
                new ClosedTab(
                        /* id= */ 1,
                        "Tab 1",
                        /* groupId= */ null,
                        /* indexInGroup= */ TabList.INVALID_TAB_INDEX,
                        /* modelIndex= */ TabList.INVALID_TAB_INDEX,
                        /* pinned= */ false,
                        /* wasSelected= */ false));

        Map<TabGroupId, GroupData> groups = new HashMap<>();
        groups.put(
                GROUP_1,
                new GroupData(
                        "Group 1",
                        /* color= */ 0,
                        /* collapsed= */ false,
                        /* isHiding= */ false,
                        /* survivesInModel= */ true,
                        /* savedTabGroupSyncId= */ null));

        UndoClosureSnapshot snapshot =
                forTabModel(
                        tabs,
                        groups,
                        /* isTabGroupSyncEnabled= */ false,
                        /* isAllTabs= */ false,
                        /* entryId= */ TabRestoreEntryId.INVALID_TAB_RESTORE_ENTRY_ID,
                        /* closingSource= */ TabClosingSource.UNKNOWN,
                        /* undoCallback= */ null);

        // Mutate original collections after construction.
        tabs.clear();
        groups.clear();

        assertEquals(1, snapshot.tabs.size());
        assertEquals(1, snapshot.groups.size());
        assertTrue(snapshot.groups.containsKey(GROUP_1));

        // Verify snapshot collections are unmodifiable.
        assertThrows(UnsupportedOperationException.class, () -> snapshot.tabs.clear());
        assertThrows(UnsupportedOperationException.class, () -> snapshot.groups.clear());
    }

    @Test
    public void testHasReopenableHiddenGroups() {
        assertFalse(
                createGroupSnapshot(
                                /* isHiding= */ false,
                                /* survivesInModel= */ false,
                                /* savedTabGroupSyncId= */ "sync-1")
                        .hasReopenableHiddenGroups());
        assertFalse(
                createGroupSnapshot(
                                /* isHiding= */ true,
                                /* survivesInModel= */ true,
                                /* savedTabGroupSyncId= */ "sync-1")
                        .hasReopenableHiddenGroups());
        assertFalse(
                createGroupSnapshot(
                                /* isHiding= */ true,
                                /* survivesInModel= */ false,
                                /* savedTabGroupSyncId= */ null)
                        .hasReopenableHiddenGroups());
    }

    @Test
    public void testHasSelectedTab() {
        assertFalse(createTabsSnapshot().hasSelectedTab());
        assertFalse(
                createTabsSnapshot(
                                createClosedTab(/* id= */ 1, /* wasSelected= */ false),
                                createClosedTab(/* id= */ 2, /* wasSelected= */ false))
                        .hasSelectedTab());
        assertTrue(
                createTabsSnapshot(
                                createClosedTab(/* id= */ 1, /* wasSelected= */ false),
                                createClosedTab(/* id= */ 2, /* wasSelected= */ true))
                        .hasSelectedTab());
    }

    @Test
    public void testCleanupRunnable_runsOnceAndCancelOrTransferDisarms() {
        UndoClosureSnapshot emptySnapshot = createTabsSnapshot();
        // No-op when no cleanup runnable is attached.
        emptySnapshot.cleanup();
        emptySnapshot.cancelCleanup();

        int[] runCount = new int[1];
        Runnable cleanup = () -> runCount[0]++;

        // cleanup() runs once and is idempotent on subsequent calls.
        UndoClosureSnapshot cleanedSnapshot = createTabsSnapshot();
        cleanedSnapshot.setCleanupRunnable(cleanup);
        cleanedSnapshot.cleanup();
        assertEquals(1, runCount[0]);
        cleanedSnapshot.cleanup();
        assertEquals(1, runCount[0]);

        // cancelCleanup() disarms without running.
        UndoClosureSnapshot cancelledSnapshot = createTabsSnapshot();
        cancelledSnapshot.setCleanupRunnable(cleanup);
        cancelledSnapshot.cancelCleanup();
        assertEquals(1, runCount[0]);
        cancelledSnapshot.cleanup();
        assertEquals(1, runCount[0]);

        // transferCleanupTo() moves ownership to target and disarms source without running.
        UndoClosureSnapshot sourceSnapshot = createTabsSnapshot();
        UndoClosureSnapshot targetSnapshot = createTabsSnapshot();
        sourceSnapshot.setCleanupRunnable(cleanup);
        sourceSnapshot.transferCleanupTo(targetSnapshot);
        sourceSnapshot.cleanup();
        assertEquals(1, runCount[0]);
        targetSnapshot.cleanup();
        assertEquals(2, runCount[0]);
        targetSnapshot.cleanup();
        assertEquals(2, runCount[0]);
    }

    @Test
    public void testCleanupRunnable_unhandledCleanupFailsLifetimeAssert() {
        if (!BuildConfig.ENABLE_ASSERTS) return;

        UndoClosureSnapshot leakedSource = createTabsSnapshot();
        UndoClosureSnapshot leakedTarget = createTabsSnapshot();
        leakedSource.setCleanupRunnable(() -> {});
        leakedSource.transferCleanupTo(leakedTarget);
        try {
            RuntimeException exception =
                    assertThrows(
                            RuntimeException.class,
                            LifetimeAssert::assertAllInstancesDestroyedForTesting);
            assertNotNull(exception.getMessage());
            assertTrue(exception.getMessage().contains("was not destroyed"));
        } finally {
            leakedTarget.cancelCleanup();
        }
    }

    @Test
    public void testClaim() {
        UndoClosureSnapshot snapshot = createTabsSnapshot();
        assertFalse(snapshot.isClaimed());

        snapshot.claim();
        assertTrue(snapshot.isClaimed());
    }

    private static UndoClosureSnapshot createTabsSnapshot(ClosedTab... tabs) {
        return forTabModel(
                List.of(tabs),
                /* groups= */ Map.of(),
                /* isTabGroupSyncEnabled= */ false,
                /* isAllTabs= */ false,
                /* entryId= */ TabRestoreEntryId.INVALID_TAB_RESTORE_ENTRY_ID,
                /* closingSource= */ TabClosingSource.UNKNOWN,
                /* undoCallback= */ null);
    }

    private static ClosedTab createClosedTab(int id, boolean wasSelected) {
        return new ClosedTab(
                id,
                "Tab " + id,
                /* groupId= */ null,
                /* indexInGroup= */ TabList.INVALID_TAB_INDEX,
                /* modelIndex= */ TabList.INVALID_TAB_INDEX,
                /* pinned= */ false,
                wasSelected);
    }

    private static UndoClosureSnapshot createGroupSnapshot(
            boolean isHiding, boolean survivesInModel, @Nullable String savedTabGroupSyncId) {
        return forTabModel(
                /* tabs= */ List.of(),
                Map.of(
                        GROUP_1,
                        new GroupData(
                                "Group 1",
                                /* color= */ 0,
                                /* collapsed= */ false,
                                isHiding,
                                survivesInModel,
                                savedTabGroupSyncId)),
                /* isTabGroupSyncEnabled= */ true,
                /* isAllTabs= */ false,
                /* entryId= */ TabRestoreEntryId.INVALID_TAB_RESTORE_ENTRY_ID,
                /* closingSource= */ TabClosingSource.UNKNOWN,
                /* undoCallback= */ null);
    }
}
