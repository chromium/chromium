// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab_ui;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import static org.chromium.components.tab_group_sync.SyncedGroupTestHelper.SYNC_GROUP_ID1;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.Callback;
import org.chromium.base.DeviceInfo;
import org.chromium.base.Token;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.layouts.LayoutManager;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab_ui.TabSwitcherUtils.HubShowReason;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.OpeningSource;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_group_sync.TabGroupUiActionHandler;
import org.chromium.components.tab_groups.TabGroupId;

import java.util.List;

/** Unit tests for {@link TabSwitcherUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabSwitcherUtilsUnitTest {
    private static final int TAB_ID_1 = 9;
    private static final Token TAB_GROUP_ID_1 = new Token(12, 34);

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TabModel mTabModel;
    @Mock private Tab mTab;
    @Mock private LayoutManager mLayoutManager;
    @Mock private TabGroupSyncService mTabGroupSyncService;
    @Mock private TabGroupUiActionHandler mTabGroupUiActionHandler;
    @Mock private Callback<Token> mRequestOpenTabGroupDialog;

    @Before
    public void setUp() {
        when(mTabModelSelector.getModel(false)).thenReturn(mTabModel);
        when(mTabModel.getCount()).thenReturn(1);
        when(mTabModel.iterator()).thenAnswer(inv -> List.of(mTab).iterator());
        when(mTabModel.getTabAt(0)).thenReturn(mTab);
        when(mTabModel.getTabById(TAB_ID_1)).thenReturn(mTab);
        when(mTab.getId()).thenReturn(TAB_ID_1);

        when(mLayoutManager.isLayoutVisible(LayoutType.HUB)).thenReturn(true);
    }

    @After
    public void tearDown() {
        DeviceInfo.resetIsDesktopForTesting();
    }

    @Test
    public void testFocusTab() {
        TabSwitcherUtils.hideTabSwitcherAndShowTab(TAB_ID_1, mTabModelSelector, mLayoutManager);
        verify(mTabModelSelector).selectModel(false);
        verify(mTabModel).setIndex(eq(0), eq(TabSelectionType.FROM_USER));
        verify(mLayoutManager).showLayout(eq(LayoutType.BROWSING), eq(false));
    }

    @Test
    public void testFocusTabGroup_nullGroup() {
        TabSwitcherUtils.focusTabGroup(
                SYNC_GROUP_ID1,
                mTabGroupSyncService,
                mTabGroupUiActionHandler,
                mTabModel,
                mRequestOpenTabGroupDialog);

        verifyNoInteractions(mRequestOpenTabGroupDialog);
    }

    @Test
    public void testFocusTabGroup_currentlyHidden() {
        SavedTabGroup syncGroup1 = new SavedTabGroup();
        syncGroup1.syncId = SYNC_GROUP_ID1;
        SavedTabGroup syncGroup2 = new SavedTabGroup();
        syncGroup2.localId = new LocalTabGroupId(TabGroupId.fromRawToken(TAB_GROUP_ID_1));
        when(mTabGroupSyncService.getGroup(SYNC_GROUP_ID1)).thenReturn(syncGroup1);
        when(mTabModel.containsTabGroup(TabGroupId.fromOptionalToken(TAB_GROUP_ID_1)))
                .thenReturn(true);
        doAnswer(
                        invocation -> {
                            Mockito.reset(mTabGroupSyncService);
                            when(mTabGroupSyncService.getGroup(SYNC_GROUP_ID1))
                                    .thenReturn(syncGroup2);
                            return true;
                        })
                .when(mTabGroupUiActionHandler)
                .openTabGroup(SYNC_GROUP_ID1, OpeningSource.OPENED_FROM_REVISIT_UI);

        TabSwitcherUtils.focusTabGroup(
                SYNC_GROUP_ID1,
                mTabGroupSyncService,
                mTabGroupUiActionHandler,
                mTabModel,
                mRequestOpenTabGroupDialog);

        verify(mRequestOpenTabGroupDialog).onResult(TAB_GROUP_ID_1);
    }

    @Test
    public void testFocusTabGroup_groupDoesNotExist() {
        SavedTabGroup syncGroup = new SavedTabGroup();
        syncGroup.localId = new LocalTabGroupId(TabGroupId.fromRawToken(TAB_GROUP_ID_1));
        when(mTabGroupSyncService.getGroup(SYNC_GROUP_ID1)).thenReturn(syncGroup);
        when(mTabModel.containsTabGroup(TabGroupId.fromOptionalToken(TAB_GROUP_ID_1)))
                .thenReturn(false);

        TabSwitcherUtils.focusTabGroup(
                SYNC_GROUP_ID1,
                mTabGroupSyncService,
                mTabGroupUiActionHandler,
                mTabModel,
                mRequestOpenTabGroupDialog);

        verifyNoInteractions(mTabGroupUiActionHandler);
        verifyNoInteractions(mRequestOpenTabGroupDialog);
    }

    @Test
    public void testFocusTabGroup_alreadyOpen() {
        SavedTabGroup syncGroup = new SavedTabGroup();
        syncGroup.localId = new LocalTabGroupId(TabGroupId.fromRawToken(TAB_GROUP_ID_1));
        when(mTabGroupSyncService.getGroup(SYNC_GROUP_ID1)).thenReturn(syncGroup);
        when(mTabModel.containsTabGroup(TabGroupId.fromOptionalToken(TAB_GROUP_ID_1)))
                .thenReturn(true);

        TabSwitcherUtils.focusTabGroup(
                SYNC_GROUP_ID1,
                mTabGroupSyncService,
                mTabGroupUiActionHandler,
                mTabModel,
                mRequestOpenTabGroupDialog);

        verifyNoInteractions(mTabGroupUiActionHandler);
        verify(mRequestOpenTabGroupDialog).onResult(TAB_GROUP_ID_1);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.DISABLE_GRID_TAB_SWITCHER)
    public void testIsGridTabSwitcherDisabled_featureDisabled_returnsFalse() {
        DeviceInfo.setIsDesktopForTesting(true);
        assertFalse(TabSwitcherUtils.isGridTabSwitcherDisabled());

        DeviceInfo.setIsDesktopForTesting(false);
        assertFalse(TabSwitcherUtils.isGridTabSwitcherDisabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.DISABLE_GRID_TAB_SWITCHER)
    public void testIsGridTabSwitcherDisabled_featureEnabled_desktopOnly() {
        DeviceInfo.setIsDesktopForTesting(true);
        assertTrue(TabSwitcherUtils.isGridTabSwitcherDisabled());

        DeviceInfo.setIsDesktopForTesting(false);
        assertFalse(TabSwitcherUtils.isGridTabSwitcherDisabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.DISABLE_GRID_TAB_SWITCHER)
    public void testNavigateToTabSwitcher_disabledOnDesktop_runsCallbackAndDoesNotShowHub() {
        DeviceInfo.setIsDesktopForTesting(true);
        when(mLayoutManager.isLayoutVisible(LayoutType.HUB)).thenReturn(false);
        Runnable callback = mock(Runnable.class);
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder().expectNoRecords("Android.Hub.ShowReason").build();

        TabSwitcherUtils.navigateToTabSwitcher(
                mLayoutManager, /* animate= */ false, HubShowReason.QUICK_DELETE, callback);

        verify(callback).run();
        verify(mLayoutManager, never()).showLayout(eq(LayoutType.HUB), anyBoolean());
        watcher.assertExpected();
    }

    @Test
    public void testNavigateToTabSwitcher_enabledOnPhone_showsHub() {
        DeviceInfo.setIsDesktopForTesting(false);
        when(mLayoutManager.isLayoutVisible(LayoutType.HUB)).thenReturn(false);
        Runnable callback = mock(Runnable.class);
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Hub.ShowReason", HubShowReason.QUICK_DELETE);

        TabSwitcherUtils.navigateToTabSwitcher(
                mLayoutManager, /* animate= */ false, HubShowReason.QUICK_DELETE, callback);

        verify(mLayoutManager).showLayout(eq(LayoutType.HUB), eq(false));
        verify(callback, never()).run();
        watcher.assertExpected();
    }

    @Test
    public void testNavigateToTabSwitcher_alreadyVisible_doesNotRecordShowReason() {
        DeviceInfo.setIsDesktopForTesting(false);
        when(mLayoutManager.isLayoutVisible(LayoutType.HUB)).thenReturn(true);
        Runnable callback = mock(Runnable.class);
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder().expectNoRecords("Android.Hub.ShowReason").build();

        TabSwitcherUtils.navigateToTabSwitcher(
                mLayoutManager, /* animate= */ false, HubShowReason.QUICK_DELETE, callback);

        verify(callback).run();
        verify(mLayoutManager, never()).showLayout(eq(LayoutType.HUB), anyBoolean());
        watcher.assertExpected();
    }

    @Test
    public void testRecordHubShowReason_notVisibleAndNotQueued_records() {
        when(mLayoutManager.isLayoutVisible(LayoutType.HUB)).thenReturn(false);
        when(mLayoutManager.getNextLayoutType()).thenReturn(LayoutType.BROWSING);
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Hub.ShowReason", HubShowReason.TOOLBAR_BUTTON);

        TabSwitcherUtils.recordHubShowReason(mLayoutManager, HubShowReason.TOOLBAR_BUTTON);

        watcher.assertExpected();
    }

    @Test
    public void testRecordHubShowReason_visibleAndNotStartingToHide_doesNotRecord() {
        when(mLayoutManager.isLayoutVisible(LayoutType.HUB)).thenReturn(true);
        when(mLayoutManager.isLayoutStartingToHide(LayoutType.HUB)).thenReturn(false);
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder().expectNoRecords("Android.Hub.ShowReason").build();

        TabSwitcherUtils.recordHubShowReason(mLayoutManager, HubShowReason.TOOLBAR_BUTTON);

        watcher.assertExpected();
    }

    @Test
    public void testRecordHubShowReason_visibleAndStartingToHide_records() {
        when(mLayoutManager.isLayoutVisible(LayoutType.HUB)).thenReturn(true);
        when(mLayoutManager.isLayoutStartingToHide(LayoutType.HUB)).thenReturn(true);
        when(mLayoutManager.getNextLayoutType()).thenReturn(LayoutType.BROWSING);
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Hub.ShowReason", HubShowReason.TAB_CLOSED);

        TabSwitcherUtils.recordHubShowReason(mLayoutManager, HubShowReason.TAB_CLOSED);

        watcher.assertExpected();
    }

    @Test
    public void testRecordHubShowReason_startingToHideAndHubQueued_doesNotRecord() {
        when(mLayoutManager.isLayoutVisible(LayoutType.HUB)).thenReturn(true);
        when(mLayoutManager.isLayoutStartingToHide(LayoutType.HUB)).thenReturn(true);
        when(mLayoutManager.getNextLayoutType()).thenReturn(LayoutType.HUB);
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder().expectNoRecords("Android.Hub.ShowReason").build();

        TabSwitcherUtils.recordHubShowReason(mLayoutManager, HubShowReason.TAB_CLOSED);

        watcher.assertExpected();
    }

    @Test
    public void testRecordHubShowReason_notVisibleAndHubQueued_doesNotRecord() {
        when(mLayoutManager.isLayoutVisible(LayoutType.HUB)).thenReturn(false);
        when(mLayoutManager.getNextLayoutType()).thenReturn(LayoutType.HUB);
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder().expectNoRecords("Android.Hub.ShowReason").build();

        TabSwitcherUtils.recordHubShowReason(mLayoutManager, HubShowReason.TOOLBAR_BUTTON);

        watcher.assertExpected();
    }

    @Test
    public void testShowHubLayout_recordsBeforeShowLayoutMutatesNextLayoutType() {
        when(mLayoutManager.isLayoutVisible(LayoutType.HUB)).thenReturn(false);
        when(mLayoutManager.getNextLayoutType()).thenReturn(LayoutType.BROWSING);
        doAnswer(
                        inv -> {
                            when(mLayoutManager.getNextLayoutType()).thenReturn(LayoutType.HUB);
                            return null;
                        })
                .when(mLayoutManager)
                .showLayout(LayoutType.HUB, true);
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Hub.ShowReason", HubShowReason.TAB_CLOSED);

        TabSwitcherUtils.showHubLayout(
                mLayoutManager, /* animate= */ true, HubShowReason.TAB_CLOSED);

        verify(mLayoutManager).showLayout(LayoutType.HUB, true);
        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.DISABLE_GRID_TAB_SWITCHER)
    public void testFocusTabGroup_disabledOnDesktop_selectsTabAndDoesNotOpenDialog() {
        DeviceInfo.setIsDesktopForTesting(true);
        SavedTabGroup syncGroup = new SavedTabGroup();
        syncGroup.localId = new LocalTabGroupId(TabGroupId.fromRawToken(TAB_GROUP_ID_1));
        when(mTabGroupSyncService.getGroup(SYNC_GROUP_ID1)).thenReturn(syncGroup);
        when(mTabModel.containsTabGroup(TabGroupId.fromOptionalToken(TAB_GROUP_ID_1)))
                .thenReturn(true);
        when(mTabModel.getTabsInGroup(TabGroupId.fromOptionalToken(TAB_GROUP_ID_1)))
                .thenReturn(List.of(mTab));
        when(mTabModel.indexOf(mTab)).thenReturn(0);

        TabSwitcherUtils.focusTabGroup(
                SYNC_GROUP_ID1,
                mTabGroupSyncService,
                mTabGroupUiActionHandler,
                mTabModel,
                mRequestOpenTabGroupDialog);

        verify(mTabModel).setIndex(eq(0), eq(TabSelectionType.FROM_USER));
        verifyNoInteractions(mRequestOpenTabGroupDialog);
    }
}
