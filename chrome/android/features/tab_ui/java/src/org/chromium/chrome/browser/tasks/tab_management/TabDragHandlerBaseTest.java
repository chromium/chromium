// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.view.DragEvent;
import android.view.View;
import android.view.Window;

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

import org.chromium.base.Token;
import org.chromium.base.UserDataHost;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.dragdrop.ChromeDropDataAndroid;
import org.chromium.chrome.browser.dragdrop.ChromeMultiTabDropDataAndroid;
import org.chromium.chrome.browser.dragdrop.ChromeTabDropDataAndroid;
import org.chromium.chrome.browser.dragdrop.ChromeTabGroupDropDataAndroid;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestrator;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestratorFactory;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabDragStateData;
import org.chromium.chrome.browser.tabmodel.TabGroupMetadata;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelObserver;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.dragdrop.DragAndDropDelegate;
import org.chromium.ui.dragdrop.DragDropGlobalState;
import org.chromium.url.JUnitTestGURLs;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;

/** Unit tests for {@link TabDragHandlerBase}. */
@RunWith(BaseRobolectricTestRunner.class)
@SuppressWarnings("DoNotMock") // TODO(567604165): Remove mocking of Views / Activities
public class TabDragHandlerBaseTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Activity mActivity;
    @Mock private Profile mProfile;
    @Mock private MultiInstanceManager mMultiInstanceManager;
    @Mock private MultiInstanceOrchestrator mMultiInstanceOrchestrator;
    @Mock private DragAndDropDelegate mDragAndDropDelegate;
    @Mock private View.DragShadowBuilder mDragShadowBuilder;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TabModel mTabModel;
    @Mock private TabWindowManager mTabWindowManager;
    @Captor private ArgumentCaptor<TabModelObserver> mTabModelObserverCaptor;

    private TabDragHandlerBase mTabDragHandler;
    private final SettableMonotonicObservableSupplier<TabModel> mCurrentTabModelSupplier =
            ObservableSuppliers.createMonotonic();

    @Before
    public void setUp() {
        MultiInstanceOrchestratorFactory.setInstanceForTesting(mMultiInstanceOrchestrator);
        when(mTabModelSelector.getCurrentTabModelSupplier()).thenReturn(mCurrentTabModelSupplier);
        when(mTabModelSelector.getModels()).thenReturn(Collections.singletonList(mTabModel));
        mCurrentTabModelSupplier.set(mTabModel);

        mTabDragHandler =
                new TabDragHandlerBase(
                        () -> mActivity,
                        mMultiInstanceManager,
                        mDragAndDropDelegate,
                        () -> mTabWindowManager) {
                    @Override
                    public boolean onDrag(View v, DragEvent event) {
                        return false;
                    }
                };
    }

    @After
    public void tearDown() {
        // startDrag() populates the static sDragToken and DragDropGlobalState without a
        // ResettersForTesting callback. destroy() releases both if this handler owns the drag, so
        // tests that never reach finishDrag() or destroy() don't leak state into later tests.
        mTabDragHandler.destroy();
    }

    private Tab createMockTab(int id) {
        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(id);
        when(tab.getUserDataHost()).thenReturn(new UserDataHost());
        when(tab.isDestroyed()).thenReturn(false);
        when(tab.getTitle()).thenReturn("Tab " + id);
        when(tab.getProfile()).thenReturn(mProfile);
        return tab;
    }

    @Test
    public void testStartDrag_SingleTab() {
        Tab tab = createMockTab(1);
        var dropData = new ChromeTabDropDataAndroid.Builder().withTab(tab).build();
        when(mDragAndDropDelegate.startDragAndDrop(any(), any(), any())).thenReturn(true);

        mTabDragHandler.startDrag(mock(View.class), mDragShadowBuilder, dropData);
        assertTrue(TabDragStateData.getForTab(tab).getIsDraggingSupplier().get());

        mTabDragHandler.finishDrag(true);
        assertFalse(TabDragStateData.getForTab(tab).getIsDraggingSupplier().get());
    }

    @Test
    public void testStartDrag_MultiTab() {
        Tab tab1 = createMockTab(1);
        Tab tab2 = createMockTab(2);
        List<Tab> tabs = Arrays.asList(tab1, tab2);
        var dropData = new ChromeMultiTabDropDataAndroid.Builder().withTabs(tabs).build();
        when(mDragAndDropDelegate.startDragAndDrop(any(), any(), any())).thenReturn(true);

        mTabDragHandler.startDrag(mock(View.class), mDragShadowBuilder, dropData);
        assertTrue(TabDragStateData.getForTab(tab1).getIsDraggingSupplier().get());
        assertTrue(TabDragStateData.getForTab(tab2).getIsDraggingSupplier().get());

        mTabDragHandler.finishDrag(true);
        assertFalse(TabDragStateData.getForTab(tab1).getIsDraggingSupplier().get());
        assertFalse(TabDragStateData.getForTab(tab2).getIsDraggingSupplier().get());
    }

    @Test
    public void testStartDrag_TabGroup() {
        Tab tab1 = createMockTab(1);
        Tab tab2 = createMockTab(2);
        List<Tab> tabs = Arrays.asList(tab1, tab2);
        TabGroupMetadata tabGroupMetadata = mock(TabGroupMetadata.class);
        var dropData =
                new ChromeTabGroupDropDataAndroid.Builder()
                        .withTabGroupMetadata(tabGroupMetadata)
                        .withTabs(tabs)
                        .build();
        when(mDragAndDropDelegate.startDragAndDrop(any(), any(), any())).thenReturn(true);

        mTabDragHandler.startDrag(mock(View.class), mDragShadowBuilder, dropData);
        assertTrue(TabDragStateData.getForTab(tab1).getIsDraggingSupplier().get());
        assertTrue(TabDragStateData.getForTab(tab2).getIsDraggingSupplier().get());

        mTabDragHandler.finishDrag(true);
        assertFalse(TabDragStateData.getForTab(tab1).getIsDraggingSupplier().get());
        assertFalse(TabDragStateData.getForTab(tab2).getIsDraggingSupplier().get());
    }

    @Test
    public void testStartDrag_Fail() {
        Tab tab = createMockTab(1);
        var dropData = new ChromeTabDropDataAndroid.Builder().withTab(tab).build();
        when(mDragAndDropDelegate.startDragAndDrop(any(), any(), any())).thenReturn(false);

        mTabDragHandler.startDrag(mock(View.class), mDragShadowBuilder, dropData);
        assertFalse(TabDragStateData.getOrCreateForTab(tab).getIsDraggingSupplier().get());
    }

    @Test
    public void testCloseTab_WhenDraggingSingleTab_CancelsDrag() {
        mTabDragHandler.setTabModelSelector(mTabModelSelector);
        verify(mTabModel).addObserver(mTabModelObserverCaptor.capture());
        TabModelObserver observer = mTabModelObserverCaptor.getValue();

        Tab tab = createMockTab(1);
        View dragSourceView = mock(View.class);
        when(dragSourceView.isAttachedToWindow()).thenReturn(true);
        var dropData = new ChromeTabDropDataAndroid.Builder().withTab(tab).build();
        when(mDragAndDropDelegate.startDragAndDrop(any(), any(), any())).thenReturn(true);

        mTabDragHandler.startDrag(dragSourceView, mDragShadowBuilder, dropData);

        observer.willCloseTabs(
                Collections.singletonList(tab), /* isAllTabs= */ false, /* allowUndo= */ true);
        verify(dragSourceView).cancelDragAndDrop();
    }

    @Test
    public void testCloseTab_WhenDraggingDifferentTab_DoesNotCancelDrag() {
        mTabDragHandler.setTabModelSelector(mTabModelSelector);
        verify(mTabModel).addObserver(mTabModelObserverCaptor.capture());
        TabModelObserver observer = mTabModelObserverCaptor.getValue();

        Tab tab1 = createMockTab(1);
        Tab tab2 = createMockTab(2);
        View dragSourceView = mock(View.class);
        // Attached, so that never() below verifies the tab identity check rather than just an
        // unattached view being unable to cancel.
        when(dragSourceView.isAttachedToWindow()).thenReturn(true);
        var dropData = new ChromeTabDropDataAndroid.Builder().withTab(tab1).build();
        when(mDragAndDropDelegate.startDragAndDrop(any(), any(), any())).thenReturn(true);

        mTabDragHandler.startDrag(dragSourceView, mDragShadowBuilder, dropData);

        observer.willCloseTabs(
                Collections.singletonList(tab2), /* isAllTabs= */ false, /* allowUndo= */ true);
        verify(dragSourceView, never()).cancelDragAndDrop();
    }

    @Test
    public void testCloseTabs_WhenDraggingMultiTab_CancelsDragIfOneTabClosed() {
        mTabDragHandler.setTabModelSelector(mTabModelSelector);
        verify(mTabModel).addObserver(mTabModelObserverCaptor.capture());
        TabModelObserver observer = mTabModelObserverCaptor.getValue();

        Tab tab1 = createMockTab(1);
        Tab tab2 = createMockTab(2);
        View dragSourceView = mock(View.class);
        when(dragSourceView.isAttachedToWindow()).thenReturn(true);
        var dropData =
                new ChromeMultiTabDropDataAndroid.Builder()
                        .withTabs(Arrays.asList(tab1, tab2))
                        .build();
        when(mDragAndDropDelegate.startDragAndDrop(any(), any(), any())).thenReturn(true);

        mTabDragHandler.startDrag(dragSourceView, mDragShadowBuilder, dropData);

        observer.willCloseTabs(
                Collections.singletonList(tab2), /* isAllTabs= */ false, /* allowUndo= */ true);
        verify(dragSourceView).cancelDragAndDrop();
    }

    @Test
    public void testCloseTab_WhenDraggingTabGroup_CancelsDragIfOneGroupTabClosed() {
        mTabDragHandler.setTabModelSelector(mTabModelSelector);
        verify(mTabModel).addObserver(mTabModelObserverCaptor.capture());
        TabModelObserver observer = mTabModelObserverCaptor.getValue();

        Tab tab1 = createMockTab(1);
        Tab tab2 = createMockTab(2);
        View dragSourceView = mock(View.class);
        when(dragSourceView.isAttachedToWindow()).thenReturn(true);
        TabGroupMetadata tabGroupMetadata = mock(TabGroupMetadata.class);
        var dropData =
                new ChromeTabGroupDropDataAndroid.Builder()
                        .withTabGroupMetadata(tabGroupMetadata)
                        .withTabs(Arrays.asList(tab1, tab2))
                        .build();
        when(mDragAndDropDelegate.startDragAndDrop(any(), any(), any())).thenReturn(true);

        mTabDragHandler.startDrag(dragSourceView, mDragShadowBuilder, dropData);

        observer.willCloseTabs(
                Collections.singletonList(tab1), /* isAllTabs= */ false, /* allowUndo= */ true);
        verify(dragSourceView).cancelDragAndDrop();
    }

    @Test
    public void testDestroy_CleansUpObserver() {
        mTabDragHandler.setTabModelSelector(mTabModelSelector);
        verify(mTabModel).addObserver(mTabModelObserverCaptor.capture());
        TabModelObserver observer = mTabModelObserverCaptor.getValue();

        mTabDragHandler.destroy();
        verify(mTabModel).removeObserver(observer);
    }

    @Test
    public void testDestroy_WithActiveDrag_CancelsAndReleasesState() {
        mTabDragHandler.setTabModelSelector(mTabModelSelector);
        Tab tab = createMockTab(1);
        View dragSourceView = mock(View.class);
        when(dragSourceView.isAttachedToWindow()).thenReturn(true);
        var dropData = new ChromeTabDropDataAndroid.Builder().withTab(tab).build();
        when(mDragAndDropDelegate.startDragAndDrop(any(), any(), any())).thenReturn(true);

        mTabDragHandler.startDrag(dragSourceView, mDragShadowBuilder, dropData);
        assertTrue(DragDropGlobalState.hasValue());
        assertTrue(TabDragStateData.getForTab(tab).getIsDraggingSupplier().get());

        mTabDragHandler.destroy();

        verify(dragSourceView).cancelDragAndDrop();
        assertFalse(
                "Process-wide drag state must not outlive the handler that owns it.",
                DragDropGlobalState.hasValue());
        assertFalse(mTabDragHandler.isViewDraggingInProgress());
        assertFalse(TabDragStateData.getForTab(tab).getIsDraggingSupplier().get());
    }

    @Test
    public void testDestroy_WithDetachedSourceView_CancelsViaDecorView() {
        // Models the vertical tabs rail hiding mid-drag: the source view's subtree is detached
        // while the OS drag is still live, so the cancel has to go through a view that is still
        // attached to this window.
        View decorView = mock(View.class);
        when(decorView.isAttachedToWindow()).thenReturn(true);
        Window window = mock(Window.class);
        when(window.peekDecorView()).thenReturn(decorView);
        when(mActivity.getWindow()).thenReturn(window);

        mTabDragHandler.setTabModelSelector(mTabModelSelector);
        Tab tab = createMockTab(1);
        View dragSourceView = mock(View.class);
        when(dragSourceView.isAttachedToWindow()).thenReturn(false);
        var dropData = new ChromeTabDropDataAndroid.Builder().withTab(tab).build();
        when(mDragAndDropDelegate.startDragAndDrop(any(), any(), any())).thenReturn(true);

        mTabDragHandler.startDrag(dragSourceView, mDragShadowBuilder, dropData);
        mTabDragHandler.destroy();

        verify(dragSourceView, never()).cancelDragAndDrop();
        verify(decorView).cancelDragAndDrop();
        assertFalse(DragDropGlobalState.hasValue());
    }

    @Test
    public void testDestroy_WithoutActiveDrag_DoesNotClearPeerDragState() {
        // This handler never started a drag, so it must leave state owned by another window alone.
        DragDropGlobalState.setInstanceForTesting(mock(DragDropGlobalState.class));

        mTabDragHandler.setTabModelSelector(mTabModelSelector);
        mTabDragHandler.destroy();

        assertTrue(
                "A handler that did not start the drag must not clear the process-wide state.",
                DragDropGlobalState.hasValue());
    }

    @Test
    public void testCancelDrag_DetachedSourceViewWithNoFallback_ReportsFailure() {
        // No decor view is reachable, so nothing can carry the cancel. Reporting SUCCESS here
        // would tell the back press manager the drag was cancelled when it is still running.
        mTabDragHandler.setTabModelSelector(mTabModelSelector);
        Tab tab = createMockTab(1);
        View dragSourceView = mock(View.class);
        when(dragSourceView.isAttachedToWindow()).thenReturn(false);
        var dropData = new ChromeTabDropDataAndroid.Builder().withTab(tab).build();
        when(mDragAndDropDelegate.startDragAndDrop(any(), any(), any())).thenReturn(true);

        mTabDragHandler.startDrag(dragSourceView, mDragShadowBuilder, dropData);

        assertFalse(mTabDragHandler.handleEscPress());
        verify(dragSourceView, never()).cancelDragAndDrop();
    }

    @Test
    public void testCancelDrag_AttachedSourceView_ReportsSuccess() {
        mTabDragHandler.setTabModelSelector(mTabModelSelector);
        Tab tab = createMockTab(1);
        View dragSourceView = mock(View.class);
        when(dragSourceView.isAttachedToWindow()).thenReturn(true);
        var dropData = new ChromeTabDropDataAndroid.Builder().withTab(tab).build();
        when(mDragAndDropDelegate.startDragAndDrop(any(), any(), any())).thenReturn(true);

        mTabDragHandler.startDrag(dragSourceView, mDragShadowBuilder, dropData);

        assertTrue(mTabDragHandler.handleEscPress());
        verify(dragSourceView).cancelDragAndDrop();
    }

    @Test
    public void testCancelDrag_DetachedSourceView_CancelsViaDecorView() {
        // Same detached-source scenario as testDestroy_WithDetachedSourceView_CancelsViaDecorView,
        // but through the back press path: the cancel must go through the still-attached decor
        // view and report SUCCESS.
        View decorView = mock(View.class);
        when(decorView.isAttachedToWindow()).thenReturn(true);
        Window window = mock(Window.class);
        when(window.peekDecorView()).thenReturn(decorView);
        when(mActivity.getWindow()).thenReturn(window);

        mTabDragHandler.setTabModelSelector(mTabModelSelector);
        Tab tab = createMockTab(1);
        View dragSourceView = mock(View.class);
        when(dragSourceView.isAttachedToWindow()).thenReturn(false);
        var dropData = new ChromeTabDropDataAndroid.Builder().withTab(tab).build();
        when(mDragAndDropDelegate.startDragAndDrop(any(), any(), any())).thenReturn(true);

        mTabDragHandler.startDrag(dragSourceView, mDragShadowBuilder, dropData);

        assertTrue(mTabDragHandler.handleEscPress());
        verify(dragSourceView, never()).cancelDragAndDrop();
        verify(decorView).cancelDragAndDrop();
    }

    @Test
    public void testPrepareDropData_PopulatesWindowId() {
        mTabDragHandler.setTabModelSelector(mTabModelSelector);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mTabModel);
        when(mTabWindowManager.getIdForWindow(mActivity)).thenReturn(3);
        Tab tab1 = createMockTab(1);
        Tab tab2 = createMockTab(2);
        when(tab1.getUrl()).thenReturn(JUnitTestGURLs.URL_1);
        when(tab2.getUrl()).thenReturn(JUnitTestGURLs.URL_2);

        ChromeDropDataAndroid tabDropData = mTabDragHandler.prepareTabDropData(tab1);
        assertEquals(3, tabDropData.windowId);

        ChromeDropDataAndroid multiTabDropData =
                mTabDragHandler.prepareMultiTabDropData(new ArrayList<>(List.of(tab1, tab2)), tab1);
        assertEquals(3, multiTabDropData.windowId);

        Token groupId = new Token(1L, 2L);
        when(tab1.getTabGroupId()).thenReturn(TabGroupId.fromOptionalToken(groupId));
        when(mTabModel.getTabsInGroup(TabGroupId.fromOptionalToken(groupId)))
                .thenReturn(List.of(tab1, tab2));
        when(mTabModel.getTabGroupTitle(TabGroupId.fromRawToken(groupId))).thenReturn("Group");
        ChromeTabGroupDropDataAndroid groupDropData =
                (ChromeTabGroupDropDataAndroid) mTabDragHandler.prepareGroupDropData(groupId);
        assertNotNull(groupDropData.tabGroupMetadata);
        assertEquals(3, groupDropData.tabGroupMetadata.sourceWindowId);
    }
}
