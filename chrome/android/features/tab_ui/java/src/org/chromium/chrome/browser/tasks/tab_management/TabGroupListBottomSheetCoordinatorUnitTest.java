// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
package org.chromium.chrome.browser.tasks.tab_management;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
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

import android.content.Context;
import android.view.ContextThemeWrapper;

import androidx.test.core.app.ApplicationProvider;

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
import org.mockito.quality.Strictness;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.collaboration.CollaborationServiceFactory;
import org.chromium.chrome.browser.data_sharing.DataSharingServiceFactory;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tasks.tab_management.TabGroupListBottomSheetCoordinator.TabGroupListBottomSheetCoordinatorDelegate;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.components.collaboration.CollaborationService;
import org.chromium.components.data_sharing.DataSharingService;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.SavedTabGroupTab;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_group_sync.TabGroupUiActionHandler;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.base.WindowAndroid.ActivityStateObserver;

import java.util.ArrayList;
import java.util.List;

/** Unit tests for {@link TabGroupListBottomSheetCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabGroupListBottomSheetCoordinatorUnitTest {

    private static final TabGroupId TAB_GROUP_ID = TabGroupId.generateNew();
    private static final String TAB_GROUP_ID_STRING = TAB_GROUP_ID.toString();

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private TabModel mTabModel;
    @Mock private TabGroupSyncService mTabGroupSyncService;
    @Mock private TabGroupUiActionHandler mTabGroupUiActionHandler;
    @Mock private CollaborationService mCollaborationService;
    @Mock private DataSharingService mDataSharingService;
    @Mock private Profile mProfile;
    @Mock private Tab mTab;
    @Mock private WindowAndroid mWindowAndroid;
    @Captor private ArgumentCaptor<ActivityStateObserver> mActivityStateObserverCaptor;
    private final SavedTabGroup mSavedTabGroup = new SavedTabGroup();
    private final SavedTabGroupTab mSavedTabGroupTab = new SavedTabGroupTab();
    private Context mContext;
    private TabGroupListBottomSheetCoordinator mCoordinator;

    @Before
    public void setUp() {
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        CollaborationServiceFactory.setForTesting(mCollaborationService);
        DataSharingServiceFactory.setForTesting(mDataSharingService);

        mSavedTabGroup.savedTabs = new ArrayList<>(List.of(mSavedTabGroupTab));

        mContext =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
        mCoordinator =
                new TabGroupListBottomSheetCoordinator(
                        mContext,
                        mProfile,
                        /* tabGroupCreationCallback= */ ignored -> {},
                        /* tabMovedCallback= */ null,
                        mTabModel,
                        mBottomSheetController,
                        /* supportsShowNewGroup= */ true,
                        /* destroyOnHide= */ false,
                        mWindowAndroid,
                        mTabGroupUiActionHandler);
    }

    private void setUpSavedTabGroup() {
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {TAB_GROUP_ID_STRING});
        when(mTabGroupSyncService.getGroup(TAB_GROUP_ID_STRING)).thenReturn(mSavedTabGroup);
        when(mTabModel.getProfile()).thenReturn(mProfile);
    }

    @Test
    public void testRequestShowContent() {
        setUpSavedTabGroup();
        when(mBottomSheetController.requestShowContentWithResult(
                        any(TabGroupListBottomSheetView.class), eq(true)))
                .thenReturn(ShowContentResult.SHOWN);
        List<Tab> tabs = new ArrayList<>(List.of(mTab));
        mCoordinator.showBottomSheet(tabs);
        verify(mBottomSheetController)
                .requestShowContentWithResult(any(TabGroupListBottomSheetView.class), eq(true));
        verify(mBottomSheetController).addObserver(any(BottomSheetObserver.class));
        verify(mBottomSheetController, never()).removeObserver(any(BottomSheetObserver.class));
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean());
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean(), anyInt());
    }

    @Test
    public void testRequestShowContent_queued_retractsAndRemovesObserver() {
        setUpSavedTabGroup();
        when(mBottomSheetController.requestShowContentWithResult(
                        any(TabGroupListBottomSheetView.class), eq(true)))
                .thenReturn(ShowContentResult.QUEUED);
        ArgumentCaptor<TabGroupListBottomSheetView> viewCaptor =
                ArgumentCaptor.forClass(TabGroupListBottomSheetView.class);
        ArgumentCaptor<BottomSheetObserver> observerCaptor =
                ArgumentCaptor.forClass(BottomSheetObserver.class);

        mCoordinator.showBottomSheet(List.of(mTab));

        InOrder inOrder = inOrder(mBottomSheetController);
        inOrder.verify(mBottomSheetController).addObserver(observerCaptor.capture());
        inOrder.verify(mBottomSheetController)
                .requestShowContentWithResult(viewCaptor.capture(), eq(true));
        inOrder.verify(mBottomSheetController)
                .hideContent(eq(viewCaptor.getValue()), eq(true), eq(StateChangeReason.NONE));
        inOrder.verify(mBottomSheetController).removeObserver(observerCaptor.getValue());
        verify(mWindowAndroid, never()).removeActivityStateObserver(any());
    }

    @Test
    public void testRequestShowContent_queued_destroyOnHide_retractsAndDestroys() {
        setUpSavedTabGroup();
        TabGroupListBottomSheetCoordinator coordinator =
                new TabGroupListBottomSheetCoordinator(
                        mContext,
                        mProfile,
                        /* tabGroupCreationCallback= */ ignored -> {},
                        /* tabMovedCallback= */ null,
                        mTabModel,
                        mBottomSheetController,
                        /* supportsShowNewGroup= */ true,
                        /* destroyOnHide= */ true,
                        mWindowAndroid,
                        mTabGroupUiActionHandler);
        verify(mWindowAndroid, times(2))
                .addActivityStateObserver(mActivityStateObserverCaptor.capture());
        ActivityStateObserver observer = mActivityStateObserverCaptor.getAllValues().get(1);
        when(mBottomSheetController.requestShowContentWithResult(
                        any(TabGroupListBottomSheetView.class), eq(true)))
                .thenReturn(ShowContentResult.QUEUED);

        coordinator.showBottomSheet(List.of(mTab));

        verify(mBottomSheetController)
                .hideContent(
                        any(TabGroupListBottomSheetView.class),
                        eq(true),
                        eq(StateChangeReason.NONE));
        verify(mWindowAndroid).removeActivityStateObserver(observer);
    }

    @Test
    public void testRequestShowContent_failed_removesObserverWithoutHiding() {
        setUpSavedTabGroup();
        when(mBottomSheetController.requestShowContentWithResult(
                        any(TabGroupListBottomSheetView.class), eq(true)))
                .thenReturn(ShowContentResult.FAILED);
        ArgumentCaptor<BottomSheetObserver> observerCaptor =
                ArgumentCaptor.forClass(BottomSheetObserver.class);

        mCoordinator.showBottomSheet(List.of(mTab));

        verify(mBottomSheetController).addObserver(observerCaptor.capture());
        verify(mBottomSheetController).removeObserver(observerCaptor.getValue());
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean());
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean(), anyInt());
    }

    @Test
    public void testDelegateRequestShowContent() {
        when(mBottomSheetController.requestShowContentWithResult(
                        any(TabGroupListBottomSheetView.class), eq(true)))
                .thenReturn(ShowContentResult.SHOWN);
        TabGroupListBottomSheetCoordinatorDelegate delegate = mCoordinator.createDelegate(false);
        assertEquals(ShowContentResult.SHOWN, delegate.requestShowContent());
        verify(mBottomSheetController)
                .requestShowContentWithResult(any(TabGroupListBottomSheetView.class), eq(true));
    }

    @Test
    public void testHide() {
        mCoordinator = spy(mCoordinator);
        TabGroupListBottomSheetCoordinatorDelegate delegate = mCoordinator.createDelegate(false);
        delegate.hide(StateChangeReason.INTERACTION_COMPLETE);
        verify(mBottomSheetController)
                .hideContent(
                        any(TabGroupListBottomSheetView.class),
                        eq(true),
                        eq(StateChangeReason.INTERACTION_COMPLETE));
        verify(mCoordinator, never()).destroy();
    }

    @Test
    public void testDestroyOnHide() {
        mCoordinator = spy(mCoordinator);
        TabGroupListBottomSheetCoordinatorDelegate delegate = mCoordinator.createDelegate(true);
        delegate.hide(StateChangeReason.INTERACTION_COMPLETE);
        verify(mBottomSheetController)
                .hideContent(
                        any(TabGroupListBottomSheetView.class),
                        eq(true),
                        eq(StateChangeReason.INTERACTION_COMPLETE));
        verify(mCoordinator).destroy();
    }

    @Test
    public void testDelegateIsSameContentView() {
        TabGroupListBottomSheetCoordinatorDelegate delegate = mCoordinator.createDelegate(false);

        BottomSheetContent mockContent = mock();
        assertFalse(delegate.isSameContentView(mockContent));
        assertFalse(delegate.isSameContentView(null));
    }

    @Test
    public void testIncognito_dontFetchTabGroupSyncService() {
        when(mProfile.isOffTheRecord()).thenReturn(true);
        // Test that the Coordinator can be constructed without crashing.
        new TabGroupListBottomSheetCoordinator(
                mContext,
                mProfile,
                /* tabGroupCreationCallback= */ ignored -> {},
                /* tabMovedCallback= */ null,
                mTabModel,
                mBottomSheetController,
                /* supportsShowNewGroup= */ true,
                /* destroyOnHide= */ false,
                /* windowAndroid= */ null,
                /* tabGroupUiActionHandler= */ null);
    }

    @Test
    public void testOnActivityPaused_closesSheetIfHostContent() {
        setUpSavedTabGroup();
        verify(mWindowAndroid).addActivityStateObserver(mActivityStateObserverCaptor.capture());
        ActivityStateObserver observer = mActivityStateObserverCaptor.getValue();

        when(mBottomSheetController.getCurrentSheetContent())
                .thenReturn(mock(TabGroupListBottomSheetView.class));
        ArgumentCaptor<TabGroupListBottomSheetView> viewCaptor =
                ArgumentCaptor.forClass(TabGroupListBottomSheetView.class);
        mCoordinator.showBottomSheet(List.of(mTab));
        verify(mBottomSheetController).requestShowContentWithResult(viewCaptor.capture(), eq(true));
        TabGroupListBottomSheetView view = viewCaptor.getValue();

        when(mBottomSheetController.getCurrentSheetContent()).thenReturn(view);
        observer.onActivityPaused();

        verify(mBottomSheetController).hideContent(eq(view), eq(true), eq(StateChangeReason.NONE));
    }

    @Test
    public void testOnActivityPaused_doesNotCloseSheetIfNotHostContent() {
        verify(mWindowAndroid).addActivityStateObserver(mActivityStateObserverCaptor.capture());
        ActivityStateObserver observer = mActivityStateObserverCaptor.getValue();

        when(mBottomSheetController.getCurrentSheetContent())
                .thenReturn(mock(BottomSheetContent.class));
        observer.onActivityPaused();

        verify(mBottomSheetController, never())
                .hideContent(any(), eq(true), eq(StateChangeReason.NONE));
    }

    @Test
    public void testDestroy_removesObserver() {
        verify(mWindowAndroid).addActivityStateObserver(mActivityStateObserverCaptor.capture());
        ActivityStateObserver observer = mActivityStateObserverCaptor.getValue();

        mCoordinator.destroy();
        verify(mWindowAndroid).removeActivityStateObserver(eq(observer));
    }
}
