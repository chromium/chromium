// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor.background_tabs;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.os.Looper;

import org.junit.After;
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
import org.robolectric.Robolectric;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowSystemClock;

import org.chromium.base.Callback;
import org.chromium.base.UserDataHost;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.actor.ActorKeyedService;
import org.chromium.chrome.browser.actor.ActorKeyedServiceFactory;
import org.chromium.chrome.browser.actor.ActorMetrics;
import org.chromium.chrome.browser.actor.ActorMetrics.ActorFetchTabIdStatus;
import org.chromium.chrome.browser.actor.ActorTask;
import org.chromium.chrome.browser.actor.ActorTaskState;
import org.chromium.chrome.browser.actor.foreground_service.ActorForegroundServiceController;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicKeyedService;
import org.chromium.chrome.browser.glic.GlicKeyedServiceFactory;
import org.chromium.chrome.browser.layouts.LayoutManager;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.offscreen_rendering.OffscreenRenderingCaller;
import org.chromium.chrome.browser.offscreen_rendering.OffscreenRenderingManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabDelegateFactory;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab.TabState;
import org.chromium.chrome.browser.tab.TabStateAttributes;
import org.chromium.chrome.browser.tab.TabStateAttributes.DirtinessState;
import org.chromium.chrome.browser.tab.TabStateAttributesRegistry;
import org.chromium.chrome.browser.tab.TabStateExtractor;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabGroupMergeNotificationType;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelObserver;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorObserver;
import org.chromium.chrome.browser.tabmodel.TabRemover;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModel;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModelSelector;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.SavedTabGroupTab;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.url.GURL;

import java.util.Arrays;
import java.util.Collections;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Set;
import java.util.concurrent.TimeUnit;

