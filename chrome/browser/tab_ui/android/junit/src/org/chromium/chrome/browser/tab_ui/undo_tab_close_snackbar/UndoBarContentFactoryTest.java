// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab_ui.undo_tab_close_snackbar;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertSame;

import static org.chromium.chrome.browser.tabmodel.undo.UndoClosureSnapshot.forArchived;
import static org.chromium.chrome.browser.tabmodel.undo.UndoClosureSnapshot.forTabModel;

import android.content.Context;

import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.annotation.Config;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TabRestoreEntryId;
import org.chromium.chrome.browser.tab_ui.R;
import org.chromium.chrome.browser.tabmodel.TabClosingSource;
import org.chromium.chrome.browser.tabmodel.TabGroupTitleUtils;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureSnapshot;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureSnapshot.ClosedTab;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureSnapshot.GroupData;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.components.tab_groups.TabGroupId;

import java.util.Collections;
import java.util.HashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

/** Tests for {@link UndoBarContentFactory}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(manifest = Config.NONE)
public class UndoBarContentFactoryTest {
    private static final TabGroupId GROUP_1 = TabGroupId.generateNew();
    private static final TabGroupId GROUP_2 = TabGroupId.generateNew();

    private Context mContext;

    @Before
    public void setUp() {
        mContext = ApplicationProvider.getApplicationContext();
    }

    @Test
    public void testRow1_SingleTab() {
        UndoClosureSnapshot snapshot =
                createTestSnapshot(
                        List.of(createClosedTab(1, "Tab 1", /* groupId= */ null)),
                        Collections.emptyMap(),
                        Collections.emptySet(),
                        Collections.emptySet(),
                        /* isTabGroupSyncEnabled= */ true,
                        /* isAllTabs= */ false);

        UndoBarContent content =
                UndoBarContentFactory.create(
                        mContext, snapshot, getRemaining(snapshot), Collections.emptySet());
        assertSame(snapshot, content.snapshot);
        assertEquals(mContext.getString(R.string.undo_bar_close_message), content.template);
        assertEquals("Tab 1", content.content);
        assertEquals(Snackbar.UMA_TAB_CLOSE_UNDO, content.umaType);
    }

    @Test
    public void testRow2_MultipleTabs() {
        UndoClosureSnapshot snapshot =
                createTestSnapshot(
                        List.of(
                                createClosedTab(1, "Tab 1", /* groupId= */ null),
                                createClosedTab(2, "Tab 2", /* groupId= */ null)),
                        Collections.emptyMap(),
                        Collections.emptySet(),
                        Collections.emptySet(),
                        /* isTabGroupSyncEnabled= */ true,
                        /* isAllTabs= */ false);

        UndoBarContent content =
                UndoBarContentFactory.create(
                        mContext, snapshot, getRemaining(snapshot), Collections.emptySet());
        assertEquals(mContext.getString(R.string.undo_bar_close_all_message), content.template);
        assertEquals("2", content.content);
        assertEquals(Snackbar.UMA_TAB_CLOSE_MULTIPLE_UNDO, content.umaType);
    }

    @Test
    public void testRow2_AllTabs() {
        UndoClosureSnapshot snapshot =
                createTestSnapshot(
                        List.of(
                                createClosedTab(1, "Tab 1", /* groupId= */ null),
                                createClosedTab(2, "Tab 2", /* groupId= */ null)),
                        Collections.emptyMap(),
                        Collections.emptySet(),
                        Collections.emptySet(),
                        /* isTabGroupSyncEnabled= */ true,
                        /* isAllTabs= */ true);

        UndoBarContent content =
                UndoBarContentFactory.create(
                        mContext, snapshot, getRemaining(snapshot), Collections.emptySet());
        assertEquals(mContext.getString(R.string.undo_bar_close_all_message), content.template);
        assertEquals("2", content.content);
        assertEquals(Snackbar.UMA_TAB_CLOSE_ALL_UNDO, content.umaType);
    }

    @Test
    public void testRow3_PartialGroupClosure() {
        UndoClosureSnapshot snapshot =
                createTestSnapshot(
                        List.of(createClosedTab(1, "Tab 1", GROUP_1)),
                        Map.of(GROUP_1, "Group 1"),
                        Collections.emptySet(),
                        Set.of(GROUP_1),
                        /* isTabGroupSyncEnabled= */ true,
                        /* isAllTabs= */ false);

        UndoBarContent content =
                UndoBarContentFactory.create(
                        mContext, snapshot, getRemaining(snapshot), Collections.emptySet());
        assertEquals(mContext.getString(R.string.undo_bar_close_message), content.template);
        assertEquals("Tab 1", content.content);
        assertEquals(Snackbar.UMA_TAB_CLOSE_UNDO, content.umaType);
    }

    @Test
    public void testRow4_OneGroup_Deleted() {
        // G==1, U==0, isDel=true (sync=true, hiding=false)
        UndoClosureSnapshot snapshot =
                createTestSnapshot(
                        List.of(
                                createClosedTab(1, "Tab 1", GROUP_1),
                                createClosedTab(2, "Tab 2", GROUP_1)),
                        Map.of(GROUP_1, "Group 1"),
                        Collections.emptySet(), // not hiding => deleted
                        Collections.emptySet(),
                        /* isTabGroupSyncEnabled= */ true,
                        /* isAllTabs= */ false);

        UndoBarContent content =
                UndoBarContentFactory.create(
                        mContext, snapshot, getRemaining(snapshot), Collections.emptySet());
        assertEquals(
                mContext.getString(R.string.undo_bar_tab_group_deleted_message), content.template);
        assertEquals("Group 1", content.content);
        assertEquals(Snackbar.UMA_TAB_GROUP_DELETE_UNDO, content.umaType);
    }

    @Test
    public void testRow4_OneGroup_Deleted_EmptyTitlePlaceholder() {
        UndoClosureSnapshot snapshot =
                createTestSnapshot(
                        List.of(
                                createClosedTab(1, "Tab 1", GROUP_1),
                                createClosedTab(2, "Tab 2", GROUP_1)),
                        Map.of(GROUP_1, ""), // empty title -> placeholder
                        Collections.emptySet(),
                        Collections.emptySet(),
                        /* isTabGroupSyncEnabled= */ true,
                        /* isAllTabs= */ false);

        UndoBarContent content =
                UndoBarContentFactory.create(
                        mContext, snapshot, getRemaining(snapshot), Collections.emptySet());
        assertEquals(
                mContext.getString(R.string.undo_bar_tab_group_deleted_message), content.template);
        assertEquals(TabGroupTitleUtils.getDefaultTitle(mContext, 2), content.content);
    }

    @Test
    public void testRow4_OneGroup_Deleted_NullTitlePlaceholder() {
        UndoClosureSnapshot snapshot =
                createTestSnapshot(
                        List.of(
                                createClosedTab(1, "Tab 1", GROUP_1),
                                createClosedTab(2, "Tab 2", GROUP_1)),
                        // Defensive: map values are @Nullable; production uses "".
                        Collections.singletonMap(GROUP_1, null),
                        Collections.emptySet(),
                        Collections.emptySet(),
                        /* isTabGroupSyncEnabled= */ true,
                        /* isAllTabs= */ false);

        UndoBarContent content =
                UndoBarContentFactory.create(
                        mContext, snapshot, getRemaining(snapshot), Collections.emptySet());
        assertEquals(
                mContext.getString(R.string.undo_bar_tab_group_deleted_message), content.template);
        assertEquals(TabGroupTitleUtils.getDefaultTitle(mContext, 2), content.content);
        assertEquals(Snackbar.UMA_TAB_GROUP_DELETE_UNDO, content.umaType);
    }

    @Test
    public void testRow4_OneSingleTabGroup_Deleted_SingleGroupDeleteUma() {
        // G==1, U==0, one tab, isDel=true (sync=true, hiding=false)
        UndoClosureSnapshot snapshot =
                createTestSnapshot(
                        List.of(createClosedTab(1, "Tab 1", GROUP_1)),
                        Map.of(GROUP_1, "Group 1"),
                        Collections.emptySet(), // not hiding => deleted
                        Collections.emptySet(),
                        /* isTabGroupSyncEnabled= */ true,
                        /* isAllTabs= */ false);

        UndoBarContent content =
                UndoBarContentFactory.create(
                        mContext, snapshot, getRemaining(snapshot), Collections.emptySet());
        assertEquals(
                mContext.getString(R.string.undo_bar_tab_group_deleted_message), content.template);
        assertEquals("Group 1", content.content);
        assertEquals(Snackbar.UMA_SINGLE_TAB_GROUP_DELETE_UNDO, content.umaType);
    }

    @Test
    public void testRow5_OneGroup_ClosedAndSaved() {
        // G==1, U==0, closed_and_saved (sync=true, hiding=true)
        UndoClosureSnapshot snapshot =
                createTestSnapshot(
                        List.of(createClosedTab(1, "Tab 1", GROUP_1)),
                        Map.of(GROUP_1, "Group 1"),
                        Set.of(GROUP_1), // hiding
                        Collections.emptySet(),
                        /* isTabGroupSyncEnabled= */ true,
                        /* isAllTabs= */ false);

        UndoBarContent content =
                UndoBarContentFactory.create(
                        mContext, snapshot, getRemaining(snapshot), Collections.emptySet());
        assertEquals(
                mContext.getString(R.string.undo_bar_tab_group_closed_and_saved_message),
                content.template);
        assertEquals("Group 1", content.content);
        assertEquals(Snackbar.UMA_TAB_CLOSE_UNDO, content.umaType);
    }

    @Test
    public void testRow6_OneGroup_Closed() {
        // G==1, U==0, closed (sync=false)
        UndoClosureSnapshot snapshot =
                createTestSnapshot(
                        List.of(createClosedTab(1, "Tab 1", GROUP_1)),
                        Map.of(GROUP_1, "Group 1"),
                        Set.of(GROUP_1),
                        Collections.emptySet(),
                        /* isTabGroupSyncEnabled= */ false,
                        /* isAllTabs= */ false);

        UndoBarContent content =
                UndoBarContentFactory.create(
                        mContext, snapshot, getRemaining(snapshot), Collections.emptySet());
        assertEquals(
                mContext.getString(R.string.undo_bar_tab_group_closed_message), content.template);
        assertEquals("Group 1", content.content);
        assertEquals(Snackbar.UMA_TAB_CLOSE_UNDO, content.umaType);
    }

    @Test
    public void testRow7_MultipleGroups_Deleted() {
        // G==2, isDel=true (sync=true, hiding=false)
        UndoClosureSnapshot snapshot =
                createTestSnapshot(
                        List.of(
                                createClosedTab(1, "Tab 1", GROUP_1),
                                createClosedTab(2, "Tab 2", GROUP_2)),
                        Map.of(GROUP_1, "Group 1", GROUP_2, "Group 2"),
                        Collections.emptySet(),
                        Collections.emptySet(),
                        /* isTabGroupSyncEnabled= */ true,
                        /* isAllTabs= */ false);

        UndoBarContent content =
                UndoBarContentFactory.create(
                        mContext, snapshot, getRemaining(snapshot), Collections.emptySet());
        assertEquals(mContext.getString(R.string.undo_bar_deleted_message), content.template);
        assertEquals(
                mContext.getResources().getQuantityString(R.plurals.undo_bar_tab_groups_part, 2, 2),
                content.content);
        assertEquals(Snackbar.UMA_TAB_GROUP_DELETE_UNDO, content.umaType);
    }

    @Test
    public void testRow8_MultipleGroups_ClosedAndSaved() {
        // G==2, sync=true, hiding=true
        UndoClosureSnapshot snapshot =
                createTestSnapshot(
                        List.of(
                                createClosedTab(1, "Tab 1", GROUP_1),
                                createClosedTab(2, "Tab 2", GROUP_2)),
                        Map.of(GROUP_1, "Group 1", GROUP_2, "Group 2"),
                        Set.of(GROUP_1, GROUP_2),
                        Collections.emptySet(),
                        /* isTabGroupSyncEnabled= */ true,
                        /* isAllTabs= */ false);

        UndoBarContent content =
                UndoBarContentFactory.create(
                        mContext, snapshot, getRemaining(snapshot), Collections.emptySet());
        assertEquals(
                mContext.getString(R.string.undo_bar_closed_and_saved_message), content.template);
        assertEquals(
                mContext.getResources().getQuantityString(R.plurals.undo_bar_tab_groups_part, 2, 2),
                content.content);
        assertEquals(Snackbar.UMA_TAB_CLOSE_MULTIPLE_UNDO, content.umaType);
    }

    @Test
    public void testRow9_MultipleGroups_Closed() {
        // G==2, sync=false
        UndoClosureSnapshot snapshot =
                createTestSnapshot(
                        List.of(
                                createClosedTab(1, "Tab 1", GROUP_1),
                                createClosedTab(2, "Tab 2", GROUP_2)),
                        Map.of(GROUP_1, "Group 1", GROUP_2, "Group 2"),
                        Set.of(GROUP_1, GROUP_2),
                        Collections.emptySet(),
                        /* isTabGroupSyncEnabled= */ false,
                        /* isAllTabs= */ false);

        UndoBarContent content =
                UndoBarContentFactory.create(
                        mContext, snapshot, getRemaining(snapshot), Collections.emptySet());
        assertEquals(mContext.getString(R.string.undo_bar_closed_message), content.template);
        assertEquals(
                mContext.getResources().getQuantityString(R.plurals.undo_bar_tab_groups_part, 2, 2),
                content.content);
        assertEquals(Snackbar.UMA_TAB_CLOSE_MULTIPLE_UNDO, content.umaType);
    }

    @Test
    public void testArchived_QuirkDeleteUmaWithClosedText() {
        UndoClosureSnapshot snapshot =
                forArchived(
                        Collections.emptyList(),
                        /* savedTabGroupSyncIds= */ List.of("sync-id-1"),
                        /* savedGroupTitle= */ "Group 1",
                        /* savedGroupTabCount= */ 2,
                        /* entryId= */ TabRestoreEntryId.INVALID_TAB_RESTORE_ENTRY_ID);

        UndoBarContent content =
                UndoBarContentFactory.create(
                        mContext, snapshot, getRemaining(snapshot), Collections.emptySet());
        assertEquals(
                mContext.getString(R.string.undo_bar_tab_group_closed_message), content.template);
        assertEquals("Group 1", content.content);
        assertEquals(Snackbar.UMA_TAB_GROUP_DELETE_UNDO, content.umaType);
    }

    @Test
    public void testMixedGroupAndUngroupedTabs() {
        UndoClosureSnapshot snapshot =
                createTestSnapshot(
                        List.of(
                                createClosedTab(1, "Tab 1", /* groupId= */ null),
                                createClosedTab(2, "Tab 2", GROUP_1)),
                        Map.of(GROUP_1, "Group 1"),
                        Collections.emptySet(),
                        Collections.emptySet(),
                        /* isTabGroupSyncEnabled= */ true,
                        /* isAllTabs= */ false);

        UndoBarContent content =
                UndoBarContentFactory.create(
                        mContext, snapshot, getRemaining(snapshot), Collections.emptySet());
        assertEquals(mContext.getString(R.string.undo_bar_deleted_message), content.template);
        String expectedGroupsPart =
                mContext.getResources().getQuantityString(R.plurals.undo_bar_tab_groups_part, 1, 1);
        String expectedContent =
                mContext.getResources()
                        .getQuantityString(
                                R.plurals.undo_bar_tab_groups_and_tabs_part,
                                1,
                                expectedGroupsPart,
                                1);
        assertEquals(expectedContent, content.content);
        assertEquals(Snackbar.UMA_TAB_GROUP_DELETE_UNDO, content.umaType);
    }

    @Test
    public void testArchived_EmptyTitle_UsesPlaceholder() {
        UndoClosureSnapshot snapshot =
                forArchived(
                        Collections.emptyList(),
                        /* savedTabGroupSyncIds= */ List.of("sync-id-1"),
                        /* savedGroupTitle= */ "",
                        /* savedGroupTabCount= */ 3,
                        /* entryId= */ TabRestoreEntryId.INVALID_TAB_RESTORE_ENTRY_ID);

        UndoBarContent content =
                UndoBarContentFactory.create(
                        mContext, snapshot, getRemaining(snapshot), Collections.emptySet());
        assertEquals(
                mContext.getString(R.string.undo_bar_tab_group_closed_message), content.template);
        assertEquals(TabGroupTitleUtils.getDefaultTitle(mContext, 3), content.content);
        assertEquals(Snackbar.UMA_TAB_GROUP_DELETE_UNDO, content.umaType);
    }

    @Test
    public void testArchived_GroupNotFound_ShowsGenericGroupCount() {
        UndoClosureSnapshot snapshot =
                forArchived(
                        Collections.emptyList(),
                        /* savedTabGroupSyncIds= */ List.of("sync-id-1"),
                        /* savedGroupTitle= */ null,
                        /* savedGroupTabCount= */ 0,
                        /* entryId= */ TabRestoreEntryId.INVALID_TAB_RESTORE_ENTRY_ID);

        UndoBarContent content =
                UndoBarContentFactory.create(
                        mContext, snapshot, getRemaining(snapshot), Collections.emptySet());
        assertEquals(mContext.getString(R.string.undo_bar_closed_message), content.template);
        assertEquals(
                mContext.getResources().getQuantityString(R.plurals.undo_bar_tab_groups_part, 1, 1),
                content.content);
        assertEquals(Snackbar.UMA_TAB_GROUP_DELETE_UNDO, content.umaType);
    }

    /** Guards that a missing group title with closed tabs keeps the generic text. */
    @Test
    public void testArchived_GroupNotFoundWithTab_ShowsGenericText() {
        UndoClosureSnapshot snapshot =
                forArchived(
                        List.of(createClosedTab(1, "Tab 1", /* groupId= */ null)),
                        /* savedTabGroupSyncIds= */ List.of("sync-id-1"),
                        /* savedGroupTitle= */ null,
                        /* savedGroupTabCount= */ 0,
                        /* entryId= */ TabRestoreEntryId.INVALID_TAB_RESTORE_ENTRY_ID);

        UndoBarContent content =
                UndoBarContentFactory.create(
                        mContext, snapshot, getRemaining(snapshot), Collections.emptySet());
        assertEquals(mContext.getString(R.string.undo_bar_closed_message), content.template);
        String expectedGroupsPart =
                mContext.getResources().getQuantityString(R.plurals.undo_bar_tab_groups_part, 1, 1);
        assertEquals(
                mContext.getResources()
                        .getQuantityString(
                                R.plurals.undo_bar_tab_groups_and_tabs_part,
                                1,
                                expectedGroupsPart,
                                1),
                content.content);
        assertEquals(Snackbar.UMA_SINGLE_TAB_GROUP_DELETE_UNDO, content.umaType);
    }

    @Test
    public void testArchived_MultipleGroups() {
        UndoClosureSnapshot snapshot =
                forArchived(
                        Collections.emptyList(),
                        /* savedTabGroupSyncIds= */ List.of("sync-id-1", "sync-id-2"),
                        /* savedGroupTitle= */ null,
                        /* savedGroupTabCount= */ 0,
                        /* entryId= */ TabRestoreEntryId.INVALID_TAB_RESTORE_ENTRY_ID);

        UndoBarContent content =
                UndoBarContentFactory.create(
                        mContext, snapshot, getRemaining(snapshot), Collections.emptySet());
        assertEquals(mContext.getString(R.string.undo_bar_closed_message), content.template);
        assertEquals(
                mContext.getResources().getQuantityString(R.plurals.undo_bar_tab_groups_part, 2, 2),
                content.content);
        assertEquals(Snackbar.UMA_TAB_GROUP_DELETE_UNDO, content.umaType);
    }

    @Test
    public void testArchived_GroupAndTab() {
        UndoClosureSnapshot snapshot =
                forArchived(
                        List.of(createClosedTab(1, "Tab 1", /* groupId= */ null)),
                        /* savedTabGroupSyncIds= */ List.of("sync-id-1"),
                        /* savedGroupTitle= */ "Group 1",
                        /* savedGroupTabCount= */ 2,
                        /* entryId= */ TabRestoreEntryId.INVALID_TAB_RESTORE_ENTRY_ID);

        UndoBarContent content =
                UndoBarContentFactory.create(
                        mContext, snapshot, getRemaining(snapshot), Collections.emptySet());
        assertEquals(mContext.getString(R.string.undo_bar_closed_message), content.template);
        String expectedGroupsPart =
                mContext.getResources().getQuantityString(R.plurals.undo_bar_tab_groups_part, 1, 1);
        assertEquals(
                mContext.getResources()
                        .getQuantityString(
                                R.plurals.undo_bar_tab_groups_and_tabs_part,
                                1,
                                expectedGroupsPart,
                                1),
                content.content);
        assertEquals(Snackbar.UMA_SINGLE_TAB_GROUP_DELETE_UNDO, content.umaType);
    }

    @Test
    public void testArchived_MultipleGroupsAndTabs() {
        UndoClosureSnapshot snapshot =
                forArchived(
                        List.of(
                                createClosedTab(1, "Tab 1", /* groupId= */ null),
                                createClosedTab(2, "Tab 2", /* groupId= */ null)),
                        /* savedTabGroupSyncIds= */ List.of("sync-id-1", "sync-id-2"),
                        /* savedGroupTitle= */ null,
                        /* savedGroupTabCount= */ 0,
                        /* entryId= */ TabRestoreEntryId.INVALID_TAB_RESTORE_ENTRY_ID);

        UndoBarContent content =
                UndoBarContentFactory.create(
                        mContext, snapshot, getRemaining(snapshot), Collections.emptySet());
        assertEquals(mContext.getString(R.string.undo_bar_closed_message), content.template);
        String expectedGroupsPart =
                mContext.getResources().getQuantityString(R.plurals.undo_bar_tab_groups_part, 2, 2);
        assertEquals(
                mContext.getResources()
                        .getQuantityString(
                                R.plurals.undo_bar_tab_groups_and_tabs_part,
                                2,
                                expectedGroupsPart,
                                2),
                content.content);
        assertEquals(Snackbar.UMA_TAB_GROUP_DELETE_UNDO, content.umaType);
    }

    @Test
    public void testPartialResolution_UngroupedTabs_UsesRemainingTabTitle() {
        UndoClosureSnapshot snapshot =
                createTestSnapshot(
                        List.of(
                                createClosedTab(1, "Tab 1", /* groupId= */ null),
                                createClosedTab(2, "Tab 2", /* groupId= */ null)),
                        Collections.emptyMap(),
                        Collections.emptySet(),
                        Collections.emptySet(),
                        /* isTabGroupSyncEnabled= */ false,
                        /* isAllTabs= */ false);

        UndoBarContent content =
                UndoBarContentFactory.create(mContext, snapshot, Set.of(2), Collections.emptySet());
        assertEquals(mContext.getString(R.string.undo_bar_close_message), content.template);
        assertEquals("Tab 2", content.content);
        assertEquals(Snackbar.UMA_TAB_CLOSE_UNDO, content.umaType);
    }

    @Test
    public void testPartialUndo_HidingGroup_RestoredGroupShowsRemainingTab() {
        UndoClosureSnapshot snapshot =
                createTestSnapshot(
                        List.of(
                                createClosedTab(1, "Tab 1", GROUP_1),
                                createClosedTab(2, "Tab 2", GROUP_1)),
                        Map.of(GROUP_1, "Group 1"),
                        /* hidingGroupIds= */ Set.of(GROUP_1),
                        /* survivingGroupIds= */ Collections.emptySet(),
                        /* isTabGroupSyncEnabled= */ true,
                        /* isAllTabs= */ false);

        UndoBarContent content =
                UndoBarContentFactory.create(mContext, snapshot, Set.of(2), Set.of(GROUP_1));
        assertEquals(mContext.getString(R.string.undo_bar_close_message), content.template);
        assertEquals("Tab 2", content.content);
        assertEquals(Snackbar.UMA_TAB_CLOSE_UNDO, content.umaType);
    }

    @Test
    public void testGroupRestored_DeletingGroup() {
        UndoClosureSnapshot snapshot =
                createTestSnapshot(
                        List.of(createClosedTab(1, "Tab 1", GROUP_1)),
                        Map.of(GROUP_1, "Group 1"),
                        /* hidingGroupIds= */ Collections.emptySet(),
                        /* survivingGroupIds= */ Collections.emptySet(),
                        /* isTabGroupSyncEnabled= */ true,
                        /* isAllTabs= */ false);

        UndoBarContent content =
                UndoBarContentFactory.create(mContext, snapshot, Set.of(1), Set.of(GROUP_1));
        assertEquals(mContext.getString(R.string.undo_bar_close_message), content.template);
        assertEquals("Tab 1", content.content);
        assertEquals(Snackbar.UMA_TAB_CLOSE_UNDO, content.umaType);
    }

    private static ClosedTab createClosedTab(
            @TabId int id, String title, @Nullable TabGroupId groupId) {
        return new ClosedTab(
                id,
                title,
                groupId,
                /* indexInGroup= */ TabList.INVALID_TAB_INDEX,
                /* modelIndex= */ TabList.INVALID_TAB_INDEX,
                /* pinned= */ false,
                /* wasSelected= */ false);
    }

    private static Set<@TabId Integer> getRemaining(UndoClosureSnapshot snapshot) {
        Set<@TabId Integer> remaining = new LinkedHashSet<>();
        for (ClosedTab tab : snapshot.tabs) {
            remaining.add(tab.id);
        }
        return remaining;
    }

    private static UndoClosureSnapshot createTestSnapshot(
            List<ClosedTab> tabs,
            Map<TabGroupId, String> groupTitles,
            Set<TabGroupId> hidingGroupIds,
            Set<TabGroupId> survivingGroupIds,
            boolean isTabGroupSyncEnabled,
            boolean isAllTabs) {
        Map<TabGroupId, GroupData> groups = new HashMap<>();
        for (Map.Entry<TabGroupId, String> entry : groupTitles.entrySet()) {
            TabGroupId gid = entry.getKey();
            groups.put(
                    gid,
                    new GroupData(
                            entry.getValue(),
                            /* color= */ 0,
                            /* collapsed= */ false,
                            hidingGroupIds.contains(gid),
                            survivingGroupIds.contains(gid),
                            /* savedTabGroupSyncId= */ null));
        }
        return forTabModel(
                tabs,
                groups,
                isTabGroupSyncEnabled,
                isAllTabs,
                /* entryId= */ TabRestoreEntryId.INVALID_TAB_RESTORE_ENTRY_ID,
                /* closingSource= */ TabClosingSource.UNKNOWN,
                /* undoCallback= */ null);
    }
}
