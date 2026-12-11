// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab_ui.undo_tab_close_snackbar;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.tabmodel.undo.UndoClosureSnapshot.forTabModel;

import android.content.Context;
import android.util.SparseIntArray;

import androidx.test.core.app.ApplicationProvider;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.Config;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TabRestoreEntryId;
import org.chromium.chrome.browser.tab_ui.R;
import org.chromium.chrome.browser.tabmodel.TabClosingSource;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureCallback;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureSnapshot;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureSnapshot.ClosedTab;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureSnapshot.GroupData;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.tab_group_sync.TabGroupUiActionHandler;
import org.chromium.components.tab_groups.TabGroupId;

import java.util.Collections;
import java.util.List;
import java.util.Map;

/** Unit tests for {@link UndoClosureRestorer}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(manifest = Config.NONE)
public class UndoClosureRestorerUnitTest {
    private static final String TABLET_UNDO_USER_ACTION = "TabletTabStrip.UndoCloseTab";
    private static final String TAB_STRIP_UNDO_USER_ACTION = "TabStrip.UndoCloseTab";
    private static final String GRID_TAB_SWITCHER_UNDO_TAB_USER_ACTION =
            "GridTabSwitch.UndoCloseTab";
    private static final String GRID_TAB_SWITCHER_UNDO_GROUP_USER_ACTION =
            "GridTabSwitcher.UndoCloseTabGroup";
    private static final String VERTICAL_TABS_UNDO_TAB_USER_ACTION =
            "Android.VerticalTabs.UndoCloseTab";
    private static final String VERTICAL_TABS_UNDO_GROUP_USER_ACTION =
            "Android.VerticalTabs.UndoCloseTabGroup";

    private static final TabGroupId GROUP_ID_1 = TabGroupId.generateNew();
    private static final TabGroupId GROUP_ID_2 = TabGroupId.generateNew();

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private TabModel mTabModel;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private TabGroupUiActionHandler mTabGroupUiActionHandler;
    @Mock private UndoClosureCallback mUndoCallback;
    @Captor private ArgumentCaptor<Snackbar> mSnackbarCaptor;
    @Captor private ArgumentCaptor<SparseIntArray> mOldToNewTabIdsCaptor;

    private Context mContext;
    private UserActionTester mUserActionTester;

    @Before
    public void setUp() {
        mContext = ApplicationProvider.getApplicationContext();
        mUserActionTester = new UserActionTester();
    }

    @After
    public void tearDown() {
        mUserActionTester.tearDown();
    }

    @Test
    public void testRestoreSuccess_TabletTabStrip_RecordsUserActionAndRunsCallback() {
        UndoClosureSnapshot snapshot =
                createSnapshot(
                        List.of(createClosedTab(10, "Tab 1")),
                        TabClosingSource.TABLET_TAB_STRIP,
                        mUndoCallback);
        when(mTabModel.restoreClosedTabsForUndo(
                        snapshot, /* reselect= */ true, mTabGroupUiActionHandler))
                .thenReturn(new int[] {101});

        assertTrue(
                UndoClosureRestorer.restoreClosure(
                        mTabModel,
                        snapshot,
                        /* reselect= */ true,
                        mContext,
                        mSnackbarManager,
                        mTabGroupUiActionHandler));

        assertEquals(1, mUserActionTester.getActionCount(TABLET_UNDO_USER_ACTION));
        verify(mUndoCallback).onUndo(mOldToNewTabIdsCaptor.capture());
        SparseIntArray oldToNewTabIds = mOldToNewTabIdsCaptor.getValue();
        assertEquals(1, oldToNewTabIds.size());
        assertEquals(101, oldToNewTabIds.get(10, Tab.INVALID_TAB_ID));
        verify(mSnackbarManager, never()).showSnackbar(any());
    }

    @Test
    public void testRestoreSuccess_NonTabletSource_DoesNotRecordTabletUserAction() {
        UndoClosureSnapshot snapshot =
                createSnapshot(
                        List.of(createClosedTab(10, "Tab 1"), createClosedTab(20, "Tab 2")),
                        TabClosingSource.UNKNOWN,
                        /* undoCallback= */ null);
        when(mTabModel.restoreClosedTabsForUndo(
                        snapshot, /* reselect= */ false, /* tabGroupUiActionHandler= */ null))
                .thenReturn(new int[] {Tab.INVALID_TAB_ID, 0});

        assertTrue(
                UndoClosureRestorer.restoreClosure(
                        mTabModel,
                        snapshot,
                        /* reselect= */ false,
                        mContext,
                        mSnackbarManager,
                        /* tabGroupUiActionHandler= */ null));

        assertEquals(0, mUserActionTester.getActionCount(TABLET_UNDO_USER_ACTION));
        verify(mSnackbarManager, never()).showSnackbar(any());
    }

    @Test
    public void testRestorePartialSuccess_SkipsInvalidTabIdsInUndoCallback() {
        UndoClosureSnapshot snapshot =
                createSnapshot(
                        List.of(
                                createClosedTab(10, "Tab 1"),
                                createClosedTab(20, "Tab 2"),
                                createClosedTab(30, "Tab 3")),
                        TabClosingSource.UNKNOWN,
                        mUndoCallback);
        when(mTabModel.restoreClosedTabsForUndo(
                        snapshot, /* reselect= */ false, /* tabGroupUiActionHandler= */ null))
                .thenReturn(new int[] {101, Tab.INVALID_TAB_ID, 303});

        assertTrue(
                UndoClosureRestorer.restoreClosure(
                        mTabModel,
                        snapshot,
                        /* reselect= */ false,
                        mContext,
                        mSnackbarManager,
                        /* tabGroupUiActionHandler= */ null));

        verify(mUndoCallback).onUndo(mOldToNewTabIdsCaptor.capture());
        SparseIntArray oldToNewTabIds = mOldToNewTabIdsCaptor.getValue();
        assertEquals(2, oldToNewTabIds.size());
        assertEquals(101, oldToNewTabIds.get(10, Tab.INVALID_TAB_ID));
        assertEquals(303, oldToNewTabIds.get(30, Tab.INVALID_TAB_ID));
        verify(mSnackbarManager, never()).showSnackbar(any());
    }

    @Test
    public void testRestoreFailure_ShowsFailureNotificationSnackbar() {
        UndoClosureSnapshot snapshot =
                createSnapshot(
                        List.of(createClosedTab(10, "Tab 1"), createClosedTab(20, "Tab 2")),
                        TabClosingSource.TABLET_TAB_STRIP,
                        mUndoCallback);
        when(mTabModel.restoreClosedTabsForUndo(
                        snapshot, /* reselect= */ true, /* tabGroupUiActionHandler= */ null))
                .thenReturn(new int[] {Tab.INVALID_TAB_ID, Tab.INVALID_TAB_ID});

        assertFalse(
                UndoClosureRestorer.restoreClosure(
                        mTabModel,
                        snapshot,
                        /* reselect= */ true,
                        mContext,
                        mSnackbarManager,
                        /* tabGroupUiActionHandler= */ null));

        assertEquals(0, mUserActionTester.getActionCount(TABLET_UNDO_USER_ACTION));
        verify(mUndoCallback, never()).onUndo(any());
        verify(mSnackbarManager).showSnackbar(mSnackbarCaptor.capture());

        Snackbar snackbar = mSnackbarCaptor.getValue();
        String expectedMessage = mContext.getString(R.string.undo_tabs_restore_failed_message);
        assertEquals(Snackbar.UMA_TAB_CLOSE_UNDO, snackbar.getIdentifierForTesting());
        assertEquals(expectedMessage, snackbar.getTextForTesting());
        assertNull(snackbar.getController());
        assertNull(snackbar.getActionText());
        assertEquals(
                Snackbar.make(
                        expectedMessage,
                        /* controller= */ null,
                        Snackbar.TYPE_NOTIFICATION,
                        Snackbar.UMA_TAB_CLOSE_UNDO),
                snackbar);
    }

    @Test
    public void testRestoreFailure_SingleTab_ShowsSingularFailureNotificationSnackbar() {
        UndoClosureSnapshot snapshot =
                createSnapshot(
                        List.of(createClosedTab(10, "Tab 1")),
                        TabClosingSource.UNKNOWN,
                        /* undoCallback= */ null);
        when(mTabModel.restoreClosedTabsForUndo(
                        snapshot, /* reselect= */ false, /* tabGroupUiActionHandler= */ null))
                .thenReturn(new int[] {Tab.INVALID_TAB_ID});

        assertFalse(
                UndoClosureRestorer.restoreClosure(
                        mTabModel,
                        snapshot,
                        /* reselect= */ false,
                        mContext,
                        mSnackbarManager,
                        /* tabGroupUiActionHandler= */ null));

        verify(mSnackbarManager).showSnackbar(mSnackbarCaptor.capture());
        String expectedMessage = mContext.getString(R.string.undo_tab_restore_failed_message);
        assertEquals(expectedMessage, mSnackbarCaptor.getValue().getTextForTesting());
    }

    @Test
    public void testRestoreFailure_NullSnackbarManager_ReturnsFalseWithoutThrowing() {
        UndoClosureSnapshot snapshot =
                createSnapshot(
                        List.of(createClosedTab(10, "Tab 1")),
                        TabClosingSource.UNKNOWN,
                        /* undoCallback= */ null);
        when(mTabModel.restoreClosedTabsForUndo(
                        snapshot, /* reselect= */ false, /* tabGroupUiActionHandler= */ null))
                .thenReturn(new int[] {Tab.INVALID_TAB_ID});

        assertFalse(
                UndoClosureRestorer.restoreClosure(
                        mTabModel,
                        snapshot,
                        /* reselect= */ false,
                        mContext,
                        /* snackbarManager= */ null,
                        /* tabGroupUiActionHandler= */ null));
    }

    @Test
    public void testRestoreSuccess_SingleUngroupedTab_RecordsSourceUserAction() {
        List<ClosedTab> singleTab = List.of(createClosedTab(10, "Tab 1"));
        assertUndoAction(
                createSnapshot(
                        singleTab,
                        TabClosingSource.BOTTOM_TAB_GROUP_STRIP,
                        /* undoCallback= */ null),
                TAB_STRIP_UNDO_USER_ACTION);
        assertUndoAction(
                createSnapshot(
                        singleTab, TabClosingSource.GRID_TAB_SWITCHER, /* undoCallback= */ null),
                GRID_TAB_SWITCHER_UNDO_TAB_USER_ACTION);
        assertUndoAction(
                createSnapshot(
                        singleTab, TabClosingSource.VERTICAL_TAB_STRIP, /* undoCallback= */ null),
                VERTICAL_TABS_UNDO_TAB_USER_ACTION);
        assertUndoAction(
                createSnapshot(singleTab, TabClosingSource.UNKNOWN, /* undoCallback= */ null),
                /* expectedAction= */ null);
    }

    @Test
    public void testRestoreSuccess_SingleTabFromSurvivingGroup_RecordsSingleTabUserAction() {
        List<ClosedTab> singleGroupedTab = List.of(createClosedTab(10, "Tab 1", GROUP_ID_1));
        Map<TabGroupId, GroupData> survivingGroup =
                Map.of(GROUP_ID_1, createGroupData(/* survivesInModel= */ true));
        assertUndoAction(
                createSnapshot(
                        singleGroupedTab,
                        survivingGroup,
                        /* isAllTabs= */ false,
                        TabClosingSource.BOTTOM_TAB_GROUP_STRIP,
                        /* undoCallback= */ null),
                TAB_STRIP_UNDO_USER_ACTION);
        assertUndoAction(
                createSnapshot(
                        singleGroupedTab,
                        survivingGroup,
                        /* isAllTabs= */ false,
                        TabClosingSource.GRID_TAB_SWITCHER,
                        /* undoCallback= */ null),
                GRID_TAB_SWITCHER_UNDO_TAB_USER_ACTION);
        assertUndoAction(
                createSnapshot(
                        singleGroupedTab,
                        survivingGroup,
                        /* isAllTabs= */ false,
                        TabClosingSource.VERTICAL_TAB_STRIP,
                        /* undoCallback= */ null),
                VERTICAL_TABS_UNDO_TAB_USER_ACTION);
    }

    @Test
    public void testRestoreSuccess_SingleWholeGroup_GridAndVerticalRecordGroupAction() {
        List<ClosedTab> singleTabGroup = List.of(createClosedTab(10, "Tab 1", GROUP_ID_1));
        List<ClosedTab> multiTabGroup =
                List.of(
                        createClosedTab(10, "Tab 1", GROUP_ID_1),
                        createClosedTab(20, "Tab 2", GROUP_ID_1));
        Map<TabGroupId, GroupData> wholeGroup =
                Map.of(GROUP_ID_1, createGroupData(/* survivesInModel= */ false));

        for (List<ClosedTab> tabs : List.of(singleTabGroup, multiTabGroup)) {
            assertUndoAction(
                    createSnapshot(
                            tabs,
                            wholeGroup,
                            /* isAllTabs= */ false,
                            TabClosingSource.GRID_TAB_SWITCHER,
                            /* undoCallback= */ null),
                    GRID_TAB_SWITCHER_UNDO_GROUP_USER_ACTION);
            assertUndoAction(
                    createSnapshot(
                            tabs,
                            wholeGroup,
                            /* isAllTabs= */ false,
                            TabClosingSource.VERTICAL_TAB_STRIP,
                            /* undoCallback= */ null),
                    VERTICAL_TABS_UNDO_GROUP_USER_ACTION);
        }
        assertUndoAction(
                createSnapshot(
                        multiTabGroup,
                        wholeGroup,
                        /* isAllTabs= */ false,
                        TabClosingSource.UNKNOWN,
                        /* undoCallback= */ null),
                /* expectedAction= */ null);
    }

    @Test
    public void testRestoreSuccess_SingleWholeGroup_BottomTabGroupStripRecordsOnlySingleTab() {
        Map<TabGroupId, GroupData> wholeGroup =
                Map.of(GROUP_ID_1, createGroupData(/* survivesInModel= */ false));
        assertUndoAction(
                createSnapshot(
                        List.of(createClosedTab(10, "Tab 1", GROUP_ID_1)),
                        wholeGroup,
                        /* isAllTabs= */ false,
                        TabClosingSource.BOTTOM_TAB_GROUP_STRIP,
                        /* undoCallback= */ null),
                TAB_STRIP_UNDO_USER_ACTION);
        assertUndoAction(
                createSnapshot(
                        List.of(
                                createClosedTab(10, "Tab 1", GROUP_ID_1),
                                createClosedTab(20, "Tab 2", GROUP_ID_1)),
                        wholeGroup,
                        /* isAllTabs= */ false,
                        TabClosingSource.BOTTOM_TAB_GROUP_STRIP,
                        /* undoCallback= */ null),
                /* expectedAction= */ null);
    }

    @Test
    public void testRestoreSuccess_IsAllTabs_DoesNotRecordNonTabletUserActions() {
        List<ClosedTab> singleTab = List.of(createClosedTab(10, "Tab 1"));
        List<ClosedTab> singleTabGroup = List.of(createClosedTab(10, "Tab 1", GROUP_ID_1));
        Map<TabGroupId, GroupData> wholeGroup =
                Map.of(GROUP_ID_1, createGroupData(/* survivesInModel= */ false));

        @TabClosingSource
        int[] sources = {
            TabClosingSource.BOTTOM_TAB_GROUP_STRIP,
            TabClosingSource.GRID_TAB_SWITCHER,
            TabClosingSource.VERTICAL_TAB_STRIP,
        };
        for (@TabClosingSource int source : sources) {
            assertUndoAction(
                    createSnapshot(
                            singleTab,
                            Collections.emptyMap(),
                            /* isAllTabs= */ true,
                            source,
                            /* undoCallback= */ null),
                    /* expectedAction= */ null);
            assertUndoAction(
                    createSnapshot(
                            singleTabGroup,
                            wholeGroup,
                            /* isAllTabs= */ true,
                            source,
                            /* undoCallback= */ null),
                    /* expectedAction= */ null);
        }
    }

    @Test
    public void testRestoreSuccess_MixedClosureOrMultipleGroups_DoesNotRecordUserAction() {
        List<ClosedTab> mixedTabs =
                List.of(createClosedTab(10, "Tab 1", GROUP_ID_1), createClosedTab(20, "Tab 2"));
        Map<TabGroupId, GroupData> singleWholeGroup =
                Map.of(GROUP_ID_1, createGroupData(/* survivesInModel= */ false));

        List<ClosedTab> multiGroupTabs =
                List.of(
                        createClosedTab(10, "Tab 1", GROUP_ID_1),
                        createClosedTab(20, "Tab 2", GROUP_ID_2));
        Map<TabGroupId, GroupData> twoWholeGroups =
                Map.of(
                        GROUP_ID_1,
                        createGroupData(/* survivesInModel= */ false),
                        GROUP_ID_2,
                        createGroupData(/* survivesInModel= */ false));

        List<ClosedTab> multiUngroupedTabs =
                List.of(createClosedTab(10, "Tab 1"), createClosedTab(20, "Tab 2"));

        @TabClosingSource
        int[] sources = {
            TabClosingSource.BOTTOM_TAB_GROUP_STRIP,
            TabClosingSource.GRID_TAB_SWITCHER,
            TabClosingSource.VERTICAL_TAB_STRIP,
        };
        for (@TabClosingSource int source : sources) {
            assertUndoAction(
                    createSnapshot(
                            mixedTabs,
                            singleWholeGroup,
                            /* isAllTabs= */ false,
                            source,
                            /* undoCallback= */ null),
                    /* expectedAction= */ null);
            assertUndoAction(
                    createSnapshot(
                            multiGroupTabs,
                            twoWholeGroups,
                            /* isAllTabs= */ false,
                            source,
                            /* undoCallback= */ null),
                    /* expectedAction= */ null);
            assertUndoAction(
                    createSnapshot(
                            multiUngroupedTabs,
                            Collections.emptyMap(),
                            /* isAllTabs= */ false,
                            source,
                            /* undoCallback= */ null),
                    /* expectedAction= */ null);
        }
    }

    private void assertUndoAction(UndoClosureSnapshot snapshot, @Nullable String expectedAction) {
        when(mTabModel.restoreClosedTabsForUndo(
                        snapshot, /* reselect= */ false, /* tabGroupUiActionHandler= */ null))
                .thenReturn(new int[] {101});
        int startIndex = mUserActionTester.getActions().size();

        assertTrue(
                UndoClosureRestorer.restoreClosure(
                        mTabModel,
                        snapshot,
                        /* reselect= */ false,
                        mContext,
                        mSnackbarManager,
                        /* tabGroupUiActionHandler= */ null));

        List<String> actions = mUserActionTester.getActions();
        List<String> recorded = actions.subList(startIndex, actions.size());
        assertEquals(
                expectedAction == null ? Collections.emptyList() : List.of(expectedAction),
                recorded);
    }

    private static ClosedTab createClosedTab(@TabId int id, String title) {
        return createClosedTab(id, title, /* groupId= */ null);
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

    private static GroupData createGroupData(boolean survivesInModel) {
        return new GroupData(
                /* title= */ "Group",
                /* color= */ 0,
                /* collapsed= */ false,
                /* isHiding= */ false,
                survivesInModel,
                /* savedTabGroupSyncId= */ null);
    }

    private static UndoClosureSnapshot createSnapshot(
            List<ClosedTab> tabs,
            @TabClosingSource int closingSource,
            @Nullable UndoClosureCallback undoCallback) {
        return createSnapshot(
                tabs, Collections.emptyMap(), /* isAllTabs= */ false, closingSource, undoCallback);
    }

    private static UndoClosureSnapshot createSnapshot(
            List<ClosedTab> tabs,
            Map<TabGroupId, GroupData> groups,
            boolean isAllTabs,
            @TabClosingSource int closingSource,
            @Nullable UndoClosureCallback undoCallback) {
        return forTabModel(
                tabs,
                groups,
                /* isTabGroupSyncEnabled= */ false,
                isAllTabs,
                /* entryId= */ TabRestoreEntryId.INVALID_TAB_RESTORE_ENTRY_ID,
                closingSource,
                undoCallback);
    }
}
