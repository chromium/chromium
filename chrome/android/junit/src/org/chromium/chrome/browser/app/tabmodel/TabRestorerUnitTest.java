// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.tabmodel;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.actor.BackgroundPoolTab;
import org.chromium.chrome.browser.actor.BackgroundTabPool;
import org.chromium.chrome.browser.actor.BackgroundTabPoolManager;
import org.chromium.chrome.browser.app.tabmodel.TabRestorer.TabRestorerDelegate;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.ScopedStorageBatch;
import org.chromium.chrome.browser.tab.StorageLoadedData;
import org.chromium.chrome.browser.tab.StorageLoadedData.LoadedTabState;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab.TabState;
import org.chromium.chrome.browser.tab.WebContentsState;
import org.chromium.chrome.browser.tab.WebContentsStateJni;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabOrchestratorType;
import org.chromium.components.browser_ui.notifications.NotificationProxyUtils;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.url.GURL;

import java.nio.ByteBuffer;
import java.util.Collections;
import java.util.Set;

/** Unit tests for {@link TabRestorer}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabRestorerUnitTest {
    public @Rule MockitoRule mMockitoRule = MockitoJUnit.rule();

    private @Mock TabRestorerDelegate mDelegate;
    private @Mock TabCreator mTabCreator;
    private @Mock TabModelSelector mTabModelSelector;
    private @Mock TabModel mTabModel;
    private @Mock StorageLoadedData mStorageLoadedData;
    private @Mock ScopedStorageBatch mBatch;
    private @Mock WebContentsState.Natives mWebContentsStateJni;
    private @Mock Profile mProfile;
    private @Mock BackgroundTabPool mBackgroundTabPool;
    private @Mock BackgroundPoolTab mBackgroundPoolTab;

    private TabRestorer mRestorer;

    @Before
    public void setUp() {
        WebContentsStateJni.setInstanceForTesting(mWebContentsStateJni);
        when(mWebContentsStateJni.createSingleNavigationStateAsByteBuffer(
                        any(), any(), any(), any(), anyInt(), any()))
                .thenReturn(ByteBuffer.allocateDirect(16));
        NotificationProxyUtils.setNotificationEnabledForTest(true);
        when(mTabModelSelector.getModel(anyBoolean())).thenReturn(mTabModel);
        when(mTabModel.iterator()).thenReturn(Collections.emptyIterator());
        when(mTabModel.getProfile()).thenReturn(mProfile);
        when(mProfile.isOffTheRecord()).thenReturn(false);

        mRestorer =
                new TabRestorer(
                        TabOrchestratorType.TABBED,
                        /* incognito= */ false,
                        mDelegate,
                        mTabCreator,
                        () -> mBatch,
                        mTabModelSelector,
                        /* isFromRecreating= */ false,
                        /* isAuthoritative= */ true);
    }

    @After
    public void tearDown() {
        BackgroundTabPoolManager.resetForTesting();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
    public void testRestoreTab_interceptedByBackgroundTabPool() {
        BackgroundTabPoolManager.setPoolForTesting(mBackgroundTabPool);
        when(mBackgroundTabPool.getAllPlaceholderTabIds()).thenReturn(Set.of(1));
        when(mBackgroundTabPool.loadTabByPlaceholderId(1)).thenReturn(mBackgroundPoolTab);

        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(1);
        when(tab.getUrl()).thenReturn(new GURL(UrlConstants.GOOGLE_URL));
        when(mBackgroundPoolTab.attachTab(eq(mTabModel), eq(0), any())).thenReturn(tab);
        when(mTabModel.indexOf(tab)).thenReturn(0);

        LoadedTabState state = createLoadedTabState(1, UrlConstants.GOOGLE_URL);
        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(new LoadedTabState[] {state});
        when(mStorageLoadedData.getActiveTabIndex()).thenReturn(0);

        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ true);

        verify(mBackgroundTabPool).getAllPlaceholderTabIds();
        verify(mBackgroundTabPool).loadTabByPlaceholderId(1);
        verify(mBackgroundPoolTab).attachTab(eq(mTabModel), eq(0), eq(state.tabState));
        assertNull(state.tabState.contentsState);
        verify(mTabCreator, never()).createFrozenTab(any(), anyInt(), anyInt(), anyInt());
        verify(mTabCreator, never()).createNewTab(any(), anyInt(), any(), anyInt());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
    public void testOnCachedActiveTabLoaded_interceptedByBackgroundTabPool() {
        BackgroundTabPoolManager.setPoolForTesting(mBackgroundTabPool);
        when(mBackgroundTabPool.getAllPlaceholderTabIds()).thenReturn(Set.of(101));
        when(mBackgroundTabPool.loadTabByPlaceholderId(101)).thenReturn(mBackgroundPoolTab);

        Tab restoredTab = mock(Tab.class);
        when(restoredTab.getId()).thenReturn(555);
        when(mBackgroundPoolTab.attachTab(eq(mTabModel), eq(0), any())).thenReturn(restoredTab);
        when(mTabModel.indexOf(restoredTab)).thenReturn(1);

        LoadedTabState cachedState = createLoadedTabState(101, UrlConstants.GOOGLE_URL);
        mRestorer.onCachedActiveTabLoaded(cachedState);

        verify(mBackgroundTabPool).getAllPlaceholderTabIds();
        verify(mBackgroundTabPool).loadTabByPlaceholderId(101);
        verify(mBackgroundPoolTab).attachTab(eq(mTabModel), eq(0), eq(cachedState.tabState));
        assertNull(cachedState.tabState.contentsState);
        verify(mTabModel).setIndex(1, TabSelectionType.FROM_USER);
        verify(mDelegate).onActiveTabRestored(eq(false));

        // Subsequent full data load containing the placeholder (101) and a torn-shutdown copy of
        // the original tab (555) must skip both without creating duplicates.
        LoadedTabState placeholderData = createLoadedTabState(101, UrlConstants.GOOGLE_URL);
        LoadedTabState tornOriginalData = createLoadedTabState(555, UrlConstants.GOOGLE_URL);
        when(mStorageLoadedData.getLoadedTabStates())
                .thenReturn(new LoadedTabState[] {placeholderData, tornOriginalData});
        when(mStorageLoadedData.getActiveTabIndex()).thenReturn(0);
        when(mBackgroundTabPool.claimTabIdsWithoutPlaceholders())
                .thenReturn(Collections.emptySet());

        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ true);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mBackgroundTabPool, times(1)).getAllPlaceholderTabIds();
        verify(mBackgroundTabPool, times(1)).loadTabByPlaceholderId(101);
        verify(mTabCreator, never()).createFrozenTab(any(), anyInt(), anyInt(), anyInt());
        verify(mTabCreator, never()).createNewTab(any(), anyInt(), any(), anyInt());
        verify(mDelegate).onFinished(eq(false));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
    public void testRestoreTab_backgroundTabPoolFeatureDisabled() {
        BackgroundTabPoolManager.setPoolForTesting(mBackgroundTabPool);

        LoadedTabState state = createLoadedTabState(1, UrlConstants.GOOGLE_URL);
        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(new LoadedTabState[] {state});
        when(mStorageLoadedData.getActiveTabIndex()).thenReturn(0);
        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(1);
        when(tab.getUrl()).thenReturn(new GURL(UrlConstants.GOOGLE_URL));
        when(mTabCreator.createFrozenTab(any(), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab);
        when(mTabModel.indexOf(tab)).thenReturn(0);

        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ true);

        verify(mBackgroundTabPool, never()).getAllPlaceholderTabIds();
        verify(mBackgroundTabPool, never()).loadTabByPlaceholderId(anyInt());
        verify(mTabCreator).createFrozenTab(any(), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
    public void testRestoreTab_incognito_skipsBackgroundTabPool() {
        BackgroundTabPoolManager.setPoolForTesting(mBackgroundTabPool);
        TabRestorer incognitoRestorer =
                new TabRestorer(
                        TabOrchestratorType.TABBED,
                        /* incognito= */ true,
                        mDelegate,
                        mTabCreator,
                        () -> mBatch,
                        mTabModelSelector,
                        /* isFromRecreating= */ false,
                        /* isAuthoritative= */ true);

        LoadedTabState state = createLoadedTabState(1, UrlConstants.GOOGLE_URL);
        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(new LoadedTabState[] {state});
        when(mStorageLoadedData.getActiveTabIndex()).thenReturn(0);
        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(1);
        when(tab.getUrl()).thenReturn(new GURL(UrlConstants.GOOGLE_URL));
        when(mTabCreator.createFrozenTab(any(), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab);
        when(mTabModel.indexOf(tab)).thenReturn(0);

        incognitoRestorer.onDataLoaded(mStorageLoadedData);
        incognitoRestorer.start(/* restoreActiveTabImmediately= */ true);

        verify(mBackgroundTabPool, never()).getAllPlaceholderTabIds();
        verify(mBackgroundTabPool, never()).loadTabByPlaceholderId(anyInt());
        verify(mTabCreator).createFrozenTab(any(), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
    public void testRestoreTab_nonAuthoritativeRestorer_skipsBackgroundTabPool() {
        BackgroundTabPoolManager.setPoolForTesting(mBackgroundTabPool);
        TabRestorer nonAuthoritativeRestorer =
                new TabRestorer(
                        TabOrchestratorType.TABBED,
                        /* incognito= */ false,
                        mDelegate,
                        mTabCreator,
                        () -> mBatch,
                        mTabModelSelector,
                        /* isFromRecreating= */ false,
                        /* isAuthoritative= */ false);
        when(mBackgroundTabPool.getAllPlaceholderTabIds()).thenReturn(Set.of(1));

        LoadedTabState state = createLoadedTabState(1, UrlConstants.GOOGLE_URL);
        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(new LoadedTabState[] {state});
        when(mStorageLoadedData.getActiveTabIndex()).thenReturn(0);
        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(1);
        when(tab.getUrl()).thenReturn(new GURL(UrlConstants.GOOGLE_URL));
        when(mTabCreator.createFrozenTab(any(), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab);
        when(mTabModel.indexOf(tab)).thenReturn(0);

        nonAuthoritativeRestorer.onDataLoaded(mStorageLoadedData);
        nonAuthoritativeRestorer.start(/* restoreActiveTabImmediately= */ true);

        verify(mBackgroundTabPool, never()).getAllPlaceholderTabIds();
        verify(mBackgroundTabPool, never()).loadTabByPlaceholderId(anyInt());
        verify(mTabCreator).createFrozenTab(any(), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
    public void testRestoreTab_nonTabbedOrchestrator_skipsBackgroundTabPool() {
        BackgroundTabPoolManager.setPoolForTesting(mBackgroundTabPool);
        TabRestorer nonTabbedRestorer =
                new TabRestorer(
                        TabOrchestratorType.CUSTOM,
                        /* incognito= */ false,
                        mDelegate,
                        mTabCreator,
                        () -> mBatch,
                        mTabModelSelector,
                        /* isFromRecreating= */ false,
                        /* isAuthoritative= */ true);
        when(mBackgroundTabPool.getAllPlaceholderTabIds()).thenReturn(Set.of(1));

        LoadedTabState state = createLoadedTabState(1, UrlConstants.GOOGLE_URL);
        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(new LoadedTabState[] {state});
        when(mStorageLoadedData.getActiveTabIndex()).thenReturn(0);
        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(1);
        when(tab.getUrl()).thenReturn(new GURL(UrlConstants.GOOGLE_URL));
        when(mTabCreator.createFrozenTab(any(), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab);
        when(mTabModel.indexOf(tab)).thenReturn(0);

        nonTabbedRestorer.onDataLoaded(mStorageLoadedData);
        nonTabbedRestorer.start(/* restoreActiveTabImmediately= */ true);

        verify(mBackgroundTabPool, never()).getAllPlaceholderTabIds();
        verify(mBackgroundTabPool, never()).loadTabByPlaceholderId(anyInt());
        verify(mTabCreator).createFrozenTab(any(), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
    public void testRestoreTab_poolLoadFailure_fallsBackToCreateFrozenTab() {
        BackgroundTabPoolManager.setPoolForTesting(mBackgroundTabPool);
        when(mBackgroundTabPool.getAllPlaceholderTabIds()).thenReturn(Set.of(1));
        when(mBackgroundTabPool.loadTabByPlaceholderId(1)).thenReturn(null);

        LoadedTabState state = createLoadedTabState(1, UrlConstants.GOOGLE_URL);
        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(new LoadedTabState[] {state});
        when(mStorageLoadedData.getActiveTabIndex()).thenReturn(0);
        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(1);
        when(tab.getUrl()).thenReturn(new GURL(UrlConstants.GOOGLE_URL));
        when(mTabCreator.createFrozenTab(any(), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab);
        when(mTabModel.indexOf(tab)).thenReturn(0);

        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ true);

        verify(mBackgroundTabPool).getAllPlaceholderTabIds();
        verify(mBackgroundTabPool).loadTabByPlaceholderId(1);
        verify(mTabCreator).createFrozenTab(any(), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE));
    }

    @Test
    public void testOnDataLoaded() {
        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(new LoadedTabState[0]);
        mRestorer.onDataLoaded(mStorageLoadedData);
        verify(mDelegate).onDataLoaded(eq(false), eq(0));
    }

    @Test
    public void testStartNoTabs() {
        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(new LoadedTabState[0]);
        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ true);

        verify(mDelegate).onFinished(eq(false));
    }

    @Test
    public void testStartWithTabsBatchRestore() {
        LoadedTabState[] states = new LoadedTabState[2];
        states[0] = createLoadedTabState(1, UrlConstants.GOOGLE_URL);
        states[1] = createLoadedTabState(2, UrlConstants.CHROME_DINO_URL);
        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(states);
        when(mStorageLoadedData.getActiveTabIndex()).thenReturn(0);

        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ false);

        // Batch restore is posted.
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabCreator, times(2))
                .createFrozenTab(any(), anyInt(), anyInt(), eq(TabLaunchType.FROM_RESTORE));
        verify(mDelegate).onFinished(eq(false));
    }

    @Test
    public void testStartWithActiveTabImmediately() {
        LoadedTabState[] states = new LoadedTabState[1];
        states[0] = createLoadedTabState(1, UrlConstants.GOOGLE_URL);
        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(states);
        when(mStorageLoadedData.getActiveTabIndex()).thenReturn(0);
        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(1);
        when(tab.getUrl()).thenReturn(new GURL(UrlConstants.GOOGLE_URL));
        when(mTabCreator.createFrozenTab(any(), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab);

        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ true);

        // Active tab should be restored synchronously.
        verify(mTabCreator).createFrozenTab(any(), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE));
        verify(mDelegate).onActiveTabRestored(eq(false));

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        verify(mDelegate).onFinished(eq(false));
    }

    @Test
    public void testCancelBeforeLoaded() {
        mRestorer.cancel();
        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(new LoadedTabState[0]);
        mRestorer.onDataLoaded(mStorageLoadedData);

        verify(mDelegate).onCancelled(eq(false));
        verify(mStorageLoadedData).destroy();
    }

    @Test
    public void testCancelAfterLoaded() {
        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(new LoadedTabState[0]);
        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.cancel();

        verify(mDelegate).onCancelled(eq(false));
        verify(mStorageLoadedData).destroy();
    }

    @Test
    public void testRestoreTabStateForId() {
        LoadedTabState[] states = new LoadedTabState[2];
        states[0] = createLoadedTabState(1, UrlConstants.GOOGLE_URL);
        states[1] = createLoadedTabState(2, UrlConstants.CHROME_DINO_URL);
        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(states);
        when(mStorageLoadedData.getActiveTabIndex()).thenReturn(0);
        Tab tab = mock(Tab.class);
        when(tab.getUrl()).thenReturn(new GURL(UrlConstants.CHROME_DINO_URL));
        when(mTabCreator.createFrozenTab(any(), eq(2), eq(1), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab);

        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ false);

        assertTrue(mRestorer.restoreTabStateForId(2));
        verify(mTabCreator).createFrozenTab(any(), eq(2), eq(1), eq(TabLaunchType.FROM_RESTORE));

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        verify(mTabCreator, times(1))
                .createFrozenTab(any(), eq(2), anyInt(), eq(TabLaunchType.FROM_RESTORE));
    }

    @Test
    public void testRestoreTabStateForUrl() {
        LoadedTabState[] states = new LoadedTabState[2];
        states[0] = createLoadedTabState(1, UrlConstants.GOOGLE_URL);
        states[1] = createLoadedTabState(2, UrlConstants.CHROME_DINO_URL);
        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(states);
        when(mStorageLoadedData.getActiveTabIndex()).thenReturn(0);
        Tab tab = mock(Tab.class);
        when(tab.getUrl()).thenReturn(new GURL(UrlConstants.CHROME_DINO_URL));
        when(mTabCreator.createFrozenTab(any(), eq(2), eq(1), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab);

        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ false);

        assertTrue(mRestorer.restoreTabStateForUrl(UrlConstants.CHROME_DINO_URL));
        verify(mTabCreator).createFrozenTab(any(), eq(2), eq(1), eq(TabLaunchType.FROM_RESTORE));
    }

    @Test
    public void testOnCachedActiveTabLoaded() {
        LoadedTabState state = createLoadedTabState(1, UrlConstants.GOOGLE_URL);
        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(1);
        when(tab.getUrl()).thenReturn(new GURL(UrlConstants.GOOGLE_URL));
        when(mTabCreator.createFrozenTab(any(), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab);
        when(mTabModel.getCount()).thenReturn(0);

        mRestorer.onCachedActiveTabLoaded(state);

        verify(mTabCreator).createFrozenTab(any(), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE));
        verify(mDelegate).onActiveTabRestored(eq(false));
    }

    @Test
    public void testMaybeRestoreTab_isReparenting() {
        LoadedTabState state = createLoadedTabState(1, UrlConstants.GOOGLE_URL);
        when(mTabCreator.isReparenting(eq(1))).thenReturn(true);
        Tab tab = mock(Tab.class);
        when(mTabCreator.createFrozenTab(any(), eq(1), anyInt(), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab);
        when(mTabModel.indexOf(tab)).thenReturn(0);

        mRestorer.onCachedActiveTabLoaded(state);

        // createFrozenTab is called because isReparenting is true.
        verify(mTabCreator)
                .createFrozenTab(
                        eq(state.tabState), eq(1), anyInt(), eq(TabLaunchType.FROM_RESTORE));
        verify(mDelegate).onActiveTabRestored(/* incognito= */ eq(false));

        // WebContentsState from TabState is cleared because we use the reparented tab instead.
        assertNull(state.tabState.contentsState);
    }

    @Test
    public void testMaybeRestoreTab_isReparenting_returnsNull() {
        LoadedTabState state = createLoadedTabState(1, UrlConstants.GOOGLE_URL);
        when(mTabCreator.isReparenting(eq(1))).thenReturn(true);

        mRestorer.onCachedActiveTabLoaded(state);

        // createFrozenTab is called because isReparenting is true.
        verify(mTabCreator)
                .createFrozenTab(
                        eq(state.tabState), eq(1), anyInt(), eq(TabLaunchType.FROM_RESTORE));
        verify(mDelegate, never()).onActiveTabRestored(anyBoolean());
    }

    @Test
    public void testMaybeRestoreTab_isReparenting_sameContentsState() {
        LoadedTabState state = createLoadedTabState(1, UrlConstants.GOOGLE_URL);
        WebContentsState contentsState = state.tabState.contentsState;
        when(mTabCreator.isReparenting(eq(1))).thenReturn(true);
        Tab tab = mock(Tab.class);
        when(tab.getWebContentsState()).thenReturn(contentsState);
        when(mTabCreator.createFrozenTab(any(), eq(1), anyInt(), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab);
        when(mTabModel.indexOf(tab)).thenReturn(0);

        mRestorer.onCachedActiveTabLoaded(state);

        verify(mTabCreator)
                .createFrozenTab(
                        eq(state.tabState), eq(1), anyInt(), eq(TabLaunchType.FROM_RESTORE));
        verify(mDelegate).onActiveTabRestored(/* incognito= */ eq(false));

        // WebContentsState from TabState is preserved because the created tab reused it.
        assertEquals(contentsState, state.tabState.contentsState);
    }

    @Test
    public void testStartWithActiveTabImmediately_Reparenting() {
        LoadedTabState[] states = new LoadedTabState[1];
        states[0] = createLoadedTabState(1, UrlConstants.GOOGLE_URL);
        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(states);
        when(mStorageLoadedData.getActiveTabIndex()).thenReturn(0);
        when(mTabCreator.isReparenting(eq(1))).thenReturn(true);
        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(1);
        when(tab.getUrl()).thenReturn(new GURL(UrlConstants.GOOGLE_URL));
        when(mTabCreator.createFrozenTab(any(), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab);
        when(mTabModel.indexOf(tab)).thenReturn(0);

        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ true);

        // Active tab should be restored synchronously.
        verify(mTabCreator)
                .createFrozenTab(
                        eq(states[0].tabState), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE));
        verify(mDelegate).onActiveTabRestored(/* incognito= */ eq(false));
        verify(mDelegate)
                .onDetailsRead(
                        eq(0),
                        eq(1),
                        eq(UrlConstants.GOOGLE_URL),
                        /* isStandardActiveIndex= */ eq(true),
                        /* isIncognitoActiveIndex= */ eq(false),
                        /* isIncognito= */ eq(false),
                        /* fromMerge= */ eq(false));
        assertNull(states[0].tabState.contentsState);

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        verify(mDelegate).onFinished(eq(false));
    }

    @Test
    public void testRestoreTab_Reparenting() {
        LoadedTabState[] states = new LoadedTabState[1];
        states[0] = createLoadedTabState(1, UrlConstants.GOOGLE_URL);
        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(states);
        when(mStorageLoadedData.getActiveTabIndex()).thenReturn(-1);
        when(mTabCreator.isReparenting(eq(1))).thenReturn(true);
        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(1);
        when(tab.getUrl()).thenReturn(new GURL(UrlConstants.GOOGLE_URL));
        when(mTabCreator.createFrozenTab(any(), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab);

        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ false);

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabCreator)
                .createFrozenTab(
                        eq(states[0].tabState), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE));
        verify(mDelegate, never()).onActiveTabRestored(anyBoolean());
        verify(mDelegate)
                .onDetailsRead(
                        eq(0),
                        eq(1),
                        eq(UrlConstants.GOOGLE_URL),
                        /* isStandardActiveIndex= */ eq(false),
                        /* isIncognitoActiveIndex= */ eq(false),
                        /* isIncognito= */ eq(false),
                        /* fromMerge= */ eq(false));
        assertNull(states[0].tabState.contentsState);
        verify(mDelegate).onFinished(eq(false));
    }

    @Test
    public void testMaybeRestoreTab_noContentsState() {
        TabState tabState = new TabState();
        tabState.url = new GURL(UrlConstants.GOOGLE_URL);
        LoadedTabState state = new LoadedTabState(1, tabState);

        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(1);
        when(mTabCreator.createFrozenTab(any(), anyInt(), anyInt(), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab);

        mRestorer.onCachedActiveTabLoaded(state);

        verify(mTabCreator)
                .createFrozenTab(eq(tabState), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE));
        verify(mTabCreator, never()).createNewTab(any(), anyInt(), any(), anyInt());
        verify(mDelegate).onActiveTabRestored(eq(false));
        assertNotNull(tabState.contentsState);
    }

    @Test
    public void testMaybeRestoreTab_skippedTab() {
        TabState tabState = new TabState();
        tabState.url = null;

        LoadedTabState[] states = new LoadedTabState[] {new LoadedTabState(1, tabState)};
        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(states);
        when(mStorageLoadedData.getActiveTabIndex()).thenReturn(-1);

        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ false);

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabCreator, never()).createFrozenTab(any(), anyInt(), anyInt(), anyInt());
        verify(mTabCreator, never()).createNewTab(any(), anyInt(), any(), anyInt());
    }

    @Test
    public void testMaybeRestoreTab_isRecreatingNtp() {
        mRestorer =
                new TabRestorer(
                        TabOrchestratorType.TABBED,
                        /* incognito= */ false,
                        mDelegate,
                        mTabCreator,
                        () -> mBatch,
                        mTabModelSelector,
                        /* isFromRecreating= */ true,
                        /* isAuthoritative= */ true);

        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(1);
        when(tab.getUrl()).thenReturn(new GURL(UrlConstants.NTP_URL));
        when(mTabCreator.createFrozenTab(any(), anyInt(), anyInt(), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab);

        TabState tabState = new TabState();
        tabState.url = new GURL(UrlConstants.NTP_URL);
        LoadedTabState[] states = new LoadedTabState[] {new LoadedTabState(1, tabState)};
        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(states);
        when(mStorageLoadedData.getActiveTabIndex()).thenReturn(-1);

        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ false);

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabCreator)
                .createFrozenTab(eq(tabState), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE));
        verify(mTabCreator, never()).createNewTab(any(), anyInt(), any(), anyInt());
        assertNotNull(tabState.contentsState);
    }

    @Test
    public void testMaybeRestoreTab_noContentsState_NonActiveTab() {
        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(1);
        when(tab.getUrl()).thenReturn(new GURL(UrlConstants.GOOGLE_URL));
        when(mTabCreator.createFrozenTab(any(), anyInt(), anyInt(), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab);

        TabState tabState = new TabState();
        tabState.url = new GURL(UrlConstants.GOOGLE_URL);

        LoadedTabState[] states = new LoadedTabState[] {new LoadedTabState(1, tabState)};
        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(states);
        when(mStorageLoadedData.getActiveTabIndex()).thenReturn(-1);

        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ false);

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        // Non-active tab without contentsState synthesizes single-navigation state and freezes.
        verify(mTabCreator)
                .createFrozenTab(eq(tabState), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE));
        verify(mTabCreator, never()).createNewTab(any(), anyInt(), any(), anyInt());
        assertNotNull(tabState.contentsState);
    }

    @Test
    public void testMaybeRestoreTab_noContentsState_fallbackWhenSynthesisFails() {
        when(mWebContentsStateJni.createSingleNavigationStateAsByteBuffer(
                        any(), any(), any(), any(), anyInt(), any()))
                .thenReturn(null);
        TabState tabState = new TabState();
        tabState.url = new GURL(UrlConstants.GOOGLE_URL);

        LoadedTabState[] states = new LoadedTabState[] {new LoadedTabState(1, tabState)};
        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(states);
        when(mStorageLoadedData.getActiveTabIndex()).thenReturn(-1);

        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ false);

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        // Falls back to createTabWithoutContentsState if synthesis fails.
        ArgumentCaptor<LoadUrlParams> paramsCaptor = ArgumentCaptor.forClass(LoadUrlParams.class);
        verify(mTabCreator)
                .createNewTab(
                        paramsCaptor.capture(), eq(TabLaunchType.FROM_RESTORE), isNull(), anyInt());
        LoadUrlParams params = paramsCaptor.getValue();
        assertEquals(UrlConstants.GOOGLE_URL, params.getUrl());
        assertTrue(params.getIsRendererInitiated());
        assertNotNull(params.getInitiatorOrigin());
        assertTrue(params.getInitiatorOrigin().isOpaque());
        verify(mTabCreator, never()).createFrozenTab(any(), anyInt(), anyInt(), anyInt());
    }

    @Test
    public void testMaybeRestoreTab_nullProfile_fallsBackToCreateTabWithoutContentsState() {
        TabModel incognitoTabModel = mock(TabModel.class);
        when(mTabModelSelector.getModel(true)).thenReturn(incognitoTabModel);
        when(incognitoTabModel.getProfile()).thenReturn(null);

        TabRestorer incognitoRestorer =
                new TabRestorer(
                        TabOrchestratorType.TABBED,
                        /* incognito= */ true,
                        mDelegate,
                        mTabCreator,
                        () -> mBatch,
                        mTabModelSelector,
                        /* isFromRecreating= */ false,
                        /* isAuthoritative= */ true);

        TabState tabState = new TabState();
        tabState.url = new GURL(UrlConstants.GOOGLE_URL);
        LoadedTabState state = new LoadedTabState(1, tabState);

        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(1);
        when(mTabCreator.createNewTab(any(), anyInt(), any(), anyInt())).thenReturn(tab);

        incognitoRestorer.onCachedActiveTabLoaded(state);

        verify(mTabCreator).createNewTab(any(), eq(TabLaunchType.FROM_RESTORE), isNull(), eq(0));
        verify(mTabCreator, never()).createFrozenTab(any(), anyInt(), anyInt(), anyInt());
        assertNull(tabState.contentsState);
    }

    @Test
    public void testMaybeRestoreTab_emptyBuffer() {
        TabState tabState = new TabState();
        tabState.url = new GURL(UrlConstants.GOOGLE_URL);
        tabState.contentsState = mock(WebContentsState.class);
        when(tabState.contentsState.getVirtualUrlFromState()).thenReturn(UrlConstants.GOOGLE_URL);
        ByteBuffer buffer = ByteBuffer.allocate(0);
        when(tabState.contentsState.buffer()).thenReturn(buffer);

        LoadedTabState[] states = new LoadedTabState[] {new LoadedTabState(1, tabState)};
        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(states);
        when(mStorageLoadedData.getActiveTabIndex()).thenReturn(-1);

        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ false);

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        // Empty contentsState buffer limit == 0 falls back to createTabWithoutContentsState.
        ArgumentCaptor<LoadUrlParams> paramsCaptor = ArgumentCaptor.forClass(LoadUrlParams.class);
        verify(mTabCreator)
                .createNewTab(
                        paramsCaptor.capture(), eq(TabLaunchType.FROM_RESTORE), isNull(), anyInt());
        LoadUrlParams params = paramsCaptor.getValue();
        assertEquals(UrlConstants.GOOGLE_URL, params.getUrl());
        assertTrue(params.getIsRendererInitiated());
        assertNotNull(params.getInitiatorOrigin());
        assertTrue(params.getInitiatorOrigin().isOpaque());
        verify(mTabCreator, never()).createFrozenTab(any(), anyInt(), anyInt(), anyInt());
    }

    @Test
    public void testOnCachedActiveTabLoaded_lateArrivingAfterLoaded() {
        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(new LoadedTabState[0]);
        mRestorer.onDataLoaded(mStorageLoadedData);

        LoadedTabState cachedState = createLoadedTabState(1, UrlConstants.GOOGLE_URL);
        mRestorer.onCachedActiveTabLoaded(cachedState);

        verify(mTabCreator, never()).createFrozenTab(any(), anyInt(), anyInt(), anyInt());
        verify(mDelegate, never()).onActiveTabRestored(anyBoolean());
    }

    @Test
    public void testRestoreTab_CachedActiveTabWithNegativeActiveTabIndex() {
        LoadedTabState cachedState = createLoadedTabState(1, UrlConstants.GOOGLE_URL);
        Tab tab1 = mock(Tab.class);
        when(tab1.getId()).thenReturn(1);
        when(tab1.getUrl()).thenReturn(new GURL(UrlConstants.GOOGLE_URL));
        when(mTabCreator.createFrozenTab(any(), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab1);
        mRestorer.onCachedActiveTabLoaded(cachedState);

        LoadedTabState dbState1 = createLoadedTabState(1, UrlConstants.GOOGLE_URL);
        LoadedTabState dbState2 = createLoadedTabState(2, UrlConstants.GOOGLE_URL);
        when(mStorageLoadedData.getLoadedTabStates())
                .thenReturn(new LoadedTabState[] {dbState1, dbState2});
        when(mStorageLoadedData.getActiveTabIndex()).thenReturn(-1);

        Tab tab2 = mock(Tab.class);
        when(tab2.getId()).thenReturn(2);
        when(tab2.getUrl()).thenReturn(new GURL(UrlConstants.GOOGLE_URL));
        when(mTabCreator.createFrozenTab(any(), eq(2), eq(1), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab2);

        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ false);

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabCreator)
                .createFrozenTab(
                        eq(cachedState.tabState), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE));
        verify(mTabCreator, never())
                .createFrozenTab(eq(dbState1.tabState), anyInt(), anyInt(), anyInt());
        verify(mTabCreator)
                .createFrozenTab(
                        eq(dbState2.tabState), eq(2), eq(1), eq(TabLaunchType.FROM_RESTORE));
        verify(mDelegate).onFinished(/* incognito= */ eq(false));
    }

    private LoadedTabState createLoadedTabState(int id, String url) {
        TabState tabState = new TabState();
        tabState.url = new GURL(url);
        tabState.contentsState = mock(WebContentsState.class);
        when(tabState.contentsState.getVirtualUrlFromState()).thenReturn(url);
        ByteBuffer buffer = ByteBuffer.allocate(1);
        when(tabState.contentsState.buffer()).thenReturn(buffer);
        return new LoadedTabState(id, tabState);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
    public void testOnFinished_restoresRemainingBackgroundTabsAtEnd() {
        BackgroundTabPoolManager.setPoolForTesting(mBackgroundTabPool);
        when(mBackgroundTabPool.claimTabIdsWithoutPlaceholders()).thenReturn(Set.of(201));
        when(mBackgroundTabPool.getLiveTab(201)).thenReturn(null);
        BackgroundPoolTab remainingTab = mock(BackgroundPoolTab.class);
        Tab restoredTab = mock(Tab.class);
        when(restoredTab.getId()).thenReturn(201);
        when(mBackgroundTabPool.loadTabByOriginalId(201)).thenReturn(remainingTab);
        when(mTabModel.getCount()).thenReturn(1);
        when(remainingTab.attachTab(eq(mTabModel), eq(1))).thenReturn(restoredTab);

        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(new LoadedTabState[0]);
        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ false);

        verify(mBackgroundTabPool).claimTabIdsWithoutPlaceholders();
        verify(mBackgroundTabPool).loadTabByOriginalId(201);
        verify(remainingTab).attachTab(eq(mTabModel), eq(1));
        verify(mBackgroundTabPool).cleanupPostRestore();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
    public void testOnFinished_claimsRemainingBackgroundTabsAndRestoresOnlyRemainingAtEnd() {
        BackgroundTabPoolManager.setPoolForTesting(mBackgroundTabPool);
        when(mBackgroundTabPool.getAllPlaceholderTabIds()).thenReturn(Set.of(101));
        when(mBackgroundTabPool.claimTabIdsWithoutPlaceholders()).thenReturn(Set.of(201));
        when(mBackgroundTabPool.getLiveTab(201)).thenReturn(null);
        BackgroundPoolTab remainingTab = mock(BackgroundPoolTab.class);
        Tab restoredTab = mock(Tab.class);
        when(restoredTab.getId()).thenReturn(201);
        when(mBackgroundTabPool.loadTabByOriginalId(201)).thenReturn(remainingTab);
        when(mTabModel.getCount()).thenReturn(2);
        when(remainingTab.attachTab(eq(mTabModel), eq(2))).thenReturn(restoredTab);

        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(new LoadedTabState[0]);
        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ false);

        // Only Tab 201 should be restored in onFinished since it was claimed as remaining.
        verify(mBackgroundTabPool).claimTabIdsWithoutPlaceholders();
        verify(mBackgroundTabPool).loadTabByOriginalId(201);
        verify(remainingTab).attachTab(eq(mTabModel), eq(2));
        verify(mBackgroundTabPool, never()).loadTabByOriginalId(101);
        verify(mBackgroundTabPool).cleanupPostRestore();
    }
}
