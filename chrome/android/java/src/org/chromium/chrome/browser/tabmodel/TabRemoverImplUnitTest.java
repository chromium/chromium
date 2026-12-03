// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.argThat;
import static org.mockito.Mockito.eq;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.same;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoMoreInteractions;
import static org.mockito.Mockito.when;

import android.util.SparseIntArray;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.RuntimeEnvironment;

import org.chromium.base.Callback;
import org.chromium.base.Token;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.actor.ActorKeyedService;
import org.chromium.chrome.browser.actor.ActorKeyedServiceFactory;
import org.chromium.chrome.browser.actor.StoppedReason;
import org.chromium.chrome.browser.data_sharing.DataSharingServiceFactory;
import org.chromium.chrome.browser.data_sharing.DataSharingTabGroupUtils.GroupsPendingDestroy;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tab_ui.ActionConfirmationManager;
import org.chromium.chrome.browser.tab_ui.ActionConfirmationManager.MaybeBlockingResult;
import org.chromium.chrome.browser.tabmodel.TabModelActionListener.DialogType;
import org.chromium.chrome.browser.tabmodel.TabModelRemover.TabModelRemoverFlowHandler;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureCallback;
import org.chromium.chrome.browser.ui.native_page.BeforeUnloadCallback;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModel;
import org.chromium.components.browser_ui.widget.ActionConfirmationResult;
import org.chromium.components.data_sharing.DataSharingService;
import org.chromium.components.data_sharing.member_role.MemberRole;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.SavedTabGroupTab;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.modaldialog.ModalDialogManager;

import java.util.ArrayList;
import java.util.List;