/** Unit tests for {@link ActorTabStateHelper}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(shadows = {ShadowSystemClock.class})
public class ActorTabStateHelperTest {
    private static final int TAB_ID = 100;
    private static final int OTHER_TAB_ID = 102;
    private static final boolean IS_PINNED = false;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TabModel mTabModel;
    @Mock private TabRemover mTabRemover;
    @Mock private Tab mTab;
    @Mock private Profile mProfile;
    @Mock private ActorKeyedService mActorKeyedService;
    @Mock private TabCreator mTabCreator;
    @Mock private Tab mPlaceholderTab;
    @Mock private Callback<Tab> mOnTabDetaching;
    @Mock private Callback<Tab> mOnTabSelected;
    @Mock private LayoutManager mLayoutManager;
    @Mock private ProfileProvider mProfileProvider;
    @Mock private GlicKeyedService mGlicKeyedService;
    @Captor private ArgumentCaptor<TabModelObserver> mTabModelObserverCaptor;

    private Activity mActivity;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).get();
        ActorKeyedServiceFactory.setForTesting(mActorKeyedService);
        when(mTabModelSelector.getModel(false)).thenReturn(mTabModel);
        when(mTabModelSelector.getCurrentTabModelSupplier())
                .thenReturn(ObservableSuppliers.createMonotonic(mTabModel));
        when(mTabModelSelector.getModels()).thenReturn(Collections.singletonList(mTabModel));
    }

    @After
    public void tearDown() {
        ActorKeyedServiceFactory.setForTesting(null);
        GlicKeyedServiceFactory.setForTesting(null);
        OffscreenRenderingManager.setInstanceForTesting(null);
        TabStateExtractor.resetTabStatesForTesting();
    }

    private void setupModelSelectorAndProfile() {
        when(mTabModelSelector.getModel(false)).thenReturn(mTabModel);
        when(mTabModel.getProfile()).thenReturn(mProfile);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
    }

    private void setupPlaceholderCreationMocks(boolean isPinned) {
        when(mTab.getId()).thenReturn(TAB_ID);
        when(mTab.getIsPinned()).thenReturn(isPinned);
        when(mTabModel.indexOf(mTab)).thenReturn(0);
        when(mTabModel.getTabCreator()).thenReturn(mTabCreator);
        when(mTabCreator.createFrozenTab(any(), anyInt(), eq(1), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(mPlaceholderTab);
    }

    private void setupDetachmentMocks() {
        setupModelSelectorAndProfile();
        when(mActorKeyedService.getActiveTasksCount()).thenReturn(1);
        when(mTabModel.iterator()).thenReturn(Collections.singletonList(mTab).iterator());

        ActorTask activeTask = mockTask(500, Collections.singleton(TAB_ID));
        when(activeTask.isUnderActorControl()).thenReturn(true);
        when(mActorKeyedService.getActiveTasks()).thenReturn(Collections.singletonList(activeTask));
        when(mTabModel.getTabById(TAB_ID)).thenReturn(mTab);

        when(mPlaceholderTab.getId()).thenReturn(101);
        when(mTabModel.getTabRemover()).thenReturn(mTabRemover);
        setupPlaceholderCreationMocks(IS_PINNED);
        TabStateExtractor.setTabStateForTesting(TAB_ID, new TabState());
    }

    private Tab addSecondTabToModel(int tabId) {
        Tab secondTab = mock(Tab.class);
        when(secondTab.getId()).thenReturn(tabId);
        when(mTabModel.iterator()).thenReturn(Arrays.asList(mTab, secondTab).iterator());
        when(mTabModel.indexOf(secondTab)).thenReturn(1);
        when(mTabCreator.createFrozenTab(any(), anyInt(), eq(2), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(mPlaceholderTab);
        TabStateExtractor.setTabStateForTesting(tabId, new TabState());
        return secondTab;
    }

    private static ActorTask mockTask(int taskId, Set<Integer> tabIds) {
        ActorTask task = mock(ActorTask.class);
        when(task.getId()).thenReturn(taskId);
        when(task.getState()).thenReturn(ActorTaskState.ACTING);
        when(task.getTabs()).thenReturn(tabIds);
        return task;
    }

    @Test
    public void testDetachActiveBackgroundSessions_WithActiveTask_TransitionsTab() {
        setupDetachmentMocks();
        Tab otherTab = mock(Tab.class);
        when(mTabModel.isActiveModel()).thenReturn(true);
        when(mTabModel.index()).thenReturn(1);
        when(mTabModel.getTabAt(1)).thenReturn(otherTab);

        TabState testTabState = new TabState();
        TabStateExtractor.setTabStateForTesting(TAB_ID, testTabState);

        List<BackgroundSession> sessions =
                ActorTabStateHelper.detachActiveBackgroundSessions(
                        mTabModelSelector, 42, mOnTabDetaching);

        assertEquals(1, sessions.size());
        assertEquals(mTab, sessions.get(0).getLastActiveTab());
        assertEquals(Integer.valueOf(500), sessions.get(0).getTaskId());
        assertEquals(1, sessions.get(0).getTabDataList().size());
        assertEquals(
                Integer.valueOf(101),
                sessions.get(0).getTabDataList().get(0).getPlaceholderTabId());
        assertEquals(0, sessions.get(0).getTabDataList().get(0).getOriginalTabIndex());
        assertEquals(42, sessions.get(0).getTabDataList().get(0).getTabWindowId());

        InOrder inOrder = inOrder(mOnTabDetaching, mTabRemover);
        inOrder.verify(mOnTabDetaching).onResult(mTab);
        inOrder.verify(mTabRemover).removeTab(mTab, false);

        verify(mTabCreator)
                .createFrozenTab(eq(testTabState), anyInt(), eq(1), eq(TabLaunchType.FROM_RESTORE));
        verify(mTabModel, never()).setIndex(anyInt(), anyInt());
        verify(mTabModel, never()).pinTab(anyInt(), anyBoolean());
    }

    @Test
    public void testDetachActiveBackgroundSessions_ActiveTab_SelectsPlaceholderWithFromExit() {
        setupDetachmentMocks();
        when(mTabModel.isActiveModel()).thenReturn(true);
        when(mTabModel.index()).thenReturn(0);
        when(mTabModel.getTabAt(0)).thenReturn(mTab);
        when(mTabModel.indexOf(mPlaceholderTab)).thenReturn(1);

        TabState testTabState = new TabState();
        TabStateExtractor.setTabStateForTesting(TAB_ID, testTabState);

        List<BackgroundSession> sessions =
                ActorTabStateHelper.detachActiveBackgroundSessions(
                        mTabModelSelector, 42, mOnTabDetaching);

        assertEquals(1, sessions.size());
        InOrder inOrder = inOrder(mTabModel, mOnTabDetaching, mTabRemover);
        inOrder.verify(mTabModel).setIndex(1, TabSelectionType.FROM_EXIT);
        inOrder.verify(mOnTabDetaching).onResult(mTab);
        inOrder.verify(mTabRemover).removeTab(mTab, false);
    }

    @Test
    public void testDetachActiveBackgroundSessions_IncognitoActive_DoesNotSelectPlaceholder() {
        setupDetachmentMocks();
        when(mTabModel.isActiveModel()).thenReturn(false);
        when(mTabModel.index()).thenReturn(0);
        when(mTabModel.getTabAt(0)).thenReturn(mTab);
        when(mTabModel.indexOf(mPlaceholderTab)).thenReturn(1);

        TabState testTabState = new TabState();
        TabStateExtractor.setTabStateForTesting(TAB_ID, testTabState);

        List<BackgroundSession> sessions =
                ActorTabStateHelper.detachActiveBackgroundSessions(
                        mTabModelSelector, 42, mOnTabDetaching);

        assertEquals(1, sessions.size());
        verify(mTabModel, never()).setIndex(anyInt(), anyInt());
    }

    @Test
    public void testDetachActiveBackgroundSessions_NoActiveTask_NoTransition() {
        setupModelSelectorAndProfile();
        when(mActorKeyedService.getActiveTasksCount()).thenReturn(0);

        List<BackgroundSession> sessions =
                ActorTabStateHelper.detachActiveBackgroundSessions(
                        mTabModelSelector, 0, mOnTabDetaching);

        assertTrue(sessions.isEmpty());
        verify(mOnTabDetaching, never()).onResult(any());
        verify(mTabRemover, never()).removeTab(any(), eq(false));
    }

    @Test
    public void testDetachActiveBackgroundSessions_PausedTask_TransitionsTab() {
        setupDetachmentMocks();

        ActorTask mockTask = mock(ActorTask.class);
        when(mockTask.getId()).thenReturn(500);
        when(mockTask.isCompleted()).thenReturn(false);
        when(mockTask.isUnderActorControl()).thenReturn(false);
        when(mockTask.getState()).thenReturn(ActorTaskState.PAUSED_BY_USER);
        when(mockTask.getTabs()).thenReturn(Collections.singleton(TAB_ID));
        when(mActorKeyedService.getActiveTasks()).thenReturn(Collections.singletonList(mockTask));

        TabState testTabState = new TabState();
        TabStateExtractor.setTabStateForTesting(TAB_ID, testTabState);

        List<BackgroundSession> sessions =
                ActorTabStateHelper.detachActiveBackgroundSessions(
                        mTabModelSelector, 42, mOnTabDetaching);

        assertEquals(1, sessions.size());
        assertEquals(mTab, sessions.get(0).getLastActiveTab());
        assertEquals(Integer.valueOf(500), sessions.get(0).getTaskId());
        assertEquals(1, sessions.get(0).getTabDataList().size());
        assertEquals(
                Integer.valueOf(101),
                sessions.get(0).getTabDataList().get(0).getPlaceholderTabId());
        assertEquals(0, sessions.get(0).getTabDataList().get(0).getOriginalTabIndex());
        assertEquals(42, sessions.get(0).getTabDataList().get(0).getTabWindowId());

        InOrder inOrder = inOrder(mOnTabDetaching, mTabRemover);
        inOrder.verify(mOnTabDetaching).onResult(mTab);
        inOrder.verify(mTabRemover).removeTab(mTab, false);

        verify(mTabCreator)
                .createFrozenTab(eq(testTabState), anyInt(), eq(1), eq(TabLaunchType.FROM_RESTORE));
        verify(mTabModel, never()).pinTab(anyInt(), anyBoolean());
    }

    @Test
    public void testDetachActiveBackgroundSessions_WaitingOnUserTask_TransitionsTab() {
        setupDetachmentMocks();

        ActorTask mockTask = mock(ActorTask.class);
        when(mockTask.getId()).thenReturn(500);
        when(mockTask.isCompleted()).thenReturn(false);
        when(mockTask.isUnderActorControl()).thenReturn(false);
        when(mockTask.getState()).thenReturn(ActorTaskState.WAITING_ON_USER);
        when(mockTask.getTabs()).thenReturn(Collections.singleton(TAB_ID));
        when(mActorKeyedService.getActiveTasks()).thenReturn(Collections.singletonList(mockTask));

        TabState testTabState = new TabState();
        TabStateExtractor.setTabStateForTesting(TAB_ID, testTabState);

        List<BackgroundSession> sessions =
                ActorTabStateHelper.detachActiveBackgroundSessions(
                        mTabModelSelector, 42, mOnTabDetaching);

        assertEquals(1, sessions.size());
        assertEquals(mTab, sessions.get(0).getLastActiveTab());
        assertEquals(Integer.valueOf(500), sessions.get(0).getTaskId());
        assertEquals(1, sessions.get(0).getTabDataList().size());
        assertEquals(
                Integer.valueOf(101),
                sessions.get(0).getTabDataList().get(0).getPlaceholderTabId());
        assertEquals(0, sessions.get(0).getTabDataList().get(0).getOriginalTabIndex());
        assertEquals(42, sessions.get(0).getTabDataList().get(0).getTabWindowId());

        InOrder inOrder = inOrder(mOnTabDetaching, mTabRemover);
        inOrder.verify(mOnTabDetaching).onResult(mTab);
        inOrder.verify(mTabRemover).removeTab(mTab, false);

        verify(mTabCreator)
                .createFrozenTab(eq(testTabState), anyInt(), eq(1), eq(TabLaunchType.FROM_RESTORE));
        verify(mTabModel, never()).pinTab(anyInt(), anyBoolean());
    }

    @Test
    public void testDetachActiveBackgroundSessions_TasksNotRunning_NoTransition() {
        setupModelSelectorAndProfile();
        when(mActorKeyedService.getActiveTasksCount()).thenReturn(1);

        ActorTask mockTask = mock(ActorTask.class);
        when(mockTask.getId()).thenReturn(500);
        when(mockTask.isCompleted()).thenReturn(true);
        when(mockTask.getTabs()).thenReturn(Collections.singleton(TAB_ID));
        when(mActorKeyedService.getActiveTasks()).thenReturn(Collections.singletonList(mockTask));

        List<BackgroundSession> sessions =
                ActorTabStateHelper.detachActiveBackgroundSessions(
                        mTabModelSelector, 0, mOnTabDetaching);

        assertTrue(sessions.isEmpty());
        verify(mOnTabDetaching, never()).onResult(any());
        verify(mTabRemover, never()).removeTab(any(), eq(false));
    }

    @Test
    public void testDetachActiveBackgroundSessions_MultipleTabsSameTask_GroupedInSession() {
        setupDetachmentMocks();

        Tab tab2 = mock(Tab.class);
        when(tab2.getId()).thenReturn(102);
        when(tab2.getIsPinned()).thenReturn(false);

        when(mTabModel.iterator()).thenReturn(Arrays.asList(mTab, tab2).iterator());
        when(mTabModel.getTabById(102)).thenReturn(tab2);
        when(mTabModel.indexOf(tab2)).thenReturn(1);
        when(mTabCreator.createFrozenTab(any(), anyInt(), eq(2), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(mPlaceholderTab);

        ActorTask mockTask = mock(ActorTask.class);
        when(mockTask.getId()).thenReturn(500);
        when(mockTask.isUnderActorControl()).thenReturn(true);
        when(mockTask.getTabs()).thenReturn(new LinkedHashSet<>(Arrays.asList(TAB_ID, 102)));
        when(mActorKeyedService.getActiveTasks()).thenReturn(Collections.singletonList(mockTask));

        TabState testTabState = new TabState();
        TabStateExtractor.setTabStateForTesting(TAB_ID, testTabState);
        TabStateExtractor.setTabStateForTesting(102, testTabState);

        List<BackgroundSession> sessions =
                ActorTabStateHelper.detachActiveBackgroundSessions(
                        mTabModelSelector, 0, mOnTabDetaching);

        assertEquals(1, sessions.size());
        assertEquals(2, sessions.get(0).getTabs().size());
        assertEquals(mTab, sessions.get(0).getTabs().get(0));
        assertEquals(tab2, sessions.get(0).getTabs().get(1));
        assertEquals(tab2, sessions.get(0).getLastActiveTab());
        assertEquals(0, sessions.get(0).getTabDataList().get(0).getOriginalTabIndex());
        assertEquals(1, sessions.get(0).getTabDataList().get(1).getOriginalTabIndex());

        InOrder inOrder = inOrder(mOnTabDetaching, mTabRemover);
        inOrder.verify(mOnTabDetaching).onResult(mTab);
        inOrder.verify(mTabRemover).removeTab(mTab, false);
        inOrder.verify(mOnTabDetaching).onResult(tab2);
        inOrder.verify(mTabRemover).removeTab(tab2, false);
    }

    @Test
    public void testDetachActiveBackgroundSessions_TaskWithoutTabs_DetachesGlicPinnedTab() {
        setupDetachmentMocks();
        ActorTask taskWithoutTabs = mockTask(500, Collections.emptySet());
        when(taskWithoutTabs.getGlicPinnedTabs()).thenReturn(Collections.singleton(TAB_ID));
        when(mActorKeyedService.getActiveTasks())
                .thenReturn(Collections.singletonList(taskWithoutTabs));

        List<BackgroundSession> sessions =
                ActorTabStateHelper.detachActiveBackgroundSessions(
                        mTabModelSelector, 42, mOnTabDetaching);

        assertEquals(1, sessions.size());
        assertEquals(Integer.valueOf(500), sessions.get(0).getTaskId());
        assertEquals(mTab, sessions.get(0).getLastActiveTab());
        assertEquals(
                Integer.valueOf(101),
                sessions.get(0).getTabDataList().get(0).getPlaceholderTabId());
        assertEquals(42, sessions.get(0).getTabDataList().get(0).getTabWindowId());
        verify(mTabRemover).removeTab(mTab, false);
    }

    @Test
    public void testDetachActiveBackgroundSessions_NonContextualTaskWithoutTabs_NoTransition() {
        setupDetachmentMocks();
        ActorTask taskWithoutTabs = mockTask(500, Collections.emptySet());
        when(taskWithoutTabs.getGlicPinnedTabs()).thenReturn(Collections.emptySet());
        when(mActorKeyedService.getActiveTasks())
                .thenReturn(Collections.singletonList(taskWithoutTabs));

        List<BackgroundSession> sessions =
                ActorTabStateHelper.detachActiveBackgroundSessions(
                        mTabModelSelector, 42, mOnTabDetaching);

        assertTrue(sessions.isEmpty());
        verify(taskWithoutTabs).getGlicPinnedTabs();
        verify(mOnTabDetaching, never()).onResult(any());
        verify(mTabRemover, never()).removeTab(any(), anyBoolean());
    }

    @Test
    public void testDetachActiveBackgroundSessions_TaskOwnsOtherTab_GlicPinnedTabNotDetached() {
        setupDetachmentMocks();
        Tab otherTab = addSecondTabToModel(OTHER_TAB_ID);
        ActorTask owningTask = mockTask(600, Collections.singleton(OTHER_TAB_ID));
        when(owningTask.getGlicPinnedTabs()).thenReturn(Collections.singleton(TAB_ID));
        when(mActorKeyedService.getActiveTasks()).thenReturn(Collections.singletonList(owningTask));

        List<BackgroundSession> sessions =
                ActorTabStateHelper.detachActiveBackgroundSessions(
                        mTabModelSelector, 42, mOnTabDetaching);

        assertEquals(1, sessions.size());
        assertEquals(Integer.valueOf(600), sessions.get(0).getTaskId());
        assertEquals(Collections.singletonList(otherTab), sessions.get(0).getTabs());
        assertEquals(1, sessions.get(0).getTabDataList().get(0).getOriginalTabIndex());
        verify(mTabRemover).removeTab(otherTab, false);
        verify(mTabRemover, never()).removeTab(mTab, false);
    }

    @Test
    public void
            testDetachActiveBackgroundSessions_TaskWithoutTabs_MultipleGlicPinnedTabs_DetachesOnlySelected() {
        setupDetachmentMocks();
        Tab otherTab = addSecondTabToModel(OTHER_TAB_ID);
        when(mTabModel.index()).thenReturn(0);
        when(mTabModel.getTabAt(0)).thenReturn(mTab);
        ActorTask taskWithoutTabs = mockTask(500, Collections.emptySet());
        when(taskWithoutTabs.getGlicPinnedTabs()).thenReturn(Set.of(TAB_ID, OTHER_TAB_ID));
        when(mActorKeyedService.getActiveTasks())
                .thenReturn(Collections.singletonList(taskWithoutTabs));

        List<BackgroundSession> sessions =
                ActorTabStateHelper.detachActiveBackgroundSessions(
                        mTabModelSelector, 42, mOnTabDetaching);

        assertEquals(1, sessions.size());
        assertEquals(Integer.valueOf(500), sessions.get(0).getTaskId());
        assertEquals(Collections.singletonList(mTab), sessions.get(0).getTabs());
        verify(mTabRemover).removeTab(mTab, false);
        verify(mTabRemover, never()).removeTab(otherTab, false);
    }

    @Test
    public void
            testDetachActiveBackgroundSessions_TaskWithoutTabs_MultipleNonSelectedGlicPinnedTabs_NoTransition() {
        setupDetachmentMocks();
        addSecondTabToModel(OTHER_TAB_ID);
        when(mTabModel.index()).thenReturn(0);
        when(mTabModel.getTabAt(0)).thenReturn(mTab);
        ActorTask taskWithoutTabs = mockTask(500, Collections.emptySet());
        when(taskWithoutTabs.getGlicPinnedTabs()).thenReturn(Set.of(OTHER_TAB_ID, 103));
        when(mActorKeyedService.getActiveTasks())
                .thenReturn(Collections.singletonList(taskWithoutTabs));

        List<BackgroundSession> sessions =
                ActorTabStateHelper.detachActiveBackgroundSessions(
                        mTabModelSelector, 42, mOnTabDetaching);

        assertTrue(sessions.isEmpty());
        verify(mOnTabDetaching, never()).onResult(any());
        verify(mTabRemover, never()).removeTab(any(), anyBoolean());
    }

    @Test
    public void testDetachActiveBackgroundSessions_GlicPinnedTabOwnedByAnotherTask_KeepsOwner() {
        setupDetachmentMocks();
        ActorTask taskWithoutTabs = mockTask(500, Collections.emptySet());
        when(taskWithoutTabs.getGlicPinnedTabs()).thenReturn(Collections.singleton(TAB_ID));
        ActorTask owningTask = mockTask(600, Collections.singleton(TAB_ID));
        when(mActorKeyedService.getActiveTasks())
                .thenReturn(Arrays.asList(taskWithoutTabs, owningTask));

        List<BackgroundSession> sessions =
                ActorTabStateHelper.detachActiveBackgroundSessions(
                        mTabModelSelector, 42, mOnTabDetaching);

        assertEquals(1, sessions.size());
        assertEquals(Integer.valueOf(600), sessions.get(0).getTaskId());
        verify(mTabRemover, times(1)).removeTab(mTab, false);
    }

    @Test
    public void testDetachActiveBackgroundSessions_ExperimentalTaskWithoutTabs_NoTransition() {
        setupDetachmentMocks();
        ActorTask experimentalTask = mockTask(500, Collections.emptySet());
        when(experimentalTask.isExperimentalTriggering()).thenReturn(true);
        when(experimentalTask.getGlicPinnedTabs()).thenReturn(Collections.singleton(TAB_ID));
        when(mActorKeyedService.getActiveTasks())
                .thenReturn(Collections.singletonList(experimentalTask));

        List<BackgroundSession> sessions =
                ActorTabStateHelper.detachActiveBackgroundSessions(
                        mTabModelSelector, 42, mOnTabDetaching);

        assertTrue(sessions.isEmpty());
        verify(mOnTabDetaching, never()).onResult(any());
        verify(mTabRemover, never()).removeTab(any(), anyBoolean());
    }

    @Test
    public void testDetachActiveBackgroundSessions_HeadlessTaskWithoutTabs_NoTransition() {
        setupDetachmentMocks();
        ActorTask headlessTask = mockTask(500, Collections.emptySet());
        when(headlessTask.hasHeadlessSurface()).thenReturn(true);
        when(headlessTask.getGlicPinnedTabs()).thenReturn(Collections.singleton(TAB_ID));
        when(mActorKeyedService.getActiveTasks())
                .thenReturn(Collections.singletonList(headlessTask));

        List<BackgroundSession> sessions =
                ActorTabStateHelper.detachActiveBackgroundSessions(
                        mTabModelSelector, 42, mOnTabDetaching);

        assertTrue(sessions.isEmpty());
        verify(mOnTabDetaching, never()).onResult(any());
        verify(mTabRemover, never()).removeTab(any(), anyBoolean());
    }

    @Test
    public void testDetachActiveBackgroundSessions_PausedTaskWithoutTabs_NoTransition() {
        setupDetachmentMocks();
        ActorTask pausedTask = mockTask(500, Collections.emptySet());
        when(pausedTask.getState()).thenReturn(ActorTaskState.PAUSED_BY_USER);
        when(pausedTask.getGlicPinnedTabs()).thenReturn(Collections.singleton(TAB_ID));
        when(mActorKeyedService.getActiveTasks()).thenReturn(Collections.singletonList(pausedTask));

        List<BackgroundSession> sessions =
                ActorTabStateHelper.detachActiveBackgroundSessions(
                        mTabModelSelector, 42, mOnTabDetaching);

        assertTrue(sessions.isEmpty());
        verify(mOnTabDetaching, never()).onResult(any());
        verify(mTabRemover, never()).removeTab(any(), anyBoolean());
    }

    @Test
    public void testCreateAndInsertPlaceholder_CreatesDormantPlaceholder() {
        setupPlaceholderCreationMocks(false);

        TabState testTabState = new TabState();
        TabStateExtractor.setTabStateForTesting(TAB_ID, testTabState);

        ActorTabStateHelper.createAndInsertPlaceholder(mTab, mTabModel);

        verify(mTabCreator)
                .createFrozenTab(eq(testTabState), anyInt(), eq(1), eq(TabLaunchType.FROM_RESTORE));
        verify(mTabModel, never()).pinTab(anyInt(), anyBoolean());
    }

    @Test
    public void testCreateAndInsertPlaceholder_PinnedTab() {
        setupPlaceholderCreationMocks(true);
        when(mPlaceholderTab.getId()).thenReturn(101);

        TabState testTabState = new TabState();
        TabStateExtractor.setTabStateForTesting(TAB_ID, testTabState);

        ActorTabStateHelper.createAndInsertPlaceholder(mTab, mTabModel);

        verify(mTabCreator)
                .createFrozenTab(eq(testTabState), anyInt(), eq(1), eq(TabLaunchType.FROM_RESTORE));
        verify(mTabModel).pinTab(eq(101), eq(false));
        verify(mTabModel).moveTab(eq(101), eq(1));
    }

    @Test
    public void testCreateAndInsertPlaceholder_TabGroup() {
        setupPlaceholderCreationMocks(false);
        TabGroupId groupId = TabGroupId.generateNew();
        when(mTab.getTabGroupId()).thenReturn(groupId);
        when(mTabModel.getIndexOfTabInGroup(mTab)).thenReturn(0);

        TabState testTabState = new TabState();
        TabStateExtractor.setTabStateForTesting(TAB_ID, testTabState);

        ActorTabStateHelper.createAndInsertPlaceholder(mTab, mTabModel);

        verify(mTabCreator)
                .createFrozenTab(eq(testTabState), anyInt(), eq(1), eq(TabLaunchType.FROM_RESTORE));
        verify(mTabModel)
                .mergeListOfTabsToExistingGroup(
                        eq(Collections.singletonList(mPlaceholderTab)),
                        eq(groupId),
                        eq(1),
                        eq(TabGroupMergeNotificationType.DONT_NOTIFY));
    }

    @Test
    public void testCreateAndInsertPlaceholder_IndexPositioningWithMockTabModelSelector() {
        MockTabModelSelector selector =
                new MockTabModelSelector(
                        mProfile,
                        mProfile,
                        /* tabCount= */ 0,
                        /* incognitoTabCount= */ 0,
                        /* delegate= */ null);
        MockTabModel mockModel = (MockTabModel) selector.getModel(false);
        mockModel.setTabCreatorForTesting(mTabCreator);
        mockModel.setTabRemoverForTesting(mTabRemover);

        Tab tab0 = mock(Tab.class);
        when(tab0.getId()).thenReturn(200);
        when(tab0.getIsPinned()).thenReturn(false);

        Tab tab1 = mock(Tab.class);
        when(tab1.getId()).thenReturn(201);
        when(tab1.getIsPinned()).thenReturn(false);

        Tab tab2 = mock(Tab.class);
        when(tab2.getId()).thenReturn(202);
        when(tab2.getIsPinned()).thenReturn(false);

        mockModel.addTab(
                tab0, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);
        mockModel.addTab(
                tab1, 1, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);
        mockModel.addTab(
                tab2, 2, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);

        assertEquals(3, mockModel.getCount());
        assertEquals(0, mockModel.indexOf(tab0));
        assertEquals(1, mockModel.indexOf(tab1));
        assertEquals(2, mockModel.indexOf(tab2));

        TabState tab1State = new TabState();
        TabStateExtractor.setTabStateForTesting(201, tab1State);

        Tab placeholder = mock(Tab.class);
        when(placeholder.getId()).thenReturn(300);

        when(mTabCreator.createFrozenTab(
                        eq(tab1State), anyInt(), eq(2), eq(TabLaunchType.FROM_RESTORE)))
                .thenAnswer(
                        invocation -> {
                            int targetIndex = invocation.getArgument(2);
                            mockModel.addTab(
                                    placeholder,
                                    targetIndex,
                                    TabLaunchType.FROM_RESTORE,
                                    TabCreationState.FROZEN_ON_RESTORE);
                            return placeholder;
                        });

        Tab result = ActorTabStateHelper.createAndInsertPlaceholder(tab1, mockModel);

        assertEquals(placeholder, result);
        assertEquals(4, mockModel.getCount());
        assertEquals(tab0, mockModel.getTabAt(0));
        assertEquals(tab1, mockModel.getTabAt(1));
        assertEquals(placeholder, mockModel.getTabAt(2));
        assertEquals(tab2, mockModel.getTabAt(3));
        assertEquals(2, mockModel.indexOf(placeholder));
        assertEquals(3, mockModel.indexOf(tab2));
    }

    @Test
    public void testBackgroundSession_addTabData_storesOriginalIndex() {
        BackgroundSession session = new BackgroundSession(mTab, 500);
        assertEquals(
                TabModel.INVALID_TAB_INDEX, session.getTabDataList().get(0).getOriginalTabIndex());

        Tab otherTab = mock(Tab.class);
        session.addTabData(new BackgroundSession.BackgroundTabData(otherTab, 102, 3, 42));

        assertEquals(2, session.getTabDataList().size());
        assertEquals(otherTab, session.getTabDataList().get(1).getTab());
        assertEquals(Integer.valueOf(102), session.getTabDataList().get(1).getPlaceholderTabId());
        assertEquals(3, session.getTabDataList().get(1).getOriginalTabIndex());
        assertEquals(42, session.getTabDataList().get(1).getTabWindowId());
    }

    @Test
    public void testBackgroundSession_addTab_inheritsWindowId() {
        Tab tab2 = mock(Tab.class);
        BackgroundSession.BackgroundTabData tabData1 =
                new BackgroundSession.BackgroundTabData(mTab, 101, 0, 42);
        BackgroundSession session = new BackgroundSession(tabData1, 500);

        session.addTab(tab2);

        assertEquals(2, session.getTabDataList().size());
        assertEquals(42, session.getTabDataList().get(0).getTabWindowId());
        assertEquals(42, session.getTabDataList().get(1).getTabWindowId());
        assertNull(session.getTabDataList().get(1).getPlaceholderTabId());
    }

    @Test
    public void testSelectTabAndShow_nullSelector() {
        assertNull(ActorTabStateHelper.selectTabAndShow(null, mLayoutManager, TAB_ID));
    }

    @Test
    public void testSelectTabAndShow_tabNotFound() {
        when(mTabModelSelector.getTabById(TAB_ID)).thenReturn(null);
        assertNull(ActorTabStateHelper.selectTabAndShow(mTabModelSelector, mLayoutManager, TAB_ID));
    }

    @Test
    public void testSelectTabAndShow_tabFound() {
        when(mTabModelSelector.getTabById(TAB_ID)).thenReturn(mTab);
        when(mTab.isIncognito()).thenReturn(false);
        when(mTabModel.indexOf(mTab)).thenReturn(1);
        when(mLayoutManager.isLayoutVisible(LayoutType.HUB)).thenReturn(false);

        Tab selected =
                ActorTabStateHelper.selectTabAndShow(mTabModelSelector, mLayoutManager, TAB_ID);

        assertEquals(mTab, selected);
        verify(mTabModelSelector).selectModel(false);
        verify(mTabModel).setIndex(1, TabSelectionType.FROM_USER);
        verify(mLayoutManager, never()).showLayout(anyInt(), anyBoolean());
    }

    @Test
    public void testSelectTabAndShow_hubLayoutVisible_switchesToBrowsingAfterSelection() {
        when(mTabModelSelector.getTabById(TAB_ID)).thenReturn(mTab);
        when(mTab.isIncognito()).thenReturn(false);
        when(mTabModel.indexOf(mTab)).thenReturn(1);
        when(mLayoutManager.isLayoutVisible(LayoutType.HUB)).thenReturn(true);

        ActorTabStateHelper.selectTabAndShow(mTabModelSelector, mLayoutManager, TAB_ID);

        InOrder order = inOrder(mTabModelSelector, mTabModel, mLayoutManager);
        order.verify(mTabModelSelector).selectModel(false);
        order.verify(mTabModel).setIndex(1, TabSelectionType.FROM_USER);
        order.verify(mLayoutManager).showLayout(LayoutType.BROWSING, false);
    }

    @Test
    public void testSelectTabAndShow_hubLayoutPending_switchesToBrowsingAfterSelection() {
        when(mTabModelSelector.getTabById(TAB_ID)).thenReturn(mTab);
        when(mTab.isIncognito()).thenReturn(false);
        when(mTabModel.indexOf(mTab)).thenReturn(1);
        when(mLayoutManager.isLayoutVisible(LayoutType.HUB)).thenReturn(false);
        when(mLayoutManager.getNextLayoutType()).thenReturn(LayoutType.HUB);

        ActorTabStateHelper.selectTabAndShow(mTabModelSelector, mLayoutManager, TAB_ID);

        InOrder order = inOrder(mTabModelSelector, mTabModel, mLayoutManager);
        order.verify(mTabModelSelector).selectModel(false);
        order.verify(mTabModel).setIndex(1, TabSelectionType.FROM_USER);
        order.verify(mLayoutManager).showLayout(LayoutType.BROWSING, false);
    }

    @Test
    public void testShowBrowsingLayoutIfHubShowingOrPending_noHub_doesNotSwitchLayout() {
        when(mLayoutManager.isLayoutVisible(LayoutType.HUB)).thenReturn(false);
        when(mLayoutManager.getNextLayoutType()).thenReturn(LayoutType.BROWSING);

        ActorTabStateHelper.showBrowsingLayoutIfHubShowingOrPending(mLayoutManager);

        verify(mLayoutManager, never()).showLayout(anyInt(), anyBoolean());
    }

    @Test
    public void testListenAndSelectTabOnAdded_nullSelector() {
        ActorTabStateHelper.listenAndSelectTabOnAdded(
                null,
                mLayoutManager,
                TAB_ID,
                /* onTabSelected= */ null,
                /* routingSource= */ ActorForegroundServiceController.ActorRoutingSource
                        .NOTIFICATION);
        verify(mTabModel, never()).addObserver(any());
    }

    @Test
    public void
            testListenAndSelectTabOnAdded_alreadyInitialized_tabNotFound_attachesObserverAndCleansUp() {
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mTabModelSelector.getTabById(TAB_ID)).thenReturn(null);

        ActorTabStateHelper.listenAndSelectTabOnAdded(
                mTabModelSelector,
                mLayoutManager,
                TAB_ID,
                /* onTabSelected= */ null,
                /* routingSource= */ ActorForegroundServiceController.ActorRoutingSource
                        .NOTIFICATION);

        verify(mTabModel).addObserver(mTabModelObserverCaptor.capture());
        TabModelObserver tabModelObserver = mTabModelObserverCaptor.getValue();

        Shadows.shadowOf(Looper.getMainLooper()).idle();

        verify(mTabModel).removeObserver(tabModelObserver);
        verify(mTabModelSelector, never()).selectModel(anyBoolean());
    }

    @Test
    public void testListenAndSelectTabOnAdded_alreadyInitialized_tabExists_selectsImmediately() {
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mTab.getId()).thenReturn(TAB_ID);
        when(mTab.isIncognito()).thenReturn(false);
        when(mTabModelSelector.getTabById(TAB_ID)).thenReturn(mTab);
        when(mTabModel.indexOf(mTab)).thenReturn(0);

        ActorTabStateHelper.listenAndSelectTabOnAdded(
                mTabModelSelector,
                mLayoutManager,
                TAB_ID,
                /* onTabSelected= */ null,
                /* routingSource= */ ActorForegroundServiceController.ActorRoutingSource
                        .NOTIFICATION);

        verify(mTabModelSelector).selectModel(false);
        verify(mTabModel).setIndex(0, TabSelectionType.FROM_USER);
        verify(mTabModelSelector, never()).addObserver(any());
        verify(mTabModel, never()).addObserver(any());
    }

    @Test
    public void testListenAndSelectTabOnAdded_alreadyExists_selectsImmediately() {
        when(mTab.getId()).thenReturn(TAB_ID);
        when(mTab.isIncognito()).thenReturn(false);
        when(mTabModelSelector.getTabById(TAB_ID)).thenReturn(mTab);
        when(mTabModel.indexOf(mTab)).thenReturn(0);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(
                                ActorMetrics.ACTOR_BACKGROUND_ACTUATION_ON_TAB_ADDED_LATENCY)
                        .build();

        ActorTabStateHelper.listenAndSelectTabOnAdded(
                mTabModelSelector,
                mLayoutManager,
                TAB_ID,
                /* onTabSelected= */ null,
                /* routingSource= */ ActorForegroundServiceController.ActorRoutingSource
                        .NOTIFICATION);

        watcher.assertExpected();
        verify(mTabModelSelector).selectModel(false);
        verify(mTabModel).setIndex(0, TabSelectionType.FROM_USER);
        verify(mTabModelSelector, never()).addObserver(any());
        verify(mTabModel, never()).addObserver(any());
    }

    @Test
    public void testListenAndSelectTabOnAdded_didAddTab_matchingId() {
        when(mTab.getId()).thenReturn(TAB_ID);
        when(mTab.isIncognito()).thenReturn(false);
        when(mTabModelSelector.getTabById(TAB_ID)).thenReturn(null).thenReturn(mTab);
        when(mTabModel.indexOf(mTab)).thenReturn(0);

        ActorTabStateHelper.listenAndSelectTabOnAdded(
                mTabModelSelector,
                mLayoutManager,
                TAB_ID,
                /* onTabSelected= */ null,
                /* routingSource= */ ActorForegroundServiceController.ActorRoutingSource
                        .NOTIFICATION);

        verify(mTabModel).addObserver(mTabModelObserverCaptor.capture());
        TabModelObserver observer = mTabModelObserverCaptor.getValue();

        ShadowSystemClock.advanceBy(250, TimeUnit.MILLISECONDS);
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                ActorMetrics.ACTOR_BACKGROUND_ACTUATION_ON_TAB_ADDED_LATENCY, 250)
                        .expectIntRecord(
                                ActorMetrics.ACTOR_BACKGROUND_ACTUATION_ON_TAB_ADDED_LATENCY_COLD,
                                250)
                        .expectNoRecords(
                                ActorMetrics.ACTOR_BACKGROUND_ACTUATION_ON_TAB_ADDED_LATENCY_WARM)
                        .build();

        observer.didAddTab(
                mTab,
                TabLaunchType.FROM_RESTORE,
                TabCreationState.LIVE_IN_BACKGROUND,
                /* markedForSelection= */ false);

        watcher.assertExpected();
        verify(mTabModelSelector).selectModel(false);
        verify(mTabModel).setIndex(0, TabSelectionType.FROM_USER);
        verify(mTabModel).removeObserver(observer);
    }

    @Test
    public void testListenAndSelectTabOnAdded_alreadyInitialized_didAddTab_recordsWarmStart() {
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mTab.getId()).thenReturn(TAB_ID);
        when(mTab.isIncognito()).thenReturn(false);
        when(mTabModelSelector.getTabById(TAB_ID)).thenReturn(null);
        when(mTabModel.indexOf(mTab)).thenReturn(0);

        ActorTabStateHelper.listenAndSelectTabOnAdded(
                mTabModelSelector,
                mLayoutManager,
                TAB_ID,
                /* onTabSelected= */ null,
                /* routingSource= */ ActorForegroundServiceController.ActorRoutingSource
                        .NOTIFICATION);

        verify(mTabModel).addObserver(mTabModelObserverCaptor.capture());
        TabModelObserver observer = mTabModelObserverCaptor.getValue();

        ShadowSystemClock.advanceBy(140, TimeUnit.MILLISECONDS);
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                ActorMetrics.ACTOR_BACKGROUND_ACTUATION_ON_TAB_ADDED_LATENCY, 140)
                        .expectIntRecord(
                                ActorMetrics.ACTOR_BACKGROUND_ACTUATION_ON_TAB_ADDED_LATENCY_WARM,
                                140)
                        .expectNoRecords(
                                ActorMetrics.ACTOR_BACKGROUND_ACTUATION_ON_TAB_ADDED_LATENCY_COLD)
                        .build();

        when(mTabModelSelector.getTabById(TAB_ID)).thenReturn(mTab);
        observer.didAddTab(
                mTab,
                TabLaunchType.FROM_RESTORE,
                TabCreationState.LIVE_IN_BACKGROUND,
                /* markedForSelection= */ false);

        watcher.assertExpected();
        verify(mTabModelSelector).selectModel(false);
        verify(mTabModel).setIndex(0, TabSelectionType.FROM_USER);
        verify(mTabModel).removeObserver(observer);
    }

    @Test
    public void testListenAndSelectTabOnAdded_didAddTab_nonMatchingId_doesNotSelect() {
        Tab otherTab = mock(Tab.class);
        when(otherTab.getId()).thenReturn(999);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(
                                ActorMetrics.ACTOR_BACKGROUND_ACTUATION_ON_TAB_ADDED_LATENCY)
                        .expectNoRecords(
                                ActorMetrics.ACTOR_BACKGROUND_ACTUATION_ON_TAB_ADDED_LATENCY_COLD)
                        .expectNoRecords(
                                ActorMetrics.ACTOR_BACKGROUND_ACTUATION_ON_TAB_ADDED_LATENCY_WARM)
                        .build();

        ActorTabStateHelper.listenAndSelectTabOnAdded(
                mTabModelSelector,
                mLayoutManager,
                TAB_ID,
                /* onTabSelected= */ null,
                /* routingSource= */ ActorForegroundServiceController.ActorRoutingSource
                        .NOTIFICATION);

        verify(mTabModel).addObserver(mTabModelObserverCaptor.capture());
        TabModelObserver observer = mTabModelObserverCaptor.getValue();

        observer.didAddTab(
                otherTab,
                TabLaunchType.FROM_RESTORE,
                TabCreationState.LIVE_IN_BACKGROUND,
                /* markedForSelection= */ false);

        watcher.assertExpected();
        verify(mTabModelSelector, never()).selectModel(anyBoolean());
        verify(mTabModel, never()).setIndex(anyInt(), anyInt());
        verify(mTabModel, never()).removeObserver(any());
    }

    @Test
    public void testListenAndSelectTabOnAdded_tabStateInitialized_destroysObserver() {
        ArgumentCaptor<TabModelSelectorObserver> selectorObserverCaptor =
                ArgumentCaptor.forClass(TabModelSelectorObserver.class);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(
                                ActorMetrics.ACTOR_BACKGROUND_ACTUATION_ON_TAB_ADDED_LATENCY)
                        .expectNoRecords(
                                ActorMetrics.ACTOR_BACKGROUND_ACTUATION_ON_TAB_ADDED_LATENCY_COLD)
                        .expectNoRecords(
                                ActorMetrics.ACTOR_BACKGROUND_ACTUATION_ON_TAB_ADDED_LATENCY_WARM)
                        .build();

        ActorTabStateHelper.listenAndSelectTabOnAdded(
                mTabModelSelector,
                mLayoutManager,
                TAB_ID,
                /* onTabSelected= */ null,
                /* routingSource= */ ActorForegroundServiceController.ActorRoutingSource
                        .NOTIFICATION);

        verify(mTabModel).addObserver(mTabModelObserverCaptor.capture());
        TabModelObserver tabModelObserver = mTabModelObserverCaptor.getValue();

        verify(mTabModelSelector).addObserver(selectorObserverCaptor.capture());
        TabModelSelectorObserver selectorObserver = selectorObserverCaptor.getValue();

        selectorObserver.onTabStateInitialized();
        Shadows.shadowOf(Looper.getMainLooper()).idle();

        watcher.assertExpected();
        verify(mTabModel).removeObserver(tabModelObserver);
        verify(mTabModelSelector, never()).selectModel(anyBoolean());
    }

    @Test
    public void testListenAndSelectTabOnAdded_invalidTabId_returnsNullImmediately() {
        ActorTabStateHelper.listenAndSelectTabOnAdded(
                mTabModelSelector,
                mLayoutManager,
                Tab.INVALID_TAB_ID,
                mOnTabSelected,
                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION);

        verify(mOnTabSelected).onResult(null);
        verify(mTabModelSelector, never()).getModel(anyBoolean());
        verify(mTabModelSelector, never()).addObserver(any());
    }

    @Test
    public void testListenAndSelectTabOnAdded_withCallback_alreadyExists_invokesCallback() {
        when(mTab.getId()).thenReturn(TAB_ID);
        when(mTab.isIncognito()).thenReturn(false);
        when(mTabModelSelector.getTabById(TAB_ID)).thenReturn(mTab);
        when(mTabModel.indexOf(mTab)).thenReturn(0);

        ActorTabStateHelper.listenAndSelectTabOnAdded(
                mTabModelSelector,
                mLayoutManager,
                TAB_ID,
                mOnTabSelected,
                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION);

        verify(mOnTabSelected).onResult(mTab);
        verify(mTabModelSelector).selectModel(false);
        verify(mTabModel).setIndex(0, TabSelectionType.FROM_USER);
    }

    @Test
    public void testListenAndSelectTabOnAdded_withCallback_didAddTab_invokesCallback() {
        when(mTab.getId()).thenReturn(TAB_ID);
        when(mTab.isIncognito()).thenReturn(false);
        when(mTabModelSelector.getTabById(TAB_ID)).thenReturn(null).thenReturn(mTab);
        when(mTabModel.indexOf(mTab)).thenReturn(0);

        ArgumentCaptor<TabModelSelectorObserver> selectorObserverCaptor =
                ArgumentCaptor.forClass(TabModelSelectorObserver.class);

        ActorTabStateHelper.listenAndSelectTabOnAdded(
                mTabModelSelector,
                mLayoutManager,
                TAB_ID,
                mOnTabSelected,
                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION);

        verify(mTabModel).addObserver(mTabModelObserverCaptor.capture());
        TabModelObserver observer = mTabModelObserverCaptor.getValue();

        verify(mTabModelSelector).addObserver(selectorObserverCaptor.capture());
        TabModelSelectorObserver selectorObserver = selectorObserverCaptor.getValue();

        ShadowSystemClock.advanceBy(180, TimeUnit.MILLISECONDS);
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                ActorMetrics.ACTOR_BACKGROUND_ACTUATION_ON_TAB_ADDED_LATENCY, 180)
                        .expectIntRecord(
                                ActorMetrics.ACTOR_BACKGROUND_ACTUATION_ON_TAB_ADDED_LATENCY_COLD,
                                180)
                        .expectNoRecords(
                                ActorMetrics.ACTOR_BACKGROUND_ACTUATION_ON_TAB_ADDED_LATENCY_WARM)
                        .build();

        observer.didAddTab(
                mTab,
                TabLaunchType.FROM_RESTORE,
                TabCreationState.LIVE_IN_BACKGROUND,
                /* markedForSelection= */ false);

        selectorObserver.onTabStateInitialized();
        Shadows.shadowOf(Looper.getMainLooper()).idle();

        watcher.assertExpected();
        verify(mOnTabSelected, times(1)).onResult(mTab);
        verify(mTabModelSelector).selectModel(false);
        verify(mTabModel).setIndex(0, TabSelectionType.FROM_USER);
        verify(mTabModel).removeObserver(observer);
    }

    @Test
    public void
            testListenAndSelectTabOnAdded_withCallback_restoredOnTabStateInitialized_invokesCallback() {
        when(mTab.getId()).thenReturn(TAB_ID);
        when(mTab.isIncognito()).thenReturn(false);
        when(mTabModelSelector.getTabById(TAB_ID)).thenReturn(null).thenReturn(mTab);
        when(mTabModel.indexOf(mTab)).thenReturn(0);

        ArgumentCaptor<TabModelSelectorObserver> selectorObserverCaptor =
                ArgumentCaptor.forClass(TabModelSelectorObserver.class);

        ActorTabStateHelper.listenAndSelectTabOnAdded(
                mTabModelSelector,
                mLayoutManager,
                TAB_ID,
                mOnTabSelected,
                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION);

        verify(mTabModelSelector).addObserver(selectorObserverCaptor.capture());
        TabModelSelectorObserver selectorObserver = selectorObserverCaptor.getValue();

        ShadowSystemClock.advanceBy(420, TimeUnit.MILLISECONDS);
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                ActorMetrics.ACTOR_BACKGROUND_ACTUATION_ON_TAB_ADDED_LATENCY, 420)
                        .expectIntRecord(
                                ActorMetrics.ACTOR_BACKGROUND_ACTUATION_ON_TAB_ADDED_LATENCY_COLD,
                                420)
                        .expectNoRecords(
                                ActorMetrics.ACTOR_BACKGROUND_ACTUATION_ON_TAB_ADDED_LATENCY_WARM)
                        .build();

        selectorObserver.onTabStateInitialized();
        Shadows.shadowOf(Looper.getMainLooper()).idle();

        watcher.assertExpected();
        verify(mOnTabSelected, times(1)).onResult(mTab);
        verify(mTabModelSelector).selectModel(false);
        verify(mTabModel).setIndex(0, TabSelectionType.FROM_USER);
    }

    @Test
    public void testListenAndSelectTabOnAdded_withCallback_nullSelector_invokesWithNull() {
        ActorTabStateHelper.listenAndSelectTabOnAdded(
                null,
                mLayoutManager,
                TAB_ID,
                mOnTabSelected,
                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION);

        verify(mOnTabSelected).onResult(null);
    }

    @Test
    public void testListenAndSelectTabOnAdded_withCallback_notFound_invokesWithNull() {
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mTabModelSelector.getTabById(TAB_ID)).thenReturn(null);

        ActorTabStateHelper.listenAndSelectTabOnAdded(
                mTabModelSelector,
                mLayoutManager,
                TAB_ID,
                mOnTabSelected,
                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION);

        Shadows.shadowOf(Looper.getMainLooper()).idle();

        verify(mOnTabSelected).onResult(null);
    }

    @Test
    public void testPersistTabsForCompletedTask() {
        Tab tab1 = mock(Tab.class);
        when(tab1.getId()).thenReturn(101);
        when(tab1.isDestroyed()).thenReturn(false);
        when(tab1.getUrl()).thenReturn(GURL.emptyGURL());
        UserDataHost host1 = new UserDataHost();
        when(tab1.getUserDataHost()).thenReturn(host1);
        TabStateAttributesRegistry.createAttributesForTab(
                tab1, TabStateAttributes.StoreKey.class, TabCreationState.LIVE_IN_BACKGROUND);

        Tab tab2 = mock(Tab.class);
        when(tab2.getId()).thenReturn(102);
        when(tab2.isDestroyed()).thenReturn(false);
        when(tab2.getUrl()).thenReturn(GURL.emptyGURL());
        UserDataHost host2 = new UserDataHost();
        when(tab2.getUserDataHost()).thenReturn(host2);
        TabStateAttributesRegistry.createAttributesForTab(
                tab2, TabStateAttributes.StoreKey.class, TabCreationState.LIVE_IN_BACKGROUND);

        BackgroundSession session = new BackgroundSession(tab1, 500);
        session.addTab(tab2);

        List<BackgroundSession> sessions = Collections.singletonList(session);

        // Before completion, attributes are UNTIDY
        TabStateAttributes attr1 =
                TabStateAttributesRegistry.getAttributesFor(
                        tab1, TabStateAttributes.StoreKey.class);
        TabStateAttributes attr2 =
                TabStateAttributesRegistry.getAttributesFor(
                        tab2, TabStateAttributes.StoreKey.class);
        assertEquals(DirtinessState.UNTIDY, attr1.getDirtinessState());
        assertEquals(DirtinessState.UNTIDY, attr2.getDirtinessState());

        // Calling persistTabsForCompletedTask transitions both to DIRTY
        ActorTabStateHelper.persistTabsForCompletedTask(sessions, 500);

        assertEquals(DirtinessState.DIRTY, attr1.getDirtinessState());
        assertEquals(DirtinessState.DIRTY, attr2.getDirtinessState());

        // Calling with unknown taskId is a no-op
        ActorTabStateHelper.persistTabsForCompletedTask(sessions, 999);
    }

    @Test
    public void testMaybeInvokeGlic_validConversationId_invokesGlic() {
        GlicKeyedServiceFactory.setForTesting(mGlicKeyedService);
        when(mProfileProvider.getOriginalProfile()).thenReturn(mProfile);
        when(mTab.isIncognito()).thenReturn(false);
        when(mTab.isDestroyed()).thenReturn(false);

        OneshotSupplierImpl<ProfileProvider> supplier = new OneshotSupplierImpl<>();
        supplier.set(mProfileProvider);

        GlicKeyedService.maybeInvokeGlic(
                mActivity, mTabModelSelector, supplier, mTab, "test_glic_conv_id");

        verify(mGlicKeyedService)
                .invokeWithConversation(
                        mTab,
                        "test_glic_conv_id",
                        GlicKeyedService.GlicInvocationSource.TOOLBAR_BUTTON);
    }

    @Test
    public void testMaybeInvokeGlic_emptyGlicConversationId_noOp() {
        GlicKeyedServiceFactory.setForTesting(mGlicKeyedService);
        OneshotSupplierImpl<ProfileProvider> supplier = new OneshotSupplierImpl<>();
        supplier.set(mProfileProvider);

        GlicKeyedService.maybeInvokeGlic(mActivity, mTabModelSelector, supplier, mTab, null);
        GlicKeyedService.maybeInvokeGlic(mActivity, mTabModelSelector, supplier, mTab, "");

        verify(mGlicKeyedService, never()).invokeWithConversation(any(), any(), anyInt());
    }

    @Test
    public void testMaybeInvokeGlic_incognitoTab_switchesModel() {
        GlicKeyedServiceFactory.setForTesting(mGlicKeyedService);
        when(mProfileProvider.getOriginalProfile()).thenReturn(mProfile);
        when(mTab.isIncognito()).thenReturn(true);
        Tab regularTab = mock(Tab.class);
        when(regularTab.isIncognito()).thenReturn(false);
        when(regularTab.isDestroyed()).thenReturn(false);
        when(mTabModelSelector.getCurrentTab()).thenReturn(regularTab);

        OneshotSupplierImpl<ProfileProvider> supplier = new OneshotSupplierImpl<>();
        supplier.set(mProfileProvider);

        GlicKeyedService.maybeInvokeGlic(
                mActivity, mTabModelSelector, supplier, mTab, "test_glic_conv_id");

        verify(mTabModelSelector).selectModel(false);
        verify(mGlicKeyedService)
                .invokeWithConversation(
                        regularTab,
                        "test_glic_conv_id",
                        GlicKeyedService.GlicInvocationSource.TOOLBAR_BUTTON);
    }

    @Test
    public void testMaybeInvokeGlic_activityFinishing_noOp() {
        GlicKeyedServiceFactory.setForTesting(mGlicKeyedService);
        when(mProfileProvider.getOriginalProfile()).thenReturn(mProfile);
        when(mTab.isIncognito()).thenReturn(false);
        when(mTab.isDestroyed()).thenReturn(false);
        mActivity.finish();

        OneshotSupplierImpl<ProfileProvider> supplier = new OneshotSupplierImpl<>();
        supplier.set(mProfileProvider);

        GlicKeyedService.maybeInvokeGlic(
                mActivity, mTabModelSelector, supplier, mTab, "test_glic_conv_id");

        verify(mGlicKeyedService, never()).invokeWithConversation(any(), any(), anyInt());
    }

    @Test
    public void testMaybeInvokeGlic_tabDestroyed_noOp() {
        GlicKeyedServiceFactory.setForTesting(mGlicKeyedService);
        when(mProfileProvider.getOriginalProfile()).thenReturn(mProfile);
        when(mTab.isIncognito()).thenReturn(false);
        when(mTab.isDestroyed()).thenReturn(true);

        OneshotSupplierImpl<ProfileProvider> supplier = new OneshotSupplierImpl<>();
        supplier.set(mProfileProvider);

        GlicKeyedService.maybeInvokeGlic(
                mActivity, mTabModelSelector, supplier, mTab, "test_glic_conv_id");

        verify(mGlicKeyedService, never()).invokeWithConversation(any(), any(), anyInt());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.GLIC_BACKGROUND_ACTUATION + ":require_notifications/false",
        ChromeFeatureList.GLIC_BACKGROUND_ACTUATION_TAB_GROUP_SYNC
    })
    public void testSetTabGroupSyncPaused() {
        TabGroupSyncService syncService = mock(TabGroupSyncService.class);

        ActorTabStateHelper.setTabGroupSyncPaused(syncService, true);
        verify(syncService).setLocalObservationMode(false);

        ActorTabStateHelper.setTabGroupSyncPaused(syncService, false);
        verify(syncService).setLocalObservationMode(true);

        // Null syncService should be safely handled as a no-op
        ActorTabStateHelper.setTabGroupSyncPaused(null, true);
        ActorTabStateHelper.setTabGroupSyncPaused(null, false);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION_TAB_GROUP_SYNC)
    public void testTabGroupSync_flagDisabled_doesNotInteractWithSync() {
        TabGroupSyncService syncService = mock(TabGroupSyncService.class);
        assertNull(ActorTabStateHelper.getTabGroupSyncService(mTabModel));

        ActorTabStateHelper.setTabGroupSyncPaused(syncService, true);
        verify(syncService, never()).setLocalObservationMode(anyBoolean());

        ActorTabStateHelper.updateTabGroupSyncMapping(syncService, mTabModel, mTab, 202);
        verify(syncService, never()).updateLocalTabId(any(), any(), anyInt());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.GLIC_BACKGROUND_ACTUATION + ":require_notifications/false",
        ChromeFeatureList.GLIC_BACKGROUND_ACTUATION_TAB_GROUP_SYNC
    })
    public void testUpdateTabGroupSyncMapping() {
        TabGroupSyncService syncService = mock(TabGroupSyncService.class);
        TabGroupId tabGroupId = TabGroupId.generateNew();
        when(mTab.getTabGroupId()).thenReturn(tabGroupId);
        when(mTab.getId()).thenReturn(TAB_ID);
        when(mTabModel.containsTabGroup(tabGroupId)).thenReturn(true);

        LocalTabGroupId localTabGroupId = new LocalTabGroupId(tabGroupId);
        SavedTabGroup savedGroup = new SavedTabGroup();
        savedGroup.localId = localTabGroupId;

        SavedTabGroupTab savedTab = new SavedTabGroupTab();
        savedTab.localId = TAB_ID;
        savedTab.syncId = "test_sync_id_123";
        savedGroup.savedTabs.add(savedTab);

        when(syncService.getGroup(localTabGroupId)).thenReturn(savedGroup);

        ActorTabStateHelper.updateTabGroupSyncMapping(syncService, mTabModel, mTab, 202);

        verify(syncService).updateLocalTabId(localTabGroupId, "test_sync_id_123", 202);
    }

    @Test
    public void testRestoreSessionTabToForeground_tabAlreadyPresentInModel_skipsAddTab() {
        WindowAndroid window = mock(WindowAndroid.class);
        TabDelegateFactory delegateFactory = mock(TabDelegateFactory.class);

        when(mTab.getId()).thenReturn(TAB_ID);
        Tab existingTabInModel = mock(Tab.class);
        when(existingTabInModel.getId()).thenReturn(TAB_ID);
        when(mTabModel.getTabById(TAB_ID)).thenReturn(existingTabInModel);

        ActorTabStateHelper.restoreSessionTabToForeground(
                mTab, 999, 0, mTabModel, window, delegateFactory);

        verify(mTabModel, never()).addTab(any(), anyInt(), anyInt(), anyInt());
        verify(mTabRemover, never()).removeTab(any(), anyBoolean());
    }

    @Test
    public void testSelectTabAndShow_closingOrDestroyedTab_returnsNull() {
        when(mTabModelSelector.getTabById(TAB_ID)).thenReturn(mTab);
        when(mTab.isClosing()).thenReturn(true);
        assertNull(ActorTabStateHelper.selectTabAndShow(mTabModelSelector, mLayoutManager, TAB_ID));

        when(mTab.isClosing()).thenReturn(false);
        when(mTab.isDestroyed()).thenReturn(true);
        assertNull(ActorTabStateHelper.selectTabAndShow(mTabModelSelector, mLayoutManager, TAB_ID));
    }

    @Test
    public void testListenAndSelectTabOnAdded_recordsInvalidId() {
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ActorMetrics.ACTOR_NOTIFICATION_FETCH_TAB_ID_STATUS,
                        ActorFetchTabIdStatus.INVALID_ID);

        ActorTabStateHelper.listenAndSelectTabOnAdded(
                mTabModelSelector,
                mLayoutManager,
                Tab.INVALID_TAB_ID,
                mOnTabSelected,
                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION);

        watcher.assertExpected();
        verify(mOnTabSelected).onResult(null);
    }

    @Test
    public void testListenAndSelectTabOnAdded_recordsTabNotFound_nullSelector() {
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ActorMetrics.ACTOR_NOTIFICATION_FETCH_TAB_ID_STATUS,
                        ActorFetchTabIdStatus.TAB_NOT_FOUND);

        ActorTabStateHelper.listenAndSelectTabOnAdded(
                null,
                mLayoutManager,
                TAB_ID,
                mOnTabSelected,
                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION);

        watcher.assertExpected();
        verify(mOnTabSelected).onResult(null);
    }

    @Test
    public void testListenAndSelectTabOnAdded_recordsTabNotFound_alreadyInitialized() {
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mTabModelSelector.getTabById(TAB_ID)).thenReturn(null);

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ActorMetrics.ACTOR_NOTIFICATION_FETCH_TAB_ID_STATUS,
                        ActorFetchTabIdStatus.TAB_NOT_FOUND);

        ActorTabStateHelper.listenAndSelectTabOnAdded(
                mTabModelSelector,
                mLayoutManager,
                TAB_ID,
                mOnTabSelected,
                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION);
        Shadows.shadowOf(Looper.getMainLooper()).idle();

        watcher.assertExpected();
        verify(mOnTabSelected).onResult(null);
    }

    @Test
    public void testListenAndSelectTabOnAdded_recordsTabClosed_existingTabClosing() {
        when(mTab.getId()).thenReturn(TAB_ID);
        when(mTab.isClosing()).thenReturn(true);
        when(mTabModelSelector.getTabById(TAB_ID)).thenReturn(mTab);

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ActorMetrics.ACTOR_NOTIFICATION_FETCH_TAB_ID_STATUS,
                        ActorFetchTabIdStatus.TAB_CLOSED);

        ActorTabStateHelper.listenAndSelectTabOnAdded(
                mTabModelSelector,
                mLayoutManager,
                TAB_ID,
                mOnTabSelected,
                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION);

        watcher.assertExpected();
        verify(mOnTabSelected).onResult(null);
        verify(mTabModelSelector, never()).selectModel(anyBoolean());
    }

    @Test
    public void testListenAndSelectTabOnAdded_recordsTabClosed_didAddClosingTab() {
        when(mTab.getId()).thenReturn(TAB_ID);
        when(mTab.isDestroyed()).thenReturn(true);
        when(mTabModelSelector.getTabById(TAB_ID)).thenReturn(null);

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ActorMetrics.ACTOR_NOTIFICATION_FETCH_TAB_ID_STATUS,
                        ActorFetchTabIdStatus.TAB_CLOSED);

        ActorTabStateHelper.listenAndSelectTabOnAdded(
                mTabModelSelector,
                mLayoutManager,
                TAB_ID,
                mOnTabSelected,
                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION);

        verify(mTabModel).addObserver(mTabModelObserverCaptor.capture());
        TabModelObserver observer = mTabModelObserverCaptor.getValue();

        observer.didAddTab(
                mTab,
                TabLaunchType.FROM_RESTORE,
                TabCreationState.LIVE_IN_BACKGROUND,
                /* markedForSelection= */ false);

        watcher.assertExpected();
        verify(mOnTabSelected).onResult(null);
        verify(mTabModel).removeObserver(observer);
    }

    @Test
    public void testListenAndSelectTabOnAdded_recordsSuccess_didAddTab() {
        when(mTab.getId()).thenReturn(TAB_ID);
        when(mTab.isIncognito()).thenReturn(false);
        when(mTabModelSelector.getTabById(TAB_ID)).thenReturn(null).thenReturn(mTab);
        when(mTabModel.indexOf(mTab)).thenReturn(0);

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ActorMetrics.ACTOR_NOTIFICATION_FETCH_TAB_ID_STATUS,
                        ActorFetchTabIdStatus.SUCCESS);

        ActorTabStateHelper.listenAndSelectTabOnAdded(
                mTabModelSelector,
                mLayoutManager,
                TAB_ID,
                mOnTabSelected,
                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION);

        verify(mTabModel).addObserver(mTabModelObserverCaptor.capture());
        TabModelObserver observer = mTabModelObserverCaptor.getValue();

        observer.didAddTab(
                mTab,
                TabLaunchType.FROM_RESTORE,
                TabCreationState.LIVE_IN_BACKGROUND,
                /* markedForSelection= */ false);

        watcher.assertExpected();
        verify(mOnTabSelected).onResult(mTab);
    }

    @Test
    public void testListenAndSelectTabOnAdded_recordsTimeout_whenTabStateInitializedWithoutTab() {
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(false);
        when(mTabModelSelector.getTabById(TAB_ID)).thenReturn(null);

        ArgumentCaptor<TabModelSelectorObserver> selectorObserverCaptor =
                ArgumentCaptor.forClass(TabModelSelectorObserver.class);

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ActorMetrics.ACTOR_NOTIFICATION_FETCH_TAB_ID_STATUS,
                        ActorFetchTabIdStatus.TIMEOUT);

        ActorTabStateHelper.listenAndSelectTabOnAdded(
                mTabModelSelector,
                mLayoutManager,
                TAB_ID,
                mOnTabSelected,
                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION);

        verify(mTabModelSelector).addObserver(selectorObserverCaptor.capture());
        TabModelSelectorObserver selectorObserver = selectorObserverCaptor.getValue();

        selectorObserver.onTabStateInitialized();
        Shadows.shadowOf(Looper.getMainLooper()).idle();

        watcher.assertExpected();
        verify(mOnTabSelected).onResult(null);
    }

    @Test
    public void testListenAndSelectTabOnAdded_externalTrigger_skipsNotificationFetchStatus() {
        when(mTabModelSelector.getTabById(TAB_ID)).thenReturn(mTab);
        when(mTabModelSelector.getModelForTabId(TAB_ID)).thenReturn(mTabModel);
        when(mTabModel.indexOf(mTab)).thenReturn(0);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(ActorMetrics.ACTOR_NOTIFICATION_FETCH_TAB_ID_STATUS)
                        .build();

        ActorTabStateHelper.listenAndSelectTabOnAdded(
                mTabModelSelector,
                mLayoutManager,
                TAB_ID,
                mOnTabSelected,
                ActorForegroundServiceController.ActorRoutingSource.EXTERNAL_TRIGGER);

        watcher.assertExpected();
        verify(mOnTabSelected).onResult(mTab);
    }

    @Test
    public void testListenAndSelectTabOnAdded_externalTrigger_invalidTabId_skipsFetchStatus() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(ActorMetrics.ACTOR_NOTIFICATION_FETCH_TAB_ID_STATUS)
                        .build();

        ActorTabStateHelper.listenAndSelectTabOnAdded(
                mTabModelSelector,
                mLayoutManager,
                Tab.INVALID_TAB_ID,
                mOnTabSelected,
                ActorForegroundServiceController.ActorRoutingSource.EXTERNAL_TRIGGER);

        watcher.assertExpected();
        verify(mOnTabSelected).onResult(null);
    }

    @Test
    public void testListenAndSelectTabOnAdded_externalTrigger_didAddTab_skipsFetchStatus() {
        when(mTab.getId()).thenReturn(TAB_ID);
        when(mTab.isIncognito()).thenReturn(false);
        when(mTabModelSelector.getTabById(TAB_ID)).thenReturn(null).thenReturn(mTab);
        when(mTabModel.indexOf(mTab)).thenReturn(0);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(ActorMetrics.ACTOR_NOTIFICATION_FETCH_TAB_ID_STATUS)
                        .build();

        ActorTabStateHelper.listenAndSelectTabOnAdded(
                mTabModelSelector,
                mLayoutManager,
                TAB_ID,
                mOnTabSelected,
                ActorForegroundServiceController.ActorRoutingSource.EXTERNAL_TRIGGER);

        verify(mTabModel).addObserver(mTabModelObserverCaptor.capture());
        TabModelObserver observer = mTabModelObserverCaptor.getValue();
        observer.didAddTab(
                mTab,
                TabLaunchType.FROM_RESTORE,
                TabCreationState.LIVE_IN_BACKGROUND,
                /* markedForSelection= */ false);

        watcher.assertExpected();
        verify(mOnTabSelected).onResult(mTab);
    }

    @Test
    public void testAcquireOffscreenHold_idempotentWhileActive() {
        OffscreenRenderingManager mockManager = mock(OffscreenRenderingManager.class);
        OffscreenRenderingManager.setInstanceForTesting(mockManager);
        UserDataHost userDataHost = new UserDataHost();
        WebContents webContents = mock(WebContents.class);
        OffscreenRenderingManager.Hold hold = mock(OffscreenRenderingManager.Hold.class);
        when(hold.isActive()).thenReturn(true);
        when(mTab.getUserDataHost()).thenReturn(userDataHost);
        when(mTab.getWebContents()).thenReturn(webContents);
        when(mockManager.acquire(webContents, 800, 600, OffscreenRenderingCaller.ACTOR_BACKGROUND))
                .thenReturn(hold);

        ActorTabStateHelper.acquireOffscreenHold(mTab, 800, 600);
        ActorTabStateHelper.acquireOffscreenHold(mTab, 800, 600);

        verify(mockManager, times(1))
                .acquire(webContents, 800, 600, OffscreenRenderingCaller.ACTOR_BACKGROUND);
        verify(hold, never()).close();

        ActorTabStateHelper.releaseOffscreenHold(mTab);
        verify(hold, times(1)).close();
    }

    @Test
    public void testAcquireOffscreenHold_replacesInactiveHold() {
        OffscreenRenderingManager mockManager = mock(OffscreenRenderingManager.class);
        OffscreenRenderingManager.setInstanceForTesting(mockManager);
        UserDataHost userDataHost = new UserDataHost();
        WebContents webContents = mock(WebContents.class);
        OffscreenRenderingManager.Hold firstHold = mock(OffscreenRenderingManager.Hold.class);
        OffscreenRenderingManager.Hold secondHold = mock(OffscreenRenderingManager.Hold.class);
        when(firstHold.isActive()).thenReturn(false);
        when(secondHold.isActive()).thenReturn(true);
        when(mTab.getUserDataHost()).thenReturn(userDataHost);
        when(mTab.getWebContents()).thenReturn(webContents);
        when(mockManager.acquire(webContents, 800, 600, OffscreenRenderingCaller.ACTOR_BACKGROUND))
                .thenReturn(firstHold)
                .thenReturn(secondHold);

        ActorTabStateHelper.acquireOffscreenHold(mTab, 800, 600);
        ActorTabStateHelper.acquireOffscreenHold(mTab, 800, 600);

        verify(mockManager, times(2))
                .acquire(webContents, 800, 600, OffscreenRenderingCaller.ACTOR_BACKGROUND);
        verify(firstHold, times(1)).close();
        verify(secondHold, never()).close();

        ActorTabStateHelper.releaseOffscreenHold(mTab);
        verify(secondHold, times(1)).close();
    }

    @Test
    public void testAcquireOffscreenHold_userDataHostDestroyClosesHold() {
        OffscreenRenderingManager mockManager = mock(OffscreenRenderingManager.class);
        OffscreenRenderingManager.setInstanceForTesting(mockManager);
        UserDataHost userDataHost = new UserDataHost();
        WebContents webContents = mock(WebContents.class);
        OffscreenRenderingManager.Hold hold = mock(OffscreenRenderingManager.Hold.class);
        when(mTab.getUserDataHost()).thenReturn(userDataHost);
        when(mTab.getWebContents()).thenReturn(webContents);
        when(mockManager.acquire(webContents, 800, 600, OffscreenRenderingCaller.ACTOR_BACKGROUND))
                .thenReturn(hold);

        ActorTabStateHelper.acquireOffscreenHold(mTab, 800, 600);
        userDataHost.destroy();

        verify(hold, times(1)).close();
    }

    @Test
    public void testStopOffscreenAndAttachToWindow_releasesBackgroundAndPipHoldsBeforeAttachment() {
        OffscreenRenderingManager mockManager = mock(OffscreenRenderingManager.class);
        OffscreenRenderingManager.setInstanceForTesting(mockManager);
        UserDataHost userDataHost = new UserDataHost();
        WebContents webContents = mock(WebContents.class);
        OffscreenRenderingManager.Hold bgHold = mock(OffscreenRenderingManager.Hold.class);
        OffscreenRenderingManager.Hold pipHold = mock(OffscreenRenderingManager.Hold.class);
        WindowAndroid window = mock(WindowAndroid.class);
        TabDelegateFactory tabDelegateFactory = mock(TabDelegateFactory.class);
        when(mTab.getUserDataHost()).thenReturn(userDataHost);
        when(mTab.getWebContents()).thenReturn(webContents);
        when(mockManager.acquire(webContents, 800, 600, OffscreenRenderingCaller.ACTOR_BACKGROUND))
                .thenReturn(bgHold);
        when(mockManager.acquire(webContents, 1920, 1080, OffscreenRenderingCaller.ACTOR_PIP))
                .thenReturn(pipHold);

        ActorTabStateHelper.acquireOffscreenHold(mTab, 800, 600);
        ActorTabStateHelper.acquirePipOffscreenHold(mTab, 1920, 1080);

        ActorTabStateHelper.stopOffscreenAndAttachToWindow(mTab, window, tabDelegateFactory);

        InOrder inOrder = inOrder(bgHold, pipHold, mTab);
        inOrder.verify(bgHold).close();
        inOrder.verify(pipHold).close();
        inOrder.verify(mTab).updateAttachment(window, tabDelegateFactory);
    }
}
