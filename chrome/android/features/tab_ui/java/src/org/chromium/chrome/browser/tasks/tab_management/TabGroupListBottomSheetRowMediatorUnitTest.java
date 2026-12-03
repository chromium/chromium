// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
package org.chromium.chrome.browser.tasks.tab_management;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isNull;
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
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ContextUtils;
import org.chromium.base.Token;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestrator;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestratorFactory;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabGroupMergeNotificationType;
import org.chromium.chrome.browser.tabmodel.TabGroupUtils.TabMovedCallback;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabUngrouper;
import org.chromium.chrome.browser.tabwindow.ProfileTabWindowLookup;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.browser.tasks.tab_management.TabGroupRowView.TabGroupRowViewTitleData;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.OpeningSource;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.SavedTabGroupTab;
import org.chromium.components.tab_group_sync.SyncedGroupTestHelper;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_group_sync.TabGroupUiActionHandler;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/** Unit tests for {@link TabGroupListBottomSheetRowMediator}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS)
public class TabGroupListBottomSheetRowMediatorUnitTest {
    private static final String TEST_SYNC_ID = "testSyncId";
    private static final int TEST_COLOR = 0;
    private static final String TEST_TITLE = "testTitle";
    private static final long TEST_UPDATE_TIME = 123456789L;
    private static final int TEST_LOCAL_ID = 1;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private TabGroupSyncService mTabGroupSyncService;
    @Mock private TabGroupUiActionHandler mTabGroupUiActionHandler;
    @Mock private TabMovedCallback mTabMovedCallback;
    @Mock private FaviconResolver mFaviconResolver;
    @Mock private Runnable mOnClickRunnable;
    @Mock private Profile mProfile;
    @Mock private TabModel mTabModel;
    @Mock private TabUngrouper mTabUngrouper;
    @Mock private Tab mTab;
    @Mock private TabWindowManager mTabWindowManager;
    @Mock private ProfileTabWindowLookup mProfileTabWindowLookup;
    @Mock private MultiInstanceOrchestrator mMultiInstanceOrchestrator;

    private final Token mToken = Token.createRandom();
    private Context mContext;
    private List<Tab> mTabs;
    private SavedTabGroup mSavedTabGroup;
    private TabGroupListBottomSheetRowMediator mMediator;

    @Before
    public void setUp() {
        mContext = ContextUtils.getApplicationContext();
        mTabs = new ArrayList<>();
        mTabs.add(mTab);

        SavedTabGroupTab savedTabGroupTab = new SavedTabGroupTab();
        List<SavedTabGroupTab> savedTabs = List.of(savedTabGroupTab);
        SyncedGroupTestHelper helper = new SyncedGroupTestHelper(mTabGroupSyncService);
        mSavedTabGroup = helper.newTabGroup(TEST_SYNC_ID);
        mSavedTabGroup.localId = new LocalTabGroupId(TabGroupId.fromRawToken(mToken));
        mSavedTabGroup.syncId = TEST_SYNC_ID;
        mSavedTabGroup.color = TEST_COLOR;
        mSavedTabGroup.title = TEST_TITLE;
        mSavedTabGroup.updateTimeMs = TEST_UPDATE_TIME;
        mSavedTabGroup.savedTabs = savedTabs;
        savedTabGroupTab.localId = TEST_LOCAL_ID;

        when(mTab.getId()).thenReturn(TEST_LOCAL_ID);
        when(mTabModel.getProfile()).thenReturn(mProfile);
        when(mTabModel.getTabUngrouper()).thenReturn(mTabUngrouper);
        when(mTabModel.getTabById(TEST_LOCAL_ID)).thenReturn(mTab);
        when(mTabModel.containsTabGroup(TabGroupId.fromOptionalToken(mToken))).thenReturn(true);
        when(mTabModel.getTabsInGroup(TabGroupId.fromOptionalToken(mToken)))
                .thenReturn(List.of(mTab));

        GroupWindowInfo groupInfo =
                GroupWindowInfo.forSyncedGroup(
                        mContext,
                        mTabModel,
                        mSavedTabGroup,
                        GroupWindowState.IN_CURRENT,
                        Collections.emptyList());

        mMediator =
                new TabGroupListBottomSheetRowMediator(
                        groupInfo,
                        mTabModel,
                        mFaviconResolver,
                        mTabGroupSyncService,
                        mTabGroupUiActionHandler,
                        mOnClickRunnable,
                        mTabMovedCallback,
                        mTabs);
    }

    @Test
    public void testConstruction() {
        PropertyModel model = mMediator.getModel();

        assertNotNull(model);
        assertNotNull(model.get(TabGroupRowProperties.CLUSTER_DATA));
        assertEquals(TEST_COLOR, model.get(TabGroupRowProperties.COLOR_INDEX));
        TabGroupRowViewTitleData titleData = model.get(TabGroupRowProperties.TITLE_DATA);
        assertEquals(TEST_TITLE, titleData.title);
        assertEquals(1, titleData.numTabs);
        assertEquals(
                R.plurals.tab_group_bottom_sheet_row_accessibility_text,
                titleData.rowAccessibilityTextResId);
        assertNotNull(model.get(TabGroupRowProperties.TIMESTAMP_EVENT));
    }

    @Test
    public void testClickRow() {
        PropertyModel model = mMediator.getModel();

        Runnable clickRunnable = model.get(TabGroupRowProperties.ROW_CLICK_RUNNABLE);
        clickRunnable.run();

        verify(mTabModel)
                .mergeListOfTabsToExistingGroup(
                        eq(mTabs),
                        eq(TabGroupId.fromRawToken(mToken)),
                        isNull(),
                        eq(TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP));
        verify(mTabMovedCallback).onTabMoved();
        verify(mOnClickRunnable).run();
    }

    @Test
    public void testClickRow_tabsAlreadyInGroup() {
        PropertyModel model = mMediator.getModel();
        when(mTab.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(mToken));

        Runnable clickRunnable = model.get(TabGroupRowProperties.ROW_CLICK_RUNNABLE);
        clickRunnable.run();

        verify(mTabGroupUiActionHandler, never()).openTabGroup(any(), anyInt());
        verify(mTabModel, never()).mergeListOfTabsToExistingGroup(any(), any(), any(), anyInt());
        verify(mTabMovedCallback, never()).onTabMoved();
        verify(mOnClickRunnable).run();
    }

    @Test
    public void testClickRow_noLocalId() {
        mSavedTabGroup.localId = null;
        mSavedTabGroup.savedTabs.get(0).localId = null;
        GroupWindowInfo groupInfo =
                GroupWindowInfo.forSyncedGroup(
                        mContext,
                        mTabModel,
                        mSavedTabGroup,
                        GroupWindowState.HIDDEN,
                        Collections.emptyList());
        mMediator =
                new TabGroupListBottomSheetRowMediator(
                        groupInfo,
                        mTabModel,
                        mFaviconResolver,
                        mTabGroupSyncService,
                        mTabGroupUiActionHandler,
                        mOnClickRunnable,
                        mTabMovedCallback,
                        mTabs);

        PropertyModel model = mMediator.getModel();
        Runnable clickRunnable = model.get(TabGroupRowProperties.ROW_CLICK_RUNNABLE);
        clickRunnable.run();

        verify(mTabGroupUiActionHandler, never()).openTabGroup(any(), anyInt());
        verify(mTabModel, never()).mergeListOfTabsToExistingGroup(any(), any(), any(), anyInt());
        verify(mTabMovedCallback, never()).onTabMoved();
        verify(mOnClickRunnable).run();
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true")
    public void testClickRow_hiddenGroup() {
        mSavedTabGroup.localId = null;
        mSavedTabGroup.savedTabs.get(0).localId = null;
        GroupWindowInfo groupInfo =
                GroupWindowInfo.forSyncedGroup(
                        mContext,
                        mTabModel,
                        mSavedTabGroup,
                        GroupWindowState.HIDDEN,
                        Collections.emptyList());
        mMediator =
                new TabGroupListBottomSheetRowMediator(
                        groupInfo,
                        mTabModel,
                        mFaviconResolver,
                        mTabGroupSyncService,
                        mTabGroupUiActionHandler,
                        mOnClickRunnable,
                        mTabMovedCallback,
                        mTabs);

        SavedTabGroup restoredGroup = new SavedTabGroup();
        restoredGroup.syncId = TEST_SYNC_ID;
        restoredGroup.localId = new LocalTabGroupId(TabGroupId.fromRawToken(mToken));
        when(mTabGroupSyncService.getGroup(TEST_SYNC_ID)).thenReturn(restoredGroup);

        PropertyModel model = mMediator.getModel();
        Runnable clickRunnable = model.get(TabGroupRowProperties.ROW_CLICK_RUNNABLE);
        clickRunnable.run();

        verify(mTabGroupUiActionHandler)
                .openTabGroup(eq(TEST_SYNC_ID), eq(OpeningSource.OPENED_FROM_REVISIT_UI));
        verify(mTabModel)
                .mergeListOfTabsToExistingGroup(
                        eq(mTabs),
                        eq(TabGroupId.fromRawToken(mToken)),
                        isNull(),
                        eq(TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP));
        verify(mTabMovedCallback).onTabMoved();
        verify(mOnClickRunnable).run();
    }

    @Test
    public void testClickRow_groupNoLongerExists() {
        PropertyModel model = mMediator.getModel();
        mSavedTabGroup.savedTabs = new ArrayList<>();
        when(mTabModel.containsTabGroup(TabGroupId.fromOptionalToken(mToken))).thenReturn(false);
        Runnable clickRunnable = model.get(TabGroupRowProperties.ROW_CLICK_RUNNABLE);
        clickRunnable.run();

        verify(mTabGroupUiActionHandler, never()).openTabGroup(any(), anyInt());
        verify(mTabModel, never()).mergeListOfTabsToExistingGroup(any(), any(), any(), anyInt());
        verify(mTabMovedCallback, never()).onTabMoved();
        verify(mOnClickRunnable).run();
    }

    @Test
    public void testClickRow_groupInAnotherWindow() {
        MultiInstanceOrchestratorFactory.setInstanceForTesting(mMultiInstanceOrchestrator);
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);
        when(mTabWindowManager.forProfile(mProfile)).thenReturn(mProfileTabWindowLookup);

        when(mTabModel.containsTabGroup(TabGroupId.fromOptionalToken(mToken))).thenReturn(false);
        when(mProfileTabWindowLookup.findWindowIdForTabGroup(TabGroupId.fromRawToken(mToken)))
                .thenReturn(2);
        TabModel destTabModel = mock(TabModel.class);
        when(mProfileTabWindowLookup.getTabModelByWindowId(2)).thenReturn(destTabModel);
        when(destTabModel.getTabsInGroup(TabGroupId.fromOptionalToken(mToken)))
                .thenReturn(List.of(mTab));

        PropertyModel model = mMediator.getModel();
        Runnable clickRunnable = model.get(TabGroupRowProperties.ROW_CLICK_RUNNABLE);
        clickRunnable.run();

        verify(mMultiInstanceOrchestrator)
                .moveTabsToWindowByIdChecked(
                        eq(2),
                        eq(mTabs),
                        eq(TabList.INVALID_TAB_INDEX),
                        eq(TEST_LOCAL_ID),
                        eq(false));
        verify(mTabMovedCallback).onTabMoved();
        verify(mOnClickRunnable).run();
    }

    @Test
    public void testClickRow_groupInAnotherWindow_groupedTabs() {
        MultiInstanceOrchestratorFactory.setInstanceForTesting(mMultiInstanceOrchestrator);
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);
        when(mTabWindowManager.forProfile(mProfile)).thenReturn(mProfileTabWindowLookup);

        when(mTabModel.containsTabGroup(TabGroupId.fromOptionalToken(mToken))).thenReturn(false);
        when(mProfileTabWindowLookup.findWindowIdForTabGroup(TabGroupId.fromRawToken(mToken)))
                .thenReturn(2);
        TabModel destTabModel = mock(TabModel.class);
        when(mProfileTabWindowLookup.getTabModelByWindowId(2)).thenReturn(destTabModel);
        when(destTabModel.getTabsInGroup(TabGroupId.fromOptionalToken(mToken)))
                .thenReturn(List.of(mTab));
        when(mTabModel.isTabInTabGroup(mTab)).thenReturn(true);

        PropertyModel model = mMediator.getModel();
        Runnable clickRunnable = model.get(TabGroupRowProperties.ROW_CLICK_RUNNABLE);
        clickRunnable.run();

        verify(mTabUngrouper).ungroupTabs(eq(List.of(mTab)), eq(true), eq(false));
        verify(mMultiInstanceOrchestrator)
                .moveTabsToWindowByIdChecked(
                        eq(2),
                        eq(mTabs),
                        eq(TabList.INVALID_TAB_INDEX),
                        eq(TEST_LOCAL_ID),
                        eq(false));
        verify(mTabMovedCallback).onTabMoved();
        verify(mOnClickRunnable).run();
    }
}