/** Unit tests for {@link TabRemoverImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabRemoverImplUnitTest {
    private static final String SYNC_ID = "sync_id";
    private static final String COLLABORATION_ID = "collaboration_id";
    private static final LocalTabGroupId TAB_GROUP_ID =
            new LocalTabGroupId(TabGroupId.fromRawToken(new Token(1L, 2L)));
    private static final String TITLE = "My title";

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Profile mProfile;
    @Mock private ActionConfirmationManager mActionConfirmationManager;
    @Mock private TabModelRemover mTabModelRemover;
    @Mock private UndoClosureCallback mUndoCallback;
    @Mock private TabRemover mMockTabRemover;
    @Mock private TabModelActionListener mListener;
    @Mock private Callback<@ActionConfirmationResult Integer> mOnResult;
    @Mock private Callback<MaybeBlockingResult> mOnMaybeBlockingResult;
    @Mock private DataSharingService mDataSharingService;
    @Mock private TabGroupSyncService mTabGroupSyncService;
    @Mock private Callback<TabClosureParams> mTabClosureCallback;
    @Mock private Runnable mFinishBlocking;
    @Mock private ActorKeyedService mActorKeyedService;
    @Mock private ModalDialogManager mModalDialogManager;

    @Captor private ArgumentCaptor<TabModelRemoverFlowHandler> mHandlerCaptor;
    @Captor private ArgumentCaptor<Callback<@ActionConfirmationResult Integer>> mOnResultCaptor;
    @Captor private ArgumentCaptor<Callback<MaybeBlockingResult>> mOnMaybeBlockingResultCaptor;

    private MockTabModel mTabModel;
    private TabRemoverImpl mTabRemoverImpl;

    @Before
    public void setUp() {
        DataSharingServiceFactory.setForTesting(mDataSharingService);
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        ActorKeyedServiceFactory.setForTesting(mActorKeyedService);
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {});
        when(mTabGroupSyncService.isObservingLocalChanges()).thenReturn(true);

        when(mProfile.isOffTheRecord()).thenReturn(false);
        mTabModel = spy(new MockTabModel(mProfile, null));
        mTabModel.setTabRemoverForTesting(mMockTabRemover);
        when(mTabModelRemover.getTabModelInternal()).thenReturn(mTabModel);
        when(mTabModelRemover.getActionConfirmationManager())
                .thenReturn(mActionConfirmationManager);
        mTabRemoverImpl = new TabRemoverImpl(mTabModelRemover);
    }

    @Test
    public void testForceCloseTabs() {
        mTabModel.addTab(/* id= */ 0);
        TabClosureParams params = TabClosureParams.closeAllTabs().build();
        mTabRemoverImpl.forceCloseTabs(params);
        verify(mTabModel).closeTabs(params);
    }

    @Test
    public void testPrepareCloseTabs() {
        Tab tab0 = mTabModel.addTab(/* id= */ 0);
        tab0.setTabGroupId(TAB_GROUP_ID.tabGroupId);
        TabClosureParams params = TabClosureParams.closeAllTabs().build();

        mTabRemoverImpl.prepareCloseTabs(
                params, /* allowDialog= */ false, /* listener= */ null, mTabClosureCallback);
        verify(mTabModelRemover).doTabRemovalFlow(mHandlerCaptor.capture(), eq(false));
        TabModelRemoverFlowHandler handler = mHandlerCaptor.getValue();

        GroupsPendingDestroy groupsPendingDestroy = handler.computeGroupsPendingDestroy();
        assertTrue(groupsPendingDestroy.isEmpty());

        // No placeholder created.

        handler.performAction();
        // same(), not eq(): nothing was spared, so this must be the caller's own object. equals()
        // is field-wise and would also accept an identical rebuild.
        verify(mTabClosureCallback).onResult(same(params));
    }

    @Test
    public void testPrepareCloseTabs_BeforeUnload_Proceed() {
        Tab tab0 = mTabModel.addTab(/* id= */ 0);
        BeforeUnloadCallback callback =
                (onProceed, onCancel) -> {
                    onProceed.run();
                    return true;
                };
        tab0.getUserDataHost().setUserData(BeforeUnloadCallback.class, callback);
        TabClosureParams params = TabClosureParams.closeTab(tab0).build();

        mTabRemoverImpl.prepareCloseTabs(
                params, /* allowDialog= */ true, mListener, mTabClosureCallback);
        verify(mTabModelRemover).doTabRemovalFlow(mHandlerCaptor.capture(), eq(true));
    }

    @Test
    public void testPrepareCloseTabs_BeforeUnload_Cancel() {
        Tab tab0 = mTabModel.addTab(/* id= */ 0);
        BeforeUnloadCallback callback =
                (onProceed, onCancel) -> {
                    onCancel.run();
                    return true;
                };
        tab0.getUserDataHost().setUserData(BeforeUnloadCallback.class, callback);
        TabClosureParams params = TabClosureParams.closeTab(tab0).build();

        mTabRemoverImpl.prepareCloseTabs(
                params, /* allowDialog= */ true, mListener, mTabClosureCallback);
        verify(mListener)
                .onConfirmationDialogResult(
                        DialogType.NONE, ActionConfirmationResult.CONFIRMATION_NEGATIVE);
        verify(mTabModelRemover, never()).doTabRemovalFlow(any(), anyBoolean());
    }

    @Test
    public void testPrepareCloseTabs_BeforeUnload_DisallowedDialog() {
        Tab tab0 = mTabModel.addTab(/* id= */ 0);
        BeforeUnloadCallback callback = mock(BeforeUnloadCallback.class);
        tab0.getUserDataHost().setUserData(BeforeUnloadCallback.class, callback);
        TabClosureParams params = TabClosureParams.closeTab(tab0).build();

        mTabRemoverImpl.prepareCloseTabs(
                params, /* allowDialog= */ false, mListener, mTabClosureCallback);
        verify(callback, never()).handleBeforeUnload(any(), any());
        verify(mTabModelRemover).doTabRemovalFlow(mHandlerCaptor.capture(), eq(false));
    }

    @Test
    public void testPrepareCloseTabs_MultipleTabs_BeforeUnload_ProceedAll() {
        Tab tab0 = mTabModel.addTab(/* id= */ 0);
        Tab tab1 = mTabModel.addTab(/* id= */ 1);
        BeforeUnloadCallback callback0 =
                (onProceed, onCancel) -> {
                    onProceed.run();
                    return true;
                };
        BeforeUnloadCallback callback1 =
                (onProceed, onCancel) -> {
                    onProceed.run();
                    return true;
                };
        tab0.getUserDataHost().setUserData(BeforeUnloadCallback.class, callback0);
        tab1.getUserDataHost().setUserData(BeforeUnloadCallback.class, callback1);
        TabClosureParams params = TabClosureParams.closeTabs(List.of(tab0, tab1)).build();

        mTabRemoverImpl.prepareCloseTabs(
                params, /* allowDialog= */ true, mListener, mTabClosureCallback);
        verify(mTabModelRemover).doTabRemovalFlow(mHandlerCaptor.capture(), eq(true));
    }

    @Test
    public void testPrepareCloseTabs_MultipleTabs_BeforeUnload_CancelSecondTab() {
        Tab tab0 = mTabModel.addTab(/* id= */ 0);
        Tab tab1 = mTabModel.addTab(/* id= */ 1);
        BeforeUnloadCallback callback0 =
                (onProceed, onCancel) -> {
                    onProceed.run();
                    return true;
                };
        BeforeUnloadCallback callback1 =
                (onProceed, onCancel) -> {
                    onCancel.run();
                    return true;
                };
        tab0.getUserDataHost().setUserData(BeforeUnloadCallback.class, callback0);
        tab1.getUserDataHost().setUserData(BeforeUnloadCallback.class, callback1);
        TabClosureParams params = TabClosureParams.closeTabs(List.of(tab0, tab1)).build();

        mTabRemoverImpl.prepareCloseTabs(
                params, /* allowDialog= */ true, mListener, mTabClosureCallback);

        // The tab that refused is spared; the rest of the batch still closes, as one closure.
        verify(mTabModelRemover).doTabRemovalFlow(mHandlerCaptor.capture(), eq(true));
        mHandlerCaptor.getValue().performAction();
        ArgumentCaptor<TabClosureParams> paramsCaptor =
                ArgumentCaptor.forClass(TabClosureParams.class);
        verify(mTabClosureCallback).onResult(paramsCaptor.capture());
        assertEquals(List.of(tab0), paramsCaptor.getValue().tabs);
    }

    @Test
    public void testPrepareCloseTabs_MultipleTabs_BeforeUnload_CancelEveryTab() {
        Tab tab0 = mTabModel.addTab(/* id= */ 0);
        Tab tab1 = mTabModel.addTab(/* id= */ 1);
        BeforeUnloadCallback cancel =
                (onProceed, onCancel) -> {
                    onCancel.run();
                    return true;
                };
        tab0.getUserDataHost().setUserData(BeforeUnloadCallback.class, cancel);
        tab1.getUserDataHost().setUserData(BeforeUnloadCallback.class, cancel);
        TabClosureParams params = TabClosureParams.closeTabs(List.of(tab0, tab1)).build();

        mTabRemoverImpl.prepareCloseTabs(
                params, /* allowDialog= */ true, mListener, mTabClosureCallback);

        // Nothing is left to close, so the closure is a cancellation.
        verify(mListener)
                .onConfirmationDialogResult(
                        DialogType.NONE, ActionConfirmationResult.CONFIRMATION_NEGATIVE);
        verify(mTabModelRemover, never()).doTabRemovalFlow(any(), anyBoolean());
    }

    @Test
    public void testPrepareCloseTabs_AllTabs_BeforeUnload_CancelAbandonsClosure() {
        Tab tab0 = mTabModel.addTab(/* id= */ 0);
        mTabModel.addTab(/* id= */ 1);
        BeforeUnloadCallback callback0 =
                (onProceed, onCancel) -> {
                    onCancel.run();
                    return true;
                };
        tab0.getUserDataHost().setUserData(BeforeUnloadCallback.class, callback0);
        TabClosureParams params = TabClosureParams.closeAllTabs().build();

        mTabRemoverImpl.prepareCloseTabs(
                params, /* allowDialog= */ true, mListener, mTabClosureCallback);

        // Sparing one tab of a close-all would leave a window the user asked to empty holding an
        // arbitrary survivor, so the whole closure is abandoned instead.
        verify(mListener)
                .onConfirmationDialogResult(
                        DialogType.NONE, ActionConfirmationResult.CONFIRMATION_NEGATIVE);
        verify(mTabModelRemover, never()).doTabRemovalFlow(any(), anyBoolean());
    }

    @Test
    public void testPrepareCloseTabs_MultipleTabs_BeforeUnload_CallbackReturnsFalse() {
        Tab tab0 = mTabModel.addTab(/* id= */ 0);
        Tab tab1 = mTabModel.addTab(/* id= */ 1);
        BeforeUnloadCallback callback0 = (onProceed, onCancel) -> false;
        tab0.getUserDataHost().setUserData(BeforeUnloadCallback.class, callback0);
        TabClosureParams params = TabClosureParams.closeTabs(List.of(tab0, tab1)).build();

        mTabRemoverImpl.prepareCloseTabs(
                params, /* allowDialog= */ true, mListener, mTabClosureCallback);
        verify(mTabModelRemover).doTabRemovalFlow(mHandlerCaptor.capture(), eq(true));
    }

    // No mechanism is registered, so the walk iterates rather than recursing. This covers the
    // unprompted bulk path only; the nesting that recursion would cause needs a mechanism that
    // answers synchronously, which the walk's own asserts reject.
    @Test
    public void testPrepareCloseTabs_BulkTabs_NoPromptWalksEveryTab() {
        List<Tab> tabs = new ArrayList<>();
        for (int i = 0; i < 150; i++) {
            tabs.add(mTabModel.addTab(i));
        }
        TabClosureParams params = TabClosureParams.closeTabs(tabs).build();

        mTabRemoverImpl.prepareCloseTabs(
                params, /* allowDialog= */ true, mListener, mTabClosureCallback);
        verify(mTabModelRemover).doTabRemovalFlow(mHandlerCaptor.capture(), eq(true));
    }

    @Test
    public void testCloseTabsHandler_NoDialog() {
        Tab tab0 = mTabModel.addTab(/* id= */ 0);
        tab0.setTabGroupId(TAB_GROUP_ID.tabGroupId);
        TabClosureParams params = TabClosureParams.closeAllTabs().build();

        mTabRemoverImpl.closeTabs(params, /* allowDialog= */ false, mListener);
        verify(mTabModelRemover).doTabRemovalFlow(mHandlerCaptor.capture(), eq(false));
        TabModelRemoverFlowHandler handler = mHandlerCaptor.getValue();

        GroupsPendingDestroy groupsPendingDestroy = handler.computeGroupsPendingDestroy();
        assertTrue(groupsPendingDestroy.isEmpty());

        // No placeholder created.

        handler.performAction();
        verify(mListener)
                .willPerformActionOrShowDialog(DialogType.NONE, /* willSkipDialog= */ true);
        verify(mTabModel).closeTabs(eq(params));
        verify(mListener)
                .onConfirmationDialogResult(
                        DialogType.NONE, ActionConfirmationResult.IMMEDIATE_CONTINUE);
        verifyNoMoreInteractions(mListener);
    }

    @Test
    public void testCloseTabsHandler_getOngoingActorTasks() {
        Tab tab0 = mTabModel.addTab(/* id= */ 0);
        TabClosureParams params = TabClosureParams.closeTab(tab0).build();

        mTabRemoverImpl.closeTabs(params, /* allowDialog= */ false, mListener);
        verify(mTabModelRemover).doTabRemovalFlow(mHandlerCaptor.capture(), eq(false));
        TabModelRemoverFlowHandler handler = mHandlerCaptor.getValue();

        when(mActorKeyedService.getActiveTasksCount()).thenReturn(1);
        when(mActorKeyedService.getActiveTaskIdOnTab(0, true)).thenReturn(123);

        List<Integer> taskIds = handler.getOngoingActorTasks();
        assertEquals(1, taskIds.size());
        assertEquals(Integer.valueOf(123), taskIds.get(0));
    }

    @Test
    public void testCloseTabsHandler_SkipDialog() {
        int id = 0;
        Tab tab0 = mTabModel.addTab(id);
        tab0.setTabGroupId(TAB_GROUP_ID.tabGroupId);
        TabClosureParams params = TabClosureParams.closeAllTabs().build();

        mTabRemoverImpl.closeTabs(params, /* allowDialog= */ true, mListener);
        verify(mTabModelRemover).doTabRemovalFlow(mHandlerCaptor.capture(), eq(true));
        TabModelRemoverFlowHandler handler = mHandlerCaptor.getValue();

        SavedTabGroupTab savedTab = new SavedTabGroupTab();
        savedTab.localId = id;
        SavedTabGroup savedTabGroup = new SavedTabGroup();
        savedTabGroup.localId = TAB_GROUP_ID;
        savedTabGroup.savedTabs.add(savedTab);
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {SYNC_ID});
        when(mTabGroupSyncService.getGroup(SYNC_ID)).thenReturn(savedTabGroup);

        GroupsPendingDestroy groupsPendingDestroy = handler.computeGroupsPendingDestroy();
        assertFalse(groupsPendingDestroy.isEmpty());
        assertTrue(groupsPendingDestroy.collaborationGroupsDestroyed.isEmpty());
        assertFalse(groupsPendingDestroy.syncedGroupsDestroyed.isEmpty());

        when(mActionConfirmationManager.willSkipCloseTabAttempt()).thenReturn(true);

        // No placeholder tabs created.

        handler.showTabGroupDeletionConfirmationDialog(mOnResult);
        verify(mListener)
                .willPerformActionOrShowDialog(DialogType.SYNC, /* willSkipDialog= */ true);
        verify(mActionConfirmationManager).processCloseTabAttempt(mOnResultCaptor.capture());
        mOnResultCaptor.getValue().onResult(ActionConfirmationResult.IMMEDIATE_CONTINUE);
        verify(mListener)
                .onConfirmationDialogResult(
                        DialogType.NONE, ActionConfirmationResult.IMMEDIATE_CONTINUE);
        verify(mOnResult).onResult(ActionConfirmationResult.IMMEDIATE_CONTINUE);

        handler.performAction();
        verify(mTabModel).closeTabs(eq(params));
        verify(mListener)
                .onConfirmationDialogResult(
                        DialogType.NONE, ActionConfirmationResult.IMMEDIATE_CONTINUE);
        verifyNoMoreInteractions(mListener);
    }

    @Test
    public void testCloseTabsHandler_Group_Deletion() {
        int id = 0;
        Tab tab0 = mTabModel.addTab(id);
        tab0.setTabGroupId(TAB_GROUP_ID.tabGroupId);
        when(mTabModel.getTabsInGroup(TAB_GROUP_ID.tabGroupId)).thenReturn(List.of(tab0));
        TabClosureParams params =
                TabClosureParams.forCloseTabGroup(mTabModel, TAB_GROUP_ID.tabGroupId).build();

        mTabRemoverImpl.closeTabs(params, /* allowDialog= */ true, mListener);
        verify(mTabModelRemover).doTabRemovalFlow(mHandlerCaptor.capture(), eq(true));
        TabModelRemoverFlowHandler handler = mHandlerCaptor.getValue();

        SavedTabGroupTab savedTab = new SavedTabGroupTab();
        savedTab.localId = id;
        SavedTabGroup savedTabGroup = new SavedTabGroup();
        savedTabGroup.localId = TAB_GROUP_ID;
        savedTabGroup.savedTabs.add(savedTab);
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {SYNC_ID});
        when(mTabGroupSyncService.getGroup(SYNC_ID)).thenReturn(savedTabGroup);

        GroupsPendingDestroy groupsPendingDestroy = handler.computeGroupsPendingDestroy();
        assertFalse(groupsPendingDestroy.isEmpty());
        assertTrue(groupsPendingDestroy.collaborationGroupsDestroyed.isEmpty());
        assertFalse(groupsPendingDestroy.syncedGroupsDestroyed.isEmpty());

        when(mActionConfirmationManager.willSkipDeleteGroupAttempt()).thenReturn(true);

        // No placeholder tabs created.

        handler.showTabGroupDeletionConfirmationDialog(mOnResult);
        verify(mListener)
                .willPerformActionOrShowDialog(DialogType.SYNC, /* willSkipDialog= */ true);
        verify(mActionConfirmationManager).processDeleteGroupAttempt(mOnResultCaptor.capture());
        mOnResultCaptor.getValue().onResult(ActionConfirmationResult.IMMEDIATE_CONTINUE);
        verify(mListener)
                .onConfirmationDialogResult(
                        DialogType.NONE, ActionConfirmationResult.IMMEDIATE_CONTINUE);
        verify(mOnResult).onResult(ActionConfirmationResult.IMMEDIATE_CONTINUE);

        handler.performAction();
        verify(mTabModel).closeTabs(any(TabClosureParams.class));

        verifyNoMoreInteractions(mListener);
    }

    @Test
    public void testCloseTabsHandler_Deletion() {
        int id = 0;
        Tab tab0 = mTabModel.addTab(id);
        tab0.setTabGroupId(TAB_GROUP_ID.tabGroupId);
        TabClosureParams params = TabClosureParams.closeAllTabs().build();

        mTabRemoverImpl.closeTabs(params, /* allowDialog= */ true, mListener);
        verify(mTabModelRemover).doTabRemovalFlow(mHandlerCaptor.capture(), eq(true));
        TabModelRemoverFlowHandler handler = mHandlerCaptor.getValue();

        SavedTabGroupTab savedTab = new SavedTabGroupTab();
        savedTab.localId = id;
        SavedTabGroup savedTabGroup = new SavedTabGroup();
        savedTabGroup.localId = TAB_GROUP_ID;
        savedTabGroup.savedTabs.add(savedTab);
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {SYNC_ID});
        when(mTabGroupSyncService.getGroup(SYNC_ID)).thenReturn(savedTabGroup);

        GroupsPendingDestroy groupsPendingDestroy = handler.computeGroupsPendingDestroy();
        assertFalse(groupsPendingDestroy.isEmpty());
        assertTrue(groupsPendingDestroy.collaborationGroupsDestroyed.isEmpty());
        assertFalse(groupsPendingDestroy.syncedGroupsDestroyed.isEmpty());

        // No placeholder tabs created.

        handler.showTabGroupDeletionConfirmationDialog(mOnResult);
        verify(mListener)
                .willPerformActionOrShowDialog(DialogType.SYNC, /* willSkipDialog= */ false);
        verify(mActionConfirmationManager).processCloseTabAttempt(mOnResultCaptor.capture());
        mOnResultCaptor.getValue().onResult(ActionConfirmationResult.CONFIRMATION_POSITIVE);
        verify(mListener)
                .onConfirmationDialogResult(
                        DialogType.SYNC, ActionConfirmationResult.CONFIRMATION_POSITIVE);
        verify(mOnResult).onResult(ActionConfirmationResult.CONFIRMATION_POSITIVE);

        handler.performAction();
        verify(mTabModel).closeTabs(any(TabClosureParams.class));

        verifyNoMoreInteractions(mListener);
    }

    @Test
    public void testCloseTabsHandler_Owner() {
        int id = 0;
        Tab tab0 = mTabModel.addTab(id);
        tab0.setTabGroupId(TAB_GROUP_ID.tabGroupId);
        TabClosureParams params = TabClosureParams.closeAllTabs().build();

        mTabRemoverImpl.closeTabs(params, /* allowDialog= */ true, mListener);
        verify(mTabModelRemover).doTabRemovalFlow(mHandlerCaptor.capture(), eq(true));
        TabModelRemoverFlowHandler handler = mHandlerCaptor.getValue();

        SavedTabGroupTab savedTab = new SavedTabGroupTab();
        savedTab.localId = id;
        SavedTabGroup savedTabGroup = new SavedTabGroup();
        savedTabGroup.localId = TAB_GROUP_ID;
        savedTabGroup.collaborationId = COLLABORATION_ID;
        savedTabGroup.savedTabs.add(savedTab);
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {SYNC_ID});
        when(mTabGroupSyncService.getGroup(SYNC_ID)).thenReturn(savedTabGroup);

        GroupsPendingDestroy groupsPendingDestroy = handler.computeGroupsPendingDestroy();
        assertFalse(groupsPendingDestroy.isEmpty());
        assertFalse(groupsPendingDestroy.collaborationGroupsDestroyed.isEmpty());
        assertTrue(groupsPendingDestroy.syncedGroupsDestroyed.isEmpty());

        Tab placeholderTab = mTabModel.addTab(/* id= */ 1);
        handler.onPlaceholderTabsCreated(List.of(placeholderTab));

        handler.showCollaborationKeepDialog(MemberRole.OWNER, TITLE, mOnMaybeBlockingResult);
        verify(mListener)
                .willPerformActionOrShowDialog(
                        DialogType.COLLABORATION, /* willSkipDialog= */ false);
        verify(mActionConfirmationManager)
                .processCollaborationOwnerRemoveLastTab(
                        eq(TITLE), mOnMaybeBlockingResultCaptor.capture());
        var maybeBlockingResult =
                new MaybeBlockingResult(ActionConfirmationResult.CONFIRMATION_POSITIVE, null);
        mOnMaybeBlockingResultCaptor.getValue().onResult(maybeBlockingResult);
        verify(mListener)
                .onConfirmationDialogResult(
                        DialogType.COLLABORATION, ActionConfirmationResult.CONFIRMATION_POSITIVE);
        verify(mOnMaybeBlockingResult).onResult(maybeBlockingResult);

        handler.performAction();
        verify(mTabModel).closeTabs(any(TabClosureParams.class));

        verifyNoMoreInteractions(mListener);
    }

    @Test
    public void testCloseTabsHandler_Member() {
        int id = 0;
        Tab tab0 = mTabModel.addTab(id);
        tab0.setTabGroupId(TAB_GROUP_ID.tabGroupId);
        TabClosureParams params = TabClosureParams.closeAllTabs().build();

        mTabRemoverImpl.closeTabs(params, /* allowDialog= */ true, mListener);
        verify(mTabModelRemover).doTabRemovalFlow(mHandlerCaptor.capture(), eq(true));
        TabModelRemoverFlowHandler handler = mHandlerCaptor.getValue();

        SavedTabGroupTab savedTab = new SavedTabGroupTab();
        savedTab.localId = id;
        SavedTabGroup savedTabGroup = new SavedTabGroup();
        savedTabGroup.localId = TAB_GROUP_ID;
        savedTabGroup.savedTabs.add(savedTab);
        savedTabGroup.collaborationId = COLLABORATION_ID;
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {SYNC_ID});
        when(mTabGroupSyncService.getGroup(SYNC_ID)).thenReturn(savedTabGroup);

        GroupsPendingDestroy groupsPendingDestroy = handler.computeGroupsPendingDestroy();
        assertFalse(groupsPendingDestroy.isEmpty());
        assertFalse(groupsPendingDestroy.collaborationGroupsDestroyed.isEmpty());
        assertTrue(groupsPendingDestroy.syncedGroupsDestroyed.isEmpty());

        Tab placeholderTab = mTabModel.addTab(/* id= */ 1);
        handler.onPlaceholderTabsCreated(List.of(placeholderTab));

        handler.showCollaborationKeepDialog(MemberRole.MEMBER, TITLE, mOnMaybeBlockingResult);
        verify(mListener)
                .willPerformActionOrShowDialog(
                        DialogType.COLLABORATION, /* willSkipDialog= */ false);
        verify(mActionConfirmationManager)
                .processCollaborationMemberRemoveLastTab(
                        eq(TITLE), mOnMaybeBlockingResultCaptor.capture());
        var maybeBlockingResult =
                new MaybeBlockingResult(
                        ActionConfirmationResult.CONFIRMATION_NEGATIVE, mFinishBlocking);
        mOnMaybeBlockingResultCaptor.getValue().onResult(maybeBlockingResult);
        verify(mListener)
                .onConfirmationDialogResult(
                        DialogType.COLLABORATION, ActionConfirmationResult.CONFIRMATION_NEGATIVE);
        verify(mOnMaybeBlockingResult).onResult(maybeBlockingResult);

        handler.performAction();
        verify(mTabModel).closeTabs(any(TabClosureParams.class));

        verifyNoMoreInteractions(mListener);
    }

    @Test
    public void testUpdateTabClosureParams_NoOp_NoPlaceholders_AllTabs() {
        TabClosureParams params = TabClosureParams.closeAllTabs().build();
        TabClosureParams newParams =
                TabRemoverImpl.fixupTabClosureParams(
                        mTabModel, params, /* placeholderTabs= */ null, /* preventUndo= */ false);
        assertEquals(params, newParams);
    }

    @Test
    public void testUpdateTabClosureParams_Placeholders_AllTabs() {
        Tab tab0 = mTabModel.addTab(/* id= */ 0);
        Tab tab1 = mTabModel.addTab(/* id= */ 1);
        TabClosureParams params = TabClosureParams.closeAllTabs().build();
        TabClosureParams newParams =
                TabRemoverImpl.fixupTabClosureParams(
                        mTabModel, params, List.of(tab1), /* preventUndo= */ false);
        assertNotEquals(params, newParams);
        assertFalse(newParams.isAllTabs);
        assertEquals(List.of(tab0), newParams.tabs);
    }

    @Test
    public void testUpdateTabClosureParams_NoPlaceholders_CloseTab() {
        Tab tab0 = mTabModel.addTab(/* id= */ 0);
        TabClosureParams params =
                TabClosureParams.closeTab(tab0)
                        .allowUndo(true)
                        .withUndoCallback(mUndoCallback)
                        .build();
        TabClosureParams newParams =
                TabRemoverImpl.fixupTabClosureParams(
                        mTabModel, params, /* placeholderTabs= */ null, /* preventUndo= */ false);
        assertEquals(params, newParams);
    }

    @Test
    public void testUpdateTabClosureParams_NoPlaceholders_CloseTab_PreventUndo() {
        Tab tab0 = mTabModel.addTab(/* id= */ 0);
        TabClosureParams params =
                TabClosureParams.closeTab(tab0)
                        .allowUndo(true)
                        .withUndoCallback(mUndoCallback)
                        .build();
        TabClosureParams newParams =
                TabRemoverImpl.fixupTabClosureParams(
                        mTabModel, params, /* placeholderTabs= */ null, /* preventUndo= */ true);
        assertEquals(params.tabs, newParams.tabs);
        assertFalse(newParams.allowUndo);
    }

    @Test
    public void testUpdateTabClosureParams_Placeholder_CloseTab() {
        Tab tab0 = mTabModel.addTab(/* id= */ 0);
        Tab tab1 = mTabModel.addTab(/* id= */ 1);
        TabClosureParams params =
                TabClosureParams.closeTab(tab0)
                        .allowUndo(true)
                        .withUndoCallback(mUndoCallback)
                        .build();
        List<Tab> placeholderTabs = List.of(tab1);
        TabClosureParams newParams =
                TabRemoverImpl.fixupTabClosureParams(
                        mTabModel, params, placeholderTabs, /* preventUndo= */ false);
        assertNotEquals(params, newParams);
        assertEquals(params.tabCloseType, newParams.tabCloseType);
        assertEquals(params.tabs, newParams.tabs);
        assertNotEquals(params.undoCallback, newParams.undoCallback);

        SparseIntArray oldToNewTabIds = new SparseIntArray();
        newParams.undoCallback.onUndo(oldToNewTabIds);
        verify(mUndoCallback).onUndo(oldToNewTabIds);
        verify(mMockTabRemover)
                .forceCloseTabs(
                        argThat(
                                (TabClosureParams placeholderCloseParams) -> {
                                    return placeholderCloseParams.tabs.equals(placeholderTabs);
                                }));
    }

    @Test
    public void testUpdateTabClosureParams_Placeholder_CloseTab_NullUndoCallback() {
        Tab tab0 = mTabModel.addTab(/* id= */ 0);
        Tab tab1 = mTabModel.addTab(/* id= */ 1);
        TabClosureParams params = TabClosureParams.closeTab(tab0).allowUndo(true).build();
        List<Tab> placeholderTabs = List.of(tab1);
        TabClosureParams newParams =
                TabRemoverImpl.fixupTabClosureParams(
                        mTabModel, params, placeholderTabs, /* preventUndo= */ false);
        assertNotEquals(params, newParams);
        assertEquals(params.tabCloseType, newParams.tabCloseType);
        assertEquals(params.tabs, newParams.tabs);
        assertNotNull(newParams.undoCallback);

        newParams.undoCallback.onUndo(new SparseIntArray());
        verify(mUndoCallback, never()).onUndo(any());
        verify(mMockTabRemover)
                .forceCloseTabs(
                        argThat(
                                (TabClosureParams placeholderCloseParams) -> {
                                    return placeholderCloseParams.tabs.equals(placeholderTabs);
                                }));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testUpdateTabClosureParams_Placeholder_UndoDoesNotSavePlaceholders() {
        Tab tab0 = mTabModel.addTab(/* id= */ 0);
        Tab tab1 = mTabModel.addTab(/* id= */ 1);
        TabClosureParams params = TabClosureParams.closeTab(tab0).allowUndo(true).build();
        List<Tab> placeholderTabs = List.of(tab1);
        TabClosureParams newParams =
                TabRemoverImpl.fixupTabClosureParams(
                        mTabModel, params, placeholderTabs, /* preventUndo= */ false);

        newParams.undoCallback.onUndo(new SparseIntArray());
        verify(mMockTabRemover)
                .forceCloseTabs(
                        argThat(
                                (TabClosureParams placeholderCloseParams) -> {
                                    return placeholderCloseParams.tabs.equals(placeholderTabs)
                                            && !placeholderCloseParams.allowUndo
                                            && !placeholderCloseParams.saveToTabRestoreService;
                                }));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testUpdateTabClosureParams_Placeholder_UndoSavesPlaceholdersWhenReworkDisabled() {
        Tab tab0 = mTabModel.addTab(/* id= */ 0);
        Tab tab1 = mTabModel.addTab(/* id= */ 1);
        TabClosureParams params = TabClosureParams.closeTab(tab0).allowUndo(true).build();
        List<Tab> placeholderTabs = List.of(tab1);
        TabClosureParams newParams =
                TabRemoverImpl.fixupTabClosureParams(
                        mTabModel, params, placeholderTabs, /* preventUndo= */ false);

        newParams.undoCallback.onUndo(new SparseIntArray());
        verify(mMockTabRemover)
                .forceCloseTabs(
                        argThat(
                                (TabClosureParams placeholderCloseParams) -> {
                                    return placeholderCloseParams.tabs.equals(placeholderTabs)
                                            && !placeholderCloseParams.allowUndo
                                            && placeholderCloseParams.saveToTabRestoreService;
                                }));
    }

    @Test
    public void testUpdateTabClosureParams_NoPlaceholders_CloseTabs() {
        mTabModel.addTab(/* id= */ 0);
        Tab tab1 = mTabModel.addTab(/* id= */ 1);
        TabClosureParams params =
                TabClosureParams.closeTabs(List.of(tab1))
                        .allowUndo(true)
                        .hideTabGroups(true)
                        .withUndoCallback(mUndoCallback)
                        .build();
        TabClosureParams newParams =
                TabRemoverImpl.fixupTabClosureParams(
                        mTabModel, params, /* placeholderTabs= */ null, /* preventUndo= */ false);
        assertEquals(params, newParams);
    }

    @Test
    public void testUpdateTabClosureParams_NoPlaceholders_CloseTabs_PreventUndo() {
        mTabModel.addTab(/* id= */ 0);
        Tab tab1 = mTabModel.addTab(/* id= */ 1);
        TabClosureParams params =
                TabClosureParams.closeTabs(List.of(tab1))
                        .allowUndo(true)
                        .hideTabGroups(true)
                        .withUndoCallback(mUndoCallback)
                        .build();
        TabClosureParams newParams =
                TabRemoverImpl.fixupTabClosureParams(
                        mTabModel, params, /* placeholderTabs= */ null, /* preventUndo= */ true);
        assertEquals(params.tabs, newParams.tabs);
        assertFalse(newParams.allowUndo);
    }

    @Test
    public void testUpdateTabClosureParams_Placeholder_CloseTabs() {
        Tab tab0 = mTabModel.addTab(/* id= */ 10);
        Tab tab1 = mTabModel.addTab(/* id= */ 20);
        Tab tab2 = mTabModel.addTab(/* id= */ 30);
        TabClosureParams params =
                TabClosureParams.closeTabs(List.of(tab0, tab1))
                        .allowUndo(true)
                        .withUndoCallback(mUndoCallback)
                        .build();
        List<Tab> placeholderTabs = List.of(tab2);
        TabClosureParams newParams =
                TabRemoverImpl.fixupTabClosureParams(
                        mTabModel, params, placeholderTabs, /* preventUndo= */ false);
        assertNotEquals(params, newParams);
        assertEquals(params.tabCloseType, newParams.tabCloseType);
        assertEquals(params.tabs, newParams.tabs);
        assertNotEquals(params.undoCallback, newParams.undoCallback);

        SparseIntArray oldToNewTabIds = new SparseIntArray();
        oldToNewTabIds.put(10, 101);
        oldToNewTabIds.put(20, 202);
        newParams.undoCallback.onUndo(oldToNewTabIds);
        ArgumentCaptor<SparseIntArray> forwardedCaptor =
                ArgumentCaptor.forClass(SparseIntArray.class);
        verify(mUndoCallback).onUndo(forwardedCaptor.capture());
        SparseIntArray forwardedTabIds = forwardedCaptor.getValue();
        assertEquals(2, forwardedTabIds.size());
        assertEquals(101, forwardedTabIds.get(10, Tab.INVALID_TAB_ID));
        assertEquals(202, forwardedTabIds.get(20, Tab.INVALID_TAB_ID));
        verify(mMockTabRemover)
                .forceCloseTabs(
                        argThat(
                                (TabClosureParams placeholderCloseParams) -> {
                                    return placeholderCloseParams.tabs.equals(placeholderTabs);
                                }));
    }

    @Test
    public void testUpdateTabClosureParams_Placeholder_CloseTabGroup_PreservesIsTabGroup() {
        Tab tab0 = mTabModel.addTab(/* id= */ 0);
        tab0.setTabGroupId(TAB_GROUP_ID.tabGroupId);
        Tab tab1 = mTabModel.addTab(/* id= */ 1);
        when(mTabModel.getTabsInGroup(TAB_GROUP_ID.tabGroupId)).thenReturn(List.of(tab0));
        TabClosureParams params =
                TabClosureParams.forCloseTabGroup(mTabModel, TAB_GROUP_ID.tabGroupId).build();
        assertTrue("Precondition: should be a tab group closure", params.isTabGroup);

        TabClosureParams newParams =
                TabRemoverImpl.fixupTabClosureParams(
                        mTabModel, params, List.of(tab1), /* preventUndo= */ false);

        assertTrue("isTabGroup must survive the fixup", newParams.isTabGroup);
    }

    @Test
    public void testUpdateTabClosureParams_Placeholders_AllTabs_CarriesOverFields() {
        Tab tab0 = mTabModel.addTab(/* id= */ 0);
        Tab tab1 = mTabModel.addTab(/* id= */ 1);
        TabClosureParams params =
                TabClosureParams.closeAllTabs()
                        .hideTabGroups(true)
                        .saveToTabRestoreService(false)
                        .tabClosingSource(TabClosingSource.GRID_TAB_SWITCHER)
                        .build();

        TabClosureParams newParams =
                TabRemoverImpl.fixupTabClosureParams(
                        mTabModel, params, List.of(tab1), /* preventUndo= */ false);

        assertEquals("Should close only the non-placeholder tabs", List.of(tab0), newParams.tabs);
        assertTrue("Should hide tab groups", newParams.hideTabGroups);
        assertFalse("Should not save to tab restore service", newParams.saveToTabRestoreService);
        assertEquals(
                "Tab closing source should carry over",
                TabClosingSource.GRID_TAB_SWITCHER,
                newParams.tabClosingSource);
    }

    @Test
    public void testUpdateTabClosureParams_Placeholder_CloseTab_ClearsUponExit() {
        Tab tab0 = mTabModel.addTab(/* id= */ 0);
        Tab tab1 = mTabModel.addTab(/* id= */ 1);
        TabClosureParams params = TabClosureParams.closeTab(tab0).uponExit(true).build();

        TabClosureParams newParams =
                TabRemoverImpl.fixupTabClosureParams(
                        mTabModel, params, List.of(tab1), /* preventUndo= */ false);

        assertFalse(
                "Placeholder tabs remain in the model, so the closure no longer exits the app",
                newParams.uponExit);
    }

    @Test
    public void testUpdateTabClosureParams_NoPlaceholders_CloseTab_PreservesUponExit() {
        Tab tab0 = mTabModel.addTab(/* id= */ 0);
        TabClosureParams params = TabClosureParams.closeTab(tab0).uponExit(true).build();

        TabClosureParams newParams =
                TabRemoverImpl.fixupTabClosureParams(
                        mTabModel, params, /* placeholderTabs= */ null, /* preventUndo= */ false);

        assertTrue("No placeholder tabs, so the closure still exits the app", newParams.uponExit);
    }

    @Test
    public void testCloseTabs_ActorTaskDeletion() {
        // Use a real TabModelRemover to test the full flow, but mock the ActionConfirmationManager.
        TabModelRemover realRemover =
                spy(
                        new TabModelRemover(
                                RuntimeEnvironment.getApplication(),
                                mModalDialogManager,
                                () -> mTabModel));
        when(realRemover.getActionConfirmationManager()).thenReturn(mActionConfirmationManager);
        TabRemoverImpl realTabRemoverImpl = new TabRemoverImpl(realRemover);

        Tab tab0 = mTabModel.addTab(/* id= */ 0);
        TabClosureParams params = TabClosureParams.closeTab(tab0).build();

        // Setup ongoing task.
        when(mActorKeyedService.getActiveTasksCount()).thenReturn(1);
        when(mActorKeyedService.getActiveTaskIdOnTab(0, true)).thenReturn(123);

        realTabRemoverImpl.closeTabs(params, /* allowDialog= */ true, mListener);

        // Capture the callback passed to ActionConfirmationManager.
        verify(mActionConfirmationManager)
                .processActorTaskDeletionAttempt(mOnResultCaptor.capture());

        // Confirm the dialog.
        mOnResultCaptor.getValue().onResult(ActionConfirmationResult.CONFIRMATION_POSITIVE);

        // Verify task is stopped.
        verify(mActorKeyedService).stopTask(123, StoppedReason.STOPPED_BY_USER);

        // Verify the action is performed.
        verify(mTabModel).closeTabs(any(TabClosureParams.class));
    }

    @Test
    public void testRemoveTabHandler_NoDialog() {
        int id = 0;
        Tab tab0 = mTabModel.addTab(id);
        tab0.setTabGroupId(TAB_GROUP_ID.tabGroupId);

        mTabRemoverImpl.removeTab(tab0, /* allowDialog= */ false, mListener);
        verify(mTabModelRemover).doTabRemovalFlow(mHandlerCaptor.capture(), eq(false));
        TabModelRemoverFlowHandler handler = mHandlerCaptor.getValue();

        SavedTabGroupTab savedTab = new SavedTabGroupTab();
        savedTab.localId = id;
        SavedTabGroup savedTabGroup = new SavedTabGroup();
        savedTabGroup.localId = TAB_GROUP_ID;
        savedTabGroup.collaborationId = COLLABORATION_ID;
        savedTabGroup.savedTabs.add(savedTab);
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {SYNC_ID});
        when(mTabGroupSyncService.getGroup(SYNC_ID)).thenReturn(savedTabGroup);

        GroupsPendingDestroy groupsPendingDestroy = handler.computeGroupsPendingDestroy();
        assertFalse(groupsPendingDestroy.isEmpty());
        assertFalse(groupsPendingDestroy.collaborationGroupsDestroyed.isEmpty());
        assertTrue(groupsPendingDestroy.syncedGroupsDestroyed.isEmpty());

        Tab placeholderTab = mTabModel.addTab(/* id= */ 1);
        handler.onPlaceholderTabsCreated(List.of(placeholderTab));

        handler.performAction();
        verify(mListener)
                .willPerformActionOrShowDialog(DialogType.NONE, /* willSkipDialog= */ true);
        verify(mTabModel).removeTab(tab0);
        verify(mListener)
                .onConfirmationDialogResult(
                        DialogType.NONE, ActionConfirmationResult.IMMEDIATE_CONTINUE);
        verifyNoMoreInteractions(mListener);
    }
}
