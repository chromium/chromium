// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
package org.chromium.chrome.browser.tasks.tab_management;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.tasks.tab_management.TabGroupRowProperties.ROW_CLICK_RUNNABLE;
import static org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason.INTERACTION_COMPLETE;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeatures;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeaturesJni;
import org.chromium.chrome.browser.tabmodel.TabGroupUtils.TabGroupCreationCallback;
import org.chromium.chrome.browser.tabmodel.TabGroupUtils.TabMovedCallback;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabUngrouper;
import org.chromium.chrome.browser.tasks.tab_management.TabGroupListBottomSheetCoordinator.RowType;
import org.chromium.chrome.browser.tasks.tab_management.TabGroupListBottomSheetCoordinator.TabGroupListBottomSheetCoordinatorDelegate;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.SavedTabGroupTab;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_group_sync.TabGroupUiActionHandler;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Set;

/** Unit tests for {@link TabGroupListBottomSheetMediator}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS)
public class TabGroupListBottomSheetMediatorUnitTest {

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private BottomSheetController mBottomSheetController;
    @Mock private TabGroupListBottomSheetCoordinatorDelegate mDelegate;
    @Mock private Profile mProfile;
    @Mock private TabModel mTabModel;
    @Mock private TabUngrouper mTabUngrouper;
    @Mock private TabList mTabList;
    @Mock private TabGroupCreationCallback mTabGroupCreationCallback;
    @Mock private TabMovedCallback mTabMovedCallback;
    @Mock private FaviconResolver mFaviconResolver;
    @Mock private TabGroupSyncFeatures.Natives mTabGroupSyncFeaturesJniMock;
    @Mock private TabGroupSyncService mTabGroupSyncService;
    @Mock private TabGroupUiActionHandler mTabGroupUiActionHandler;
    @Mock private Tab mTab1;
    @Mock private Tab mTab2;
    @Mock private Tab mTab3;
    @Mock private SavedTabGroup mSavedTabGroup1;
    @Mock private SavedTabGroup mSavedTabGroup2;
    @Mock private SavedTabGroup mSavedTabGroup3;
    @Mock private SavedTabGroupTab mSavedTabGroupTab1;
    @Mock private SavedTabGroupTab mSavedTabGroupTab2;
    @Mock private SavedTabGroupTab mSavedTabGroupTab3;
    @Mock private BottomSheetContent mBottomSheetContent;
    @Captor private ArgumentCaptor<BottomSheetObserver> mBottomSheetObserverCaptor;

    private ModelList mModelList;
    private TabGroupListBottomSheetMediator mMediator;
    private TabGroupId mTabGroupId1;
    private TabGroupId mTabGroupId2;
    private TabGroupId mTabGroupId3;

    @Before
    public void setUp() {
        TabGroupSyncFeaturesJni.setInstanceForTesting(mTabGroupSyncFeaturesJniMock);
        mModelList = spy(new ModelList());
        mMediator =
                new TabGroupListBottomSheetMediator(
                        ContextUtils.getApplicationContext(),
                        mModelList,
                        mTabModel,
                        mTabGroupCreationCallback,
                        mTabMovedCallback,
                        mFaviconResolver,
                        mTabGroupSyncService,
                        mTabGroupUiActionHandler,
                        mBottomSheetController,
                        mDelegate,
                        /* supportsShowNewGroup= */ true);

        List<Tab> tabList = List.of(mTab1, mTab2, mTab3);
        when(mTabList.iterator()).thenAnswer(invocation -> tabList.iterator());
        when(mTabList.getCount()).thenReturn(3);

        when(mTabList.getTabAtChecked(0)).thenReturn(mTab1);
        when(mTabList.getTabAtChecked(1)).thenReturn(mTab2);
        when(mTabList.getTabAtChecked(2)).thenReturn(mTab3);

        when(mTabModel.getComprehensiveModel()).thenReturn(mTabList);
        when(mTabModel.getProfile()).thenReturn(mProfile);
        when(mTabModel.getTabUngrouper()).thenReturn(mTabUngrouper);

        when(mTab1.getId()).thenReturn(1);
        when(mTab2.getId()).thenReturn(2);
        when(mTab3.getId()).thenReturn(3);

        mTabGroupId1 = TabGroupId.generateNew();
        mTabGroupId2 = TabGroupId.generateNew();
        mTabGroupId3 = TabGroupId.generateNew();
        when(mTabModel.getAllTabGroupIds()).thenReturn(Set.of(mTabGroupId1, mTabGroupId2));

        when(mTab1.getId()).thenReturn(1);
        when(mTab2.getId()).thenReturn(2);
        when(mTab3.getId()).thenReturn(3);

        when(mTab1.getTabGroupId()).thenReturn(mTabGroupId1);
        when(mTab2.getTabGroupId()).thenReturn(mTabGroupId2);
        when(mTab3.getTabGroupId()).thenReturn(mTabGroupId3);

        when(mTab1.isClosing()).thenReturn(false);
        when(mTab2.isClosing()).thenReturn(false);
        when(mTab3.isClosing()).thenReturn(false);

        mSavedTabGroup1.localId = new LocalTabGroupId(mTabGroupId1);
        mSavedTabGroup2.localId = new LocalTabGroupId(mTabGroupId2);
        mSavedTabGroup3.localId = null;

        mSavedTabGroup1.updateTimeMs = 1L;
        mSavedTabGroup2.updateTimeMs = 2L;
        mSavedTabGroup3.updateTimeMs = 3L;

        mSavedTabGroup1.savedTabs = List.of(mSavedTabGroupTab1);
        mSavedTabGroup2.savedTabs = List.of(mSavedTabGroupTab2);
        mSavedTabGroup3.savedTabs = List.of(mSavedTabGroupTab3);

        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {"1", "2", "3"});
        when(mTabGroupSyncService.getGroup("1")).thenReturn(mSavedTabGroup1);
        when(mTabGroupSyncService.getGroup("2")).thenReturn(mSavedTabGroup2);
        when(mTabGroupSyncService.getGroup("3")).thenReturn(mSavedTabGroup3);
    }

    @Test
    public void testRequestShowContent_delegateRejects() {
        when(mDelegate.requestShowContent()).thenReturn(ShowContentResult.FAILED);

        mMediator.requestShowContent(Arrays.asList(mTab1, mTab2));

        verify(mBottomSheetController).addObserver(mBottomSheetObserverCaptor.capture());
        verify(mBottomSheetController).removeObserver(mBottomSheetObserverCaptor.getValue());
        verify(mDelegate, never()).hide(anyInt());
    }

    @Test
    public void testRequestShowContent_delegateQueues() {
        when(mDelegate.requestShowContent()).thenReturn(ShowContentResult.QUEUED);

        mMediator.requestShowContent(Arrays.asList(mTab1, mTab2));

        InOrder inOrder = inOrder(mDelegate, mBottomSheetController);
        inOrder.verify(mBottomSheetController).addObserver(mBottomSheetObserverCaptor.capture());
        inOrder.verify(mDelegate).requestShowContent();
        inOrder.verify(mDelegate).hide(StateChangeReason.NONE);
        inOrder.verify(mBottomSheetController)
                .removeObserver(mBottomSheetObserverCaptor.getValue());
    }

    @Test
    public void testRequestShowContent_delegateAccepts() {
        when(mDelegate.requestShowContent()).thenReturn(ShowContentResult.SHOWN);

        mMediator.requestShowContent(Arrays.asList(mTab1, mTab2));

        InOrder inOrder = inOrder(mModelList, mDelegate, mBottomSheetController);
        // Verify that model list is populated before requesting show content
        inOrder.verify(mModelList).clear();
        inOrder.verify(mModelList, times(3)).add(any());
        inOrder.verify(mBottomSheetController).addObserver(mBottomSheetObserverCaptor.capture());
        inOrder.verify(mDelegate).requestShowContent();
        verify(mBottomSheetController, never()).removeObserver(any());
        verify(mDelegate, never()).hide(anyInt());
        assertEquals(3, mModelList.size());
        assertEquals(RowType.NEW_GROUP, mModelList.get(0).type);
    }

    @Test
    public void testHide() {
        mMediator.hide(INTERACTION_COMPLETE);
        verify(mDelegate).hide(INTERACTION_COMPLETE);
    }

    @Test
    public void testBottomSheetObserver_onSheetClosed() {
        when(mDelegate.requestShowContent()).thenReturn(ShowContentResult.SHOWN);
        mMediator.requestShowContent(Arrays.asList(mTab1, mTab2));

        verify(mBottomSheetController).addObserver(mBottomSheetObserverCaptor.capture());
        BottomSheetObserver observer = mBottomSheetObserverCaptor.getValue();

        // Simulate our content shown.
        when(mDelegate.isSameContentView(mBottomSheetContent)).thenReturn(true);
        observer.onSheetContentChanged(mBottomSheetContent);

        observer.onSheetClosed(StateChangeReason.BACK_PRESS);

        verify(mBottomSheetController).removeObserver(observer);
        assertTrue(mModelList.isEmpty());
    }

    @Test
    public void testBottomSheetObserver_onSheetClosed_ignoredBeforeShown() {
        when(mDelegate.requestShowContent())
                .thenAnswer(
                        invocation -> {
                            verify(mBottomSheetController)
                                    .addObserver(mBottomSheetObserverCaptor.capture());
                            mBottomSheetObserverCaptor
                                    .getValue()
                                    .onSheetClosed(StateChangeReason.BACK_PRESS);
                            return ShowContentResult.SHOWN;
                        });

        mMediator.requestShowContent(Arrays.asList(mTab1, mTab2));

        verify(mBottomSheetController, never()).removeObserver(any());
        assertFalse(mModelList.isEmpty());
    }

    @Test
    public void testBottomSheetObserver_onOtherSheetClosed() {
        when(mDelegate.requestShowContent()).thenReturn(ShowContentResult.SHOWN);
        mMediator.requestShowContent(Arrays.asList(mTab1, mTab2));

        verify(mBottomSheetController).addObserver(mBottomSheetObserverCaptor.capture());
        BottomSheetObserver observer = mBottomSheetObserverCaptor.getValue();

        // A different bottom sheet was closed to make way for ours. We should
        // ignore this event and not clear our model list.
        observer.onSheetClosed(StateChangeReason.BACK_PRESS);
        verify(mBottomSheetController, never()).removeObserver(observer);
        assertFalse(mModelList.isEmpty());

        // Our bottom sheet content is now active.
        when(mDelegate.isSameContentView(mBottomSheetContent)).thenReturn(true);
        observer.onSheetContentChanged(mBottomSheetContent);

        // Our bottom sheet is closed. We should now clean up and clear the model list.
        observer.onSheetClosed(StateChangeReason.BACK_PRESS);
        verify(mBottomSheetController).removeObserver(observer);
        assertTrue(mModelList.isEmpty());
    }

    @Test
    public void testBottomSheetObserver_onSheetStateChanged() {
        when(mDelegate.requestShowContent()).thenReturn(ShowContentResult.SHOWN);
        mMediator.requestShowContent(Arrays.asList(mTab1, mTab2));

        verify(mBottomSheetController).addObserver(mBottomSheetObserverCaptor.capture());
        BottomSheetObserver observer = mBottomSheetObserverCaptor.getValue();
        observer.onSheetStateChanged(SheetState.FULL, StateChangeReason.NONE);

        verify(mBottomSheetController, never()).removeObserver(any());
        assertFalse(mModelList.isEmpty());
    }

    @Test
    public void testBottomSheetObserver_onSheetStateChanged_hidden() {
        when(mDelegate.requestShowContent()).thenReturn(ShowContentResult.SHOWN);
        mMediator.requestShowContent(Arrays.asList(mTab1, mTab2));

        verify(mBottomSheetController).addObserver(mBottomSheetObserverCaptor.capture());
        BottomSheetObserver observer = mBottomSheetObserverCaptor.getValue();

        // Simulate our content shown.
        when(mDelegate.isSameContentView(mBottomSheetContent)).thenReturn(true);
        observer.onSheetContentChanged(mBottomSheetContent);

        observer.onSheetStateChanged(SheetState.HIDDEN, INTERACTION_COMPLETE);

        verify(mBottomSheetController).removeObserver(observer);
        assertTrue(mModelList.isEmpty());
    }

    @Test
    public void testBottomSheetObserver_onSheetContentChanged_addsPadding() {
        when(mDelegate.requestShowContent()).thenReturn(ShowContentResult.SHOWN);
        mMediator.requestShowContent(Arrays.asList(mTab1, mTab2));

        verify(mBottomSheetController).addObserver(mBottomSheetObserverCaptor.capture());
        BottomSheetObserver observer = mBottomSheetObserverCaptor.getValue();

        BottomSheetContent mockContent = mock();
        when(mDelegate.isSameContentView(mockContent)).thenReturn(true);
        when(mBottomSheetController.hasBottomInset()).thenReturn(false);

        observer.onSheetContentChanged(mockContent);
        verify(mDelegate).addPadding();
    }

    @Test
    public void testBottomSheetObserver_onSheetContentChanged_doesNotAddPadding_differentContent() {
        when(mDelegate.requestShowContent()).thenReturn(ShowContentResult.SHOWN);
        mMediator.requestShowContent(Arrays.asList(mTab1, mTab2));

        verify(mBottomSheetController).addObserver(mBottomSheetObserverCaptor.capture());
        BottomSheetObserver observer = mBottomSheetObserverCaptor.getValue();

        BottomSheetContent mockContent = mock();
        when(mDelegate.isSameContentView(mockContent)).thenReturn(false);
        when(mBottomSheetController.hasBottomInset()).thenReturn(false);

        observer.onSheetContentChanged(mockContent);
        verify(mDelegate, never()).addPadding();
    }

    @Test
    public void testBottomSheetObserver_onSheetContentChanged_doesNotAddPadding_hasBottomInset() {
        when(mDelegate.requestShowContent()).thenReturn(ShowContentResult.SHOWN);
        mMediator.requestShowContent(Arrays.asList(mTab1, mTab2));

        verify(mBottomSheetController).addObserver(mBottomSheetObserverCaptor.capture());
        BottomSheetObserver observer = mBottomSheetObserverCaptor.getValue();

        BottomSheetContent mockContent = mock();
        when(mDelegate.isSameContentView(mockContent)).thenReturn(true);
        when(mBottomSheetController.hasBottomInset()).thenReturn(true);

        observer.onSheetContentChanged(mockContent);
        verify(mDelegate, never()).addPadding();
    }

    @Test
    public void testPopulateList_withGroups() {
        when(mDelegate.requestShowContent()).thenReturn(ShowContentResult.SHOWN);
        mMediator.requestShowContent(Arrays.asList(mTab1, mTab2));
        verify(mTabGroupSyncService).getAllGroupIds();

        // New group row, plus two rows representing existing groups.
        assertEquals(3, mModelList.size());
        assertEquals(RowType.NEW_GROUP, mModelList.get(0).type);
        assertEquals(RowType.EXISTING_GROUP, mModelList.get(1).type);
        assertEquals(RowType.EXISTING_GROUP, mModelList.get(2).type);

        assertEquals(
                mSavedTabGroup2.updateTimeMs,
                mModelList.get(1).model.get(TabGroupRowProperties.TIMESTAMP_EVENT).timestampMs);
        assertEquals(
                mSavedTabGroup1.updateTimeMs,
                mModelList.get(2).model.get(TabGroupRowProperties.TIMESTAMP_EVENT).timestampMs);
    }

    @Test
    public void testPopulateList_incognito() {
        mMediator =
                new TabGroupListBottomSheetMediator(
                        ContextUtils.getApplicationContext(),
                        mModelList,
                        mTabModel,
                        mTabGroupCreationCallback,
                        mTabMovedCallback,
                        mFaviconResolver,
                        /* tabGroupSyncService= */ null,
                        mTabGroupUiActionHandler,
                        mBottomSheetController,
                        mDelegate,
                        /* supportsShowNewGroup= */ true);

        when(mDelegate.requestShowContent()).thenReturn(ShowContentResult.SHOWN);
        mMediator.requestShowContent(Arrays.asList(mTab1, mTab2));
        verify(mTabGroupSyncService, never()).getAllGroupIds();

        // New group row, plus two rows representing existing groups.
        assertEquals(3, mModelList.size());
        assertEquals(RowType.NEW_GROUP, mModelList.get(0).type);
        assertEquals(RowType.EXISTING_GROUP, mModelList.get(1).type);
        assertEquals(RowType.EXISTING_GROUP, mModelList.get(2).type);

        assertEquals(
                0L, mModelList.get(1).model.get(TabGroupRowProperties.TIMESTAMP_EVENT).timestampMs);
        assertEquals(
                0L, mModelList.get(2).model.get(TabGroupRowProperties.TIMESTAMP_EVENT).timestampMs);
    }

    @Test
    public void testPopulateList_noHiddenGroups() {
        mSavedTabGroup3.localId = new LocalTabGroupId(mTabGroupId3);

        when(mDelegate.requestShowContent()).thenReturn(ShowContentResult.SHOWN);
        mMediator.requestShowContent(Arrays.asList(mTab1, mTab2));
        verify(mTabGroupSyncService).getAllGroupIds();

        // New group row, plus three rows representing existing groups.
        assertEquals(4, mModelList.size());
        assertEquals(RowType.NEW_GROUP, mModelList.get(0).type);
        assertEquals(RowType.EXISTING_GROUP, mModelList.get(1).type);
        assertEquals(RowType.EXISTING_GROUP, mModelList.get(2).type);
        assertEquals(RowType.EXISTING_GROUP, mModelList.get(3).type);

        assertEquals(
                mSavedTabGroup3.updateTimeMs,
                mModelList.get(1).model.get(TabGroupRowProperties.TIMESTAMP_EVENT).timestampMs);
        assertEquals(
                mSavedTabGroup2.updateTimeMs,
                mModelList.get(2).model.get(TabGroupRowProperties.TIMESTAMP_EVENT).timestampMs);
        assertEquals(
                mSavedTabGroup1.updateTimeMs,
                mModelList.get(3).model.get(TabGroupRowProperties.TIMESTAMP_EVENT).timestampMs);
    }

    @Test
    public void testPopulateList_withGroupInAnotherWindow() {
        // Group 3 is open in another window (localId is non-null, but not in current TabModel)
        mSavedTabGroup3.localId = new LocalTabGroupId(mTabGroupId3);

        when(mDelegate.requestShowContent()).thenReturn(ShowContentResult.SHOWN);
        mMediator.requestShowContent(Arrays.asList(mTab1, mTab2));
        verify(mTabGroupSyncService).getAllGroupIds();

        // New group row, plus three rows representing existing groups (including Group 3 from
        // another window).
        assertEquals(4, mModelList.size());
        assertEquals(RowType.NEW_GROUP, mModelList.get(0).type);
        assertEquals(RowType.EXISTING_GROUP, mModelList.get(1).type);
        assertEquals(RowType.EXISTING_GROUP, mModelList.get(2).type);
        assertEquals(RowType.EXISTING_GROUP, mModelList.get(3).type);
    }

    @Test
    public void testPopulateList_tabsAreSubsetOfSameGroup() {
        mSavedTabGroup3.localId = new LocalTabGroupId(mTabGroupId3);

        when(mTab1.getTabGroupId()).thenReturn(mTabGroupId1);
        when(mTab2.getTabGroupId()).thenReturn(mTabGroupId1);

        when(mDelegate.requestShowContent()).thenReturn(ShowContentResult.SHOWN);
        mMediator.requestShowContent(Arrays.asList(mTab1, mTab2));
        verify(mTabGroupSyncService).getAllGroupIds();

        // New group row, plus two rows representing existing groups (including groups in another
        // window).
        assertEquals(3, mModelList.size());
        assertEquals(RowType.NEW_GROUP, mModelList.get(0).type);
        assertEquals(RowType.EXISTING_GROUP, mModelList.get(1).type);

        assertEquals(
                mSavedTabGroup3.updateTimeMs,
                mModelList.get(1).model.get(TabGroupRowProperties.TIMESTAMP_EVENT).timestampMs);
    }

    @Test
    public void testCreateNewGroup() {
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.generateNew());
        when(mDelegate.requestShowContent()).thenReturn(ShowContentResult.SHOWN);

        List<Tab> tabs = Arrays.asList(mTab1, mTab2);
        mMediator.requestShowContent(tabs);

        // Simulate clicking the "New Group" row.
        mModelList.get(0).model.get(ROW_CLICK_RUNNABLE).run();

        verify(mTabModel).mergeListOfTabsToGroup(eq(tabs), eq(mTab1), anyInt());
        verify(mDelegate).hide(INTERACTION_COMPLETE);
        verify(mTabGroupCreationCallback).onTabGroupCreated(any());
    }

    @Test
    public void testCreateNewGroup_singleTabInTabGroup() {
        when(mTab1.getTabGroupId()).thenReturn(mTabGroupId1);
        when(mDelegate.requestShowContent()).thenReturn(ShowContentResult.SHOWN);

        List<Tab> tabs = Arrays.asList(mTab1);
        mMediator.requestShowContent(tabs);

        // Simulate clicking the "New Group" row.
        mModelList.get(0).model.get(ROW_CLICK_RUNNABLE).run();

        verify(mTabMovedCallback).onTabMoved();
        verify(mTabUngrouper).ungroupTabs(eq(tabs), anyBoolean(), anyBoolean());
        verify(mTabModel).createSingleTabGroup(mTab1);
        verify(mDelegate).hide(INTERACTION_COMPLETE);
        verify(mTabGroupCreationCallback).onTabGroupCreated(any());
    }

    @Test(expected = AssertionError.class)
    public void testCreateNewGroup_emptyTabs() {
        when(mDelegate.requestShowContent()).thenReturn(ShowContentResult.SHOWN);
        mMediator.requestShowContent(new ArrayList<>());

        // Simulate clicking the "New Group" row with an empty tab list.
        Runnable onClickRunnable = mModelList.get(0).model.get(ROW_CLICK_RUNNABLE);
        onClickRunnable.run();
    }

    @Test
    public void testPopulateList_noNewGroupRow() {
        mMediator =
                new TabGroupListBottomSheetMediator(
                        ContextUtils.getApplicationContext(),
                        mModelList,
                        mTabModel,
                        mTabGroupCreationCallback,
                        mTabMovedCallback,
                        mFaviconResolver,
                        mTabGroupSyncService,
                        mTabGroupUiActionHandler,
                        mBottomSheetController,
                        mDelegate,
                        /* supportsShowNewGroup= */ false);
        when(mDelegate.requestShowContent()).thenReturn(ShowContentResult.SHOWN);
        mMediator.requestShowContent(Arrays.asList(mTab1, mTab2));
        assertEquals(2, mModelList.size());
    }

    @Test
    public void testPopulateList_noNewGroupRow_multipleTabsInSameGroup() {
        mMediator =
                new TabGroupListBottomSheetMediator(
                        ContextUtils.getApplicationContext(),
                        mModelList,
                        mTabModel,
                        mTabGroupCreationCallback,
                        mTabMovedCallback,
                        mFaviconResolver,
                        mTabGroupSyncService,
                        mTabGroupUiActionHandler,
                        mBottomSheetController,
                        mDelegate,
                        /* supportsShowNewGroup= */ true);
        when(mDelegate.requestShowContent()).thenReturn(ShowContentResult.SHOWN);
        when(mTab1.getTabGroupId()).thenReturn(mTabGroupId1);
        when(mTab2.getTabGroupId()).thenReturn(mTabGroupId1);

        List<Tab> list = Arrays.asList(mTab1, mTab2);
        mMediator.requestShowContent(list);
        assertEquals(2, mModelList.size());
    }

    @Test
    public void testPopulateList_showNewGroupRow_singleTabInGroup() {
        mMediator =
                new TabGroupListBottomSheetMediator(
                        ContextUtils.getApplicationContext(),
                        mModelList,
                        mTabModel,
                        mTabGroupCreationCallback,
                        mTabMovedCallback,
                        mFaviconResolver,
                        mTabGroupSyncService,
                        mTabGroupUiActionHandler,
                        mBottomSheetController,
                        mDelegate,
                        /* supportsShowNewGroup= */ true);
        when(mDelegate.requestShowContent()).thenReturn(ShowContentResult.SHOWN);
        when(mTab1.getTabGroupId()).thenReturn(mTabGroupId1);
        when(mTab2.getTabGroupId()).thenReturn(mTabGroupId1);

        List<Tab> list = List.of(mTab1);
        mMediator.requestShowContent(list);
        assertEquals(2, mModelList.size());
        assertEquals(RowType.NEW_GROUP, mModelList.get(0).type);
    }

    @Test
    public void testPopulateList_showNewGroupRow_multipleTabGroups() {
        mMediator =
                new TabGroupListBottomSheetMediator(
                        ContextUtils.getApplicationContext(),
                        mModelList,
                        mTabModel,
                        mTabGroupCreationCallback,
                        mTabMovedCallback,
                        mFaviconResolver,
                        mTabGroupSyncService,
                        mTabGroupUiActionHandler,
                        mBottomSheetController,
                        mDelegate,
                        /* supportsShowNewGroup= */ true);
        when(mDelegate.requestShowContent()).thenReturn(ShowContentResult.SHOWN);
        when(mTab1.getTabGroupId()).thenReturn(mTabGroupId1);
        when(mTab2.getTabGroupId()).thenReturn(mTabGroupId2);

        List<Tab> list = Arrays.asList(mTab1, mTab2);
        mMediator.requestShowContent(list);
        assertEquals(3, mModelList.size());
        assertEquals(RowType.NEW_GROUP, mModelList.get(0).type);
    }

    @Test
    public void testPopulateList_showNewGroupRow_mixedGroupedAndUngrouped() {
        when(mDelegate.requestShowContent()).thenReturn(ShowContentResult.SHOWN);
        when(mTab1.getTabGroupId()).thenReturn(mTabGroupId1);
        when(mTab2.getTabGroupId()).thenReturn(null);

        mMediator.requestShowContent(Arrays.asList(mTab1, mTab2));
        assertEquals(3, mModelList.size());
        assertEquals(RowType.NEW_GROUP, mModelList.get(0).type);
    }

    @Test
    public void testRequestShowContent_nullProfile_addsNoExistingGroups() {
        when(mDelegate.requestShowContent()).thenReturn(ShowContentResult.SHOWN);
        when(mTabModel.getProfile()).thenReturn(null);

        mMediator.requestShowContent(Arrays.asList(mTab1, mTab2));
        assertEquals(1, mModelList.size());
        assertEquals(RowType.NEW_GROUP, mModelList.get(0).type);
    }
}
