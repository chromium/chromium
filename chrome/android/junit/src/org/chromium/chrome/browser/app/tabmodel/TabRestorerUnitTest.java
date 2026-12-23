// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.tabmodel;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.ArgumentMatchers.same;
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
import org.mockito.quality.Strictness;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.build.annotations.Nullable;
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
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab.TabState;
import org.chromium.chrome.browser.tab.WebContentsState;
import org.chromium.chrome.browser.tab.WebContentsState.WebContentsStateMetadata;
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
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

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
        NotificationProxyUtils.setNotificationEnabledForTest(true);
        when(mTabModelSelector.getModel(anyBoolean())).thenReturn(mTabModel);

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
        setUpBackgroundTabPool();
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
        setUpBackgroundTabPool();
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

        LoadedTabState state = createLoadedTabState(1, UrlConstants.GOOGLE_URL);
        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(new LoadedTabState[] {state});
        when(mStorageLoadedData.getActiveTabIndex()).thenReturn(0);
        Tab tab = mock(Tab.class);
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

        LoadedTabState state = createLoadedTabState(1, UrlConstants.GOOGLE_URL);
        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(new LoadedTabState[] {state});
        when(mStorageLoadedData.getActiveTabIndex()).thenReturn(0);
        Tab tab = mock(Tab.class);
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
        setUpBackgroundTabPool();
        when(mBackgroundTabPool.getAllPlaceholderTabIds()).thenReturn(Set.of(1));
        when(mBackgroundTabPool.loadTabByPlaceholderId(1)).thenReturn(null);

        LoadedTabState state = createLoadedTabState(1, UrlConstants.GOOGLE_URL);
        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(new LoadedTabState[] {state});
        when(mStorageLoadedData.getActiveTabIndex()).thenReturn(0);
        Tab tab = mock(Tab.class);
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
        when(mTabCreator.isReparenting(eq(1))).thenReturn(true);
        Tab tab = mock(Tab.class);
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
        stubSynthesizeWebContentsState(ByteBuffer.allocateDirect(16));
        TabState tabState = new TabState();
        tabState.url = new GURL(UrlConstants.GOOGLE_URL);
        LoadedTabState state = new LoadedTabState(1, tabState);

        Tab tab = mock(Tab.class);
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

        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ false);

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabCreator, never()).createFrozenTab(any(), anyInt(), anyInt(), anyInt());
        verify(mTabCreator, never()).createNewTab(any(), anyInt(), any(), anyInt());
    }

    @Test
    public void testMaybeRestoreTab_isRecreatingNtp() {
        stubSynthesizeWebContentsState(ByteBuffer.allocateDirect(16));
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
        stubSynthesizeWebContentsState(ByteBuffer.allocateDirect(16));
        Tab tab = mock(Tab.class);
        when(tab.getUrl()).thenReturn(new GURL(UrlConstants.GOOGLE_URL));
        when(mTabCreator.createFrozenTab(any(), anyInt(), anyInt(), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab);

        TabState tabState = new TabState();
        tabState.url = new GURL(UrlConstants.GOOGLE_URL);

        LoadedTabState[] states = new LoadedTabState[] {new LoadedTabState(1, tabState)};
        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(states);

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
        stubSynthesizeWebContentsState(null);
        TabState tabState = new TabState();
        tabState.url = new GURL(UrlConstants.GOOGLE_URL);

        LoadedTabState[] states = new LoadedTabState[] {new LoadedTabState(1, tabState)};
        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(states);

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
                createRestorer(/* incognito= */ true, /* isAuthoritative= */ true);

        TabState tabState = new TabState();
        tabState.url = new GURL(UrlConstants.GOOGLE_URL);
        LoadedTabState state = new LoadedTabState(1, tabState);

        Tab tab = mock(Tab.class);
        when(mTabCreator.createNewTab(any(), anyInt(), any(), anyInt())).thenReturn(tab);

        incognitoRestorer.onCachedActiveTabLoaded(state);

        verify(mTabModel, never()).getProfile();
        verify(mProfile, never()).getPrimaryOtrProfile(anyBoolean());
        verify(mWebContentsStateJni, never())
                .createSingleNavigationStateAsByteBuffer(
                        any(), any(), any(), any(), anyInt(), any());
        verify(mTabCreator).createNewTab(any(), eq(TabLaunchType.FROM_RESTORE), isNull(), eq(0));
        verify(mTabCreator, never()).createFrozenTab(any(), anyInt(), anyInt(), anyInt());
        verify(mDelegate).onActiveTabRestored(eq(true));
        assertNull(tabState.contentsState);
    }

    @Test
    public void
            testMaybeRestoreTab_emptyBuffer_nullProfile_fallsBackToCreateTabWithoutContentsState() {
        when(mTabModel.getProfile()).thenReturn(null);
        TabState tabState = new TabState();
        tabState.url = new GURL(UrlConstants.GOOGLE_URL);
        tabState.contentsState =
                new WebContentsState(
                        ByteBuffer.allocateDirect(0),
                        WebContentsState.CONTENTS_STATE_CURRENT_VERSION);

        LoadedTabState[] states = new LoadedTabState[] {new LoadedTabState(1, tabState)};
        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(states);

        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ false);

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        // Empty contentsState buffer clears contentsState and falls back when Profile is null.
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
        assertNull(tabState.contentsState);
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
        when(mTabCreator.createFrozenTab(any(), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab1);
        mRestorer.onCachedActiveTabLoaded(cachedState);

        LoadedTabState dbState1 = createLoadedTabState(1, UrlConstants.GOOGLE_URL);
        LoadedTabState dbState2 = createLoadedTabState(2, UrlConstants.GOOGLE_URL);
        when(mStorageLoadedData.getLoadedTabStates())
                .thenReturn(new LoadedTabState[] {dbState1, dbState2});

        Tab tab2 = mock(Tab.class);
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

    @Test
    public void testMaybeRestoreTab_incognitoAvailableProfile_synthesizesAndUsesCreateFrozenTab() {
        TabModel incognitoTabModel = mock(TabModel.class);
        when(mTabModelSelector.getModel(true)).thenReturn(incognitoTabModel);
        when(incognitoTabModel.getProfile()).thenReturn(mProfile);
        when(mWebContentsStateJni.createSingleNavigationStateAsByteBuffer(
                        eq(mProfile), any(), eq(UrlConstants.GOOGLE_URL), any(), anyInt(), any()))
                .thenReturn(ByteBuffer.allocateDirect(16));
        TabRestorer incognitoRestorer =
                createRestorer(/* incognito= */ true, /* isAuthoritative= */ true);

        TabState tabState = new TabState();
        tabState.url = new GURL(UrlConstants.GOOGLE_URL);
        tabState.isPinned = true;
        LoadedTabState state = new LoadedTabState(42, tabState);

        Tab tab = mock(Tab.class);
        when(mTabCreator.createFrozenTab(
                        eq(tabState), eq(42), eq(0), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab);

        incognitoRestorer.onCachedActiveTabLoaded(state);

        verify(mTabCreator)
                .createFrozenTab(eq(tabState), eq(42), eq(0), eq(TabLaunchType.FROM_RESTORE));
        verify(mTabCreator, never()).createNewTab(any(), anyInt(), any(), anyInt());
        verify(mDelegate).onActiveTabRestored(eq(true));
        assertNotNull(tabState.contentsState);
        assertEquals(
                UrlConstants.GOOGLE_URL,
                tabState.contentsState.getFallbackUrlForRestorationFailure());
        assertTrue(tabState.isPinned);
    }

    @Test
    public void testMaybeRestoreTab_unsupportedVersion_discardsBufferAndSynthesizes() {
        stubSynthesizeWebContentsState(ByteBuffer.allocateDirect(16));
        WebContentsState deprecatedState =
                new WebContentsState(
                        ByteBuffer.allocateDirect(8), WebContentsState.MIN_SUPPORTED_VERSION - 1);

        TabState tabState = restoreSingleNonActiveTab(/* tabId= */ 9, deprecatedState);

        assertNotNull(tabState.contentsState);
        assertNotSame(deprecatedState, tabState.contentsState);
        assertEquals(
                WebContentsState.CONTENTS_STATE_CURRENT_VERSION, tabState.contentsState.version());
        assertEquals(
                UrlConstants.GOOGLE_URL,
                tabState.contentsState.getFallbackUrlForRestorationFailure());
        verify(mTabCreator)
                .createFrozenTab(eq(tabState), eq(9), eq(0), eq(TabLaunchType.FROM_RESTORE));
        verify(mTabCreator, never()).createNewTab(any(), anyInt(), any(), anyInt());
        verify(mDelegate)
                .onDetailsRead(
                        eq(0),
                        eq(9),
                        eq(UrlConstants.GOOGLE_URL),
                        eq(false),
                        eq(false),
                        eq(false),
                        eq(false));
        verify(mDelegate).onFinished(eq(false));
    }

    @Test
    public void testMaybeRestoreTab_emptyBuffer_synthesizesWhenProfilePresent() {
        stubSynthesizeWebContentsState(ByteBuffer.allocateDirect(16));
        WebContentsState emptyState =
                new WebContentsState(
                        ByteBuffer.allocateDirect(0),
                        WebContentsState.CONTENTS_STATE_CURRENT_VERSION);

        TabState tabState = restoreSingleNonActiveTab(/* tabId= */ 7, emptyState);

        assertNotNull(tabState.contentsState);
        assertNotSame(emptyState, tabState.contentsState);
        assertEquals(
                UrlConstants.GOOGLE_URL,
                tabState.contentsState.getFallbackUrlForRestorationFailure());
        verify(mTabCreator)
                .createFrozenTab(eq(tabState), eq(7), eq(0), eq(TabLaunchType.FROM_RESTORE));
        verify(mTabCreator, never()).createNewTab(any(), anyInt(), any(), anyInt());
        verify(mDelegate)
                .onDetailsRead(
                        eq(0),
                        eq(7),
                        eq(UrlConstants.GOOGLE_URL),
                        eq(false),
                        eq(false),
                        eq(false),
                        eq(false));
        verify(mDelegate).onFinished(eq(false));
    }

    @Test
    public void testMaybeRestoreTab_nullVirtualUrl_discardsBufferAndSynthesizes() {
        stubSynthesizeWebContentsState(ByteBuffer.allocateDirect(16));
        WebContentsState emptyMetadataState =
                new WebContentsState(
                        ByteBuffer.allocateDirect(4),
                        WebContentsState.CONTENTS_STATE_CURRENT_VERSION) {
                    @Override
                    public @Nullable String getVirtualUrlFromState() {
                        return null;
                    }
                };

        TabState tabState = restoreSingleNonActiveTab(/* tabId= */ 8, emptyMetadataState);

        assertNotNull(tabState.contentsState);
        assertNotSame(emptyMetadataState, tabState.contentsState);
        assertEquals(
                UrlConstants.GOOGLE_URL,
                tabState.contentsState.getFallbackUrlForRestorationFailure());
        verify(mTabCreator)
                .createFrozenTab(eq(tabState), eq(8), eq(0), eq(TabLaunchType.FROM_RESTORE));
        verify(mTabCreator, never()).createNewTab(any(), anyInt(), any(), anyInt());
    }

    @Test
    public void
            testMaybeRestoreTab_nonAuthoritative_nullContentsState_skipsSynthesisAndCallsCreateFrozenTab() {
        TabRestorer nonAuthRestorer =
                createRestorer(/* incognito= */ false, /* isAuthoritative= */ false);
        TabState tabState = new TabState();
        tabState.url = new GURL(UrlConstants.GOOGLE_URL);
        when(mTabModel.getCount()).thenReturn(0);

        nonAuthRestorer.onCachedActiveTabLoaded(new LoadedTabState(15, tabState));

        verify(mTabModel, never()).getProfile();
        verify(mWebContentsStateJni, never())
                .createSingleNavigationStateAsByteBuffer(
                        any(), any(), any(), any(), anyInt(), any());
        verify(mTabCreator)
                .createFrozenTab(eq(tabState), eq(15), eq(0), eq(TabLaunchType.FROM_RESTORE));
        verify(mTabCreator, never()).createNewTab(any(), anyInt(), any(), anyInt());
        assertNull(tabState.contentsState);
    }

    @Test
    public void testMaybeRestoreTab_invalidOrEmptyUrl_withoutContentsState_skipsTab() {
        TabState emptyUrlState = new TabState();
        emptyUrlState.url = GURL.emptyGURL();

        TabState invalidUrlState = new TabState();
        invalidUrlState.url = new GURL("not_a_valid_url");
        invalidUrlState.contentsState =
                new WebContentsState(
                        ByteBuffer.allocateDirect(0),
                        WebContentsState.CONTENTS_STATE_CURRENT_VERSION);

        LoadedTabState[] states =
                new LoadedTabState[] {
                    new LoadedTabState(1, emptyUrlState), new LoadedTabState(2, invalidUrlState),
                };
        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(states);

        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ false);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabCreator, never()).createFrozenTab(any(), anyInt(), anyInt(), anyInt());
        verify(mTabCreator, never()).createNewTab(any(), anyInt(), any(), anyInt());
        verify(mDelegate, never())
                .onDetailsRead(
                        anyInt(),
                        anyInt(),
                        any(),
                        anyBoolean(),
                        anyBoolean(),
                        anyBoolean(),
                        anyBoolean());
        verify(mDelegate).onFinished(eq(false));
    }

    @Test
    public void testCreateFrozenTab_emptyOrInvalidUrl_skipsSettingFallbackUrl() {
        LoadedTabState emptyUrlState = createLoadedTabState(1, UrlConstants.GOOGLE_URL);
        emptyUrlState.tabState.url = GURL.emptyGURL();

        LoadedTabState invalidUrlState = createLoadedTabState(2, UrlConstants.CHROME_DINO_URL);
        invalidUrlState.tabState.url = new GURL("not_a_valid_url");

        when(mStorageLoadedData.getLoadedTabStates())
                .thenReturn(new LoadedTabState[] {emptyUrlState, invalidUrlState});

        Tab tab1 = mock(Tab.class);
        when(tab1.getUrl()).thenReturn(new GURL(UrlConstants.GOOGLE_URL));
        when(mTabCreator.createFrozenTab(
                        eq(emptyUrlState.tabState), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab1);

        Tab tab2 = mock(Tab.class);
        when(tab2.getUrl()).thenReturn(new GURL(UrlConstants.CHROME_DINO_URL));
        when(mTabCreator.createFrozenTab(
                        eq(invalidUrlState.tabState), eq(2), eq(1), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab2);

        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ false);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabCreator)
                .createFrozenTab(
                        eq(emptyUrlState.tabState), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE));
        verify(mTabCreator)
                .createFrozenTab(
                        eq(invalidUrlState.tabState), eq(2), eq(1), eq(TabLaunchType.FROM_RESTORE));
        verify(mTabCreator, never()).createNewTab(any(), anyInt(), any(), anyInt());
        assertNotNull(emptyUrlState.tabState.contentsState);
        assertNotNull(invalidUrlState.tabState.contentsState);
        assertNull(emptyUrlState.tabState.contentsState.getFallbackUrlForRestorationFailure());
        assertNull(invalidUrlState.tabState.contentsState.getFallbackUrlForRestorationFailure());
    }

    @Test
    public void testRestoreTabStateForUrl_fallsBackToTabStateUrl() {
        stubSynthesizeWebContentsState(ByteBuffer.allocateDirect(16));

        TabState tabState1 = new TabState();
        tabState1.url = new GURL(UrlConstants.GOOGLE_URL);

        WebContentsState emptyVirtualUrlState =
                new WebContentsState(
                        ByteBuffer.allocateDirect(4),
                        WebContentsState.CONTENTS_STATE_CURRENT_VERSION) {
                    @Override
                    public String getVirtualUrlFromState() {
                        return "";
                    }
                };
        TabState tabState2 = new TabState();
        tabState2.url = new GURL(UrlConstants.CHROME_DINO_URL);
        tabState2.contentsState = emptyVirtualUrlState;

        when(mStorageLoadedData.getLoadedTabStates())
                .thenReturn(
                        new LoadedTabState[] {
                            new LoadedTabState(1, tabState1), new LoadedTabState(2, tabState2),
                        });

        Tab tab1 = mock(Tab.class);
        when(tab1.getUrl()).thenReturn(new GURL(UrlConstants.GOOGLE_URL));
        when(mTabCreator.createFrozenTab(any(), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab1);

        Tab tab2 = mock(Tab.class);
        when(tab2.getUrl()).thenReturn(new GURL(UrlConstants.CHROME_DINO_URL));
        when(mTabCreator.createFrozenTab(any(), eq(2), eq(1), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab2);

        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ false);

        assertFalse(mRestorer.restoreTabStateForUrl(""));
        assertTrue(mRestorer.restoreTabStateForUrl(UrlConstants.CHROME_DINO_URL));
        assertTrue(mRestorer.restoreTabStateForUrl(UrlConstants.GOOGLE_URL));
        assertNotNull(tabState1.contentsState);
        assertNotNull(tabState2.contentsState);
        assertNotSame(emptyVirtualUrlState, tabState2.contentsState);
        assertEquals(
                UrlConstants.CHROME_DINO_URL,
                tabState2.contentsState.getFallbackUrlForRestorationFailure());
    }

    @Test
    public void testRestoreTabStateForUrl_prefersVirtualUrlOverStaleTabStateUrl() {
        TabState tabState = new TabState();
        tabState.url = new GURL(UrlConstants.CHROME_DINO_URL);
        tabState.contentsState =
                new WebContentsState(
                        ByteBuffer.allocateDirect(4),
                        WebContentsState.CONTENTS_STATE_CURRENT_VERSION) {
                    @Override
                    public String getVirtualUrlFromState() {
                        return UrlConstants.GOOGLE_URL;
                    }
                };
        when(mStorageLoadedData.getLoadedTabStates())
                .thenReturn(new LoadedTabState[] {new LoadedTabState(1, tabState)});

        Tab tab = mock(Tab.class);
        when(tab.getUrl()).thenReturn(new GURL(UrlConstants.GOOGLE_URL));
        when(mTabCreator.createFrozenTab(
                        eq(tabState), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab);

        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ false);

        assertFalse(mRestorer.restoreTabStateForUrl(UrlConstants.CHROME_DINO_URL));
        assertTrue(mRestorer.restoreTabStateForUrl(UrlConstants.GOOGLE_URL));
        verify(mTabCreator)
                .createFrozenTab(eq(tabState), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE));
        verify(mTabCreator, never()).createNewTab(any(), anyInt(), any(), anyInt());
    }

    @Test
    public void testRestoreTabStateForUrl_ignoresUnsupportedBufferVirtualUrl() {
        stubSynthesizeWebContentsState(ByteBuffer.allocateDirect(16));

        TabState tabState = new TabState();
        tabState.url = new GURL(UrlConstants.CHROME_DINO_URL);
        tabState.contentsState =
                new WebContentsState(
                        ByteBuffer.allocateDirect(4), WebContentsState.MIN_SUPPORTED_VERSION - 1) {
                    @Override
                    public String getVirtualUrlFromState() {
                        return UrlConstants.GOOGLE_URL;
                    }
                };
        when(mStorageLoadedData.getLoadedTabStates())
                .thenReturn(new LoadedTabState[] {new LoadedTabState(1, tabState)});

        Tab tab = mock(Tab.class);
        when(tab.getUrl()).thenReturn(new GURL(UrlConstants.CHROME_DINO_URL));
        when(mTabCreator.createFrozenTab(
                        eq(tabState), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab);

        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ false);

        assertFalse(mRestorer.restoreTabStateForUrl(UrlConstants.GOOGLE_URL));
        assertTrue(mRestorer.restoreTabStateForUrl(UrlConstants.CHROME_DINO_URL));
        verify(mTabCreator)
                .createFrozenTab(eq(tabState), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE));
    }

    private void setUpBackgroundTabPool() {
        BackgroundTabPoolManager.setPoolForTesting(mBackgroundTabPool);
        when(mTabModel.getProfile()).thenReturn(mProfile);
    }

    private void stubSynthesizeWebContentsState(@Nullable ByteBuffer buffer) {
        when(mTabModel.getProfile()).thenReturn(mProfile);
        when(mWebContentsStateJni.createSingleNavigationStateAsByteBuffer(
                        any(), any(), any(), any(), anyInt(), any()))
                .thenReturn(buffer);
    }

    private LoadedTabState createLoadedTabState(int id, String url) {
        TabState tabState = new TabState();
        tabState.url = new GURL(url);
        tabState.contentsState =
                new WebContentsState(
                        ByteBuffer.allocateDirect(1),
                        WebContentsState.CONTENTS_STATE_CURRENT_VERSION) {
                    @Override
                    public String getVirtualUrlFromState() {
                        return url;
                    }
                };
        return new LoadedTabState(id, tabState);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
    public void testOnFinished_restoresRemainingBackgroundTabsAtEnd() {
        setUpBackgroundTabPool();
        when(mBackgroundTabPool.claimTabIdsWithoutPlaceholders()).thenReturn(Set.of(201));
        BackgroundPoolTab remainingTab = mock(BackgroundPoolTab.class);
        Tab restoredTab = mock(Tab.class);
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
        setUpBackgroundTabPool();
        when(mBackgroundTabPool.getAllPlaceholderTabIds()).thenReturn(Set.of(101));
        when(mBackgroundTabPool.claimTabIdsWithoutPlaceholders()).thenReturn(Set.of(201));
        BackgroundPoolTab remainingTab = mock(BackgroundPoolTab.class);
        Tab restoredTab = mock(Tab.class);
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

    @Test
    public void testStartFalse_ActiveCleanNtpPreserved_NonActiveCleanNtpSkipped() {
        stubSynthesizeWebContentsState(ByteBuffer.allocateDirect(16));
        LoadedTabState nonActiveNtp = createLoadedTabStateWithoutContents(1, UrlConstants.NTP_URL);
        LoadedTabState activeNtp = createLoadedTabStateWithoutContents(2, UrlConstants.NTP_URL);
        LoadedTabState webState = createLoadedTabStateWithoutContents(3, UrlConstants.GOOGLE_URL);
        when(mStorageLoadedData.getLoadedTabStates())
                .thenReturn(new LoadedTabState[] {nonActiveNtp, activeNtp, webState});
        when(mStorageLoadedData.getActiveTabIndex()).thenReturn(1);
        stubCreateFrozenTab(activeNtp.tabState, 2, 0, UrlConstants.NTP_URL);
        stubCreateFrozenTab(webState.tabState, 3, 1, UrlConstants.GOOGLE_URL);

        HistogramWatcher histogram =
                HistogramWatcher.newSingleRecordWatcher("Tabs.TabStateStore.FilteredTabCount", 1);
        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ false);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabCreator, never())
                .createFrozenTab(eq(nonActiveNtp.tabState), anyInt(), anyInt(), anyInt());
        verify(mTabCreator)
                .createFrozenTab(
                        eq(activeNtp.tabState), eq(2), eq(0), eq(TabLaunchType.FROM_RESTORE));
        verify(mTabCreator)
                .createFrozenTab(
                        eq(webState.tabState), eq(3), eq(1), eq(TabLaunchType.FROM_RESTORE));
        // start(false) must preserve the active NTP without stealing UI selection.
        verify(mTabModel, never()).setIndex(anyInt(), anyInt());
        verify(mDelegate, never()).onActiveTabRestored(anyBoolean());
        verify(mDelegate).onFinished(eq(false));
        histogram.assertExpected();
    }

    @Test
    public void testStartTrue_NonActiveCleanNtpBeforeActiveTab_AdjustsBatchIndex() {
        LoadedTabState nonActiveNtp = createLoadedTabStateWithoutContents(1, UrlConstants.NTP_URL);
        LoadedTabState activeState = createLoadedTabState(2, UrlConstants.GOOGLE_URL);
        LoadedTabState postWebState = createLoadedTabState(3, UrlConstants.CHROME_DINO_URL);
        when(mStorageLoadedData.getLoadedTabStates())
                .thenReturn(new LoadedTabState[] {nonActiveNtp, activeState, postWebState});
        when(mStorageLoadedData.getActiveTabIndex()).thenReturn(1);
        stubCreateFrozenTab(activeState.tabState, 2, 0, UrlConstants.GOOGLE_URL);
        stubCreateFrozenTab(postWebState.tabState, 3, 1, UrlConstants.CHROME_DINO_URL);

        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ true);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabCreator, never())
                .createFrozenTab(eq(nonActiveNtp.tabState), anyInt(), anyInt(), anyInt());
        verify(mTabCreator)
                .createFrozenTab(
                        eq(activeState.tabState), eq(2), eq(0), eq(TabLaunchType.FROM_RESTORE));
        verify(mTabCreator)
                .createFrozenTab(
                        eq(postWebState.tabState), eq(3), eq(1), eq(TabLaunchType.FROM_RESTORE));
        verify(mDelegate)
                .onDetailsRead(
                        eq(0),
                        eq(2),
                        eq(UrlConstants.GOOGLE_URL),
                        /* isStandardActiveIndex= */ eq(true),
                        /* isIncognitoActiveIndex= */ eq(false),
                        /* isIncognito= */ eq(false),
                        /* fromMerge= */ eq(false));
        verify(mDelegate)
                .onDetailsRead(
                        eq(1),
                        eq(3),
                        eq(UrlConstants.CHROME_DINO_URL),
                        /* isStandardActiveIndex= */ eq(false),
                        /* isIncognitoActiveIndex= */ eq(false),
                        /* isIncognito= */ eq(false),
                        /* fromMerge= */ eq(false));
        verify(mDelegate).onActiveTabRestored(eq(false));
        verify(mDelegate).onFinished(eq(false));
    }

    @Test
    public void testStartTrue_PreAndPostActiveTabsWithFilteredNtp_PreservesOrder() {
        LoadedTabState preWebState = createLoadedTabState(1, UrlConstants.CHROME_DINO_URL);
        LoadedTabState nonActiveNtp = createLoadedTabStateWithoutContents(2, UrlConstants.NTP_URL);
        LoadedTabState activeState = createLoadedTabState(3, UrlConstants.GOOGLE_URL);
        LoadedTabState postWebState = createLoadedTabState(4, "https://www.example.com/");
        when(mStorageLoadedData.getLoadedTabStates())
                .thenReturn(
                        new LoadedTabState[] {
                            preWebState, nonActiveNtp, activeState, postWebState,
                        });
        when(mStorageLoadedData.getActiveTabIndex()).thenReturn(2);
        stubCreateFrozenTab(activeState.tabState, 3, 0, UrlConstants.GOOGLE_URL);
        stubCreateFrozenTab(preWebState.tabState, 1, 0, UrlConstants.CHROME_DINO_URL);
        stubCreateFrozenTab(postWebState.tabState, 4, 2, "https://www.example.com/");

        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ true);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabCreator)
                .createFrozenTab(
                        eq(activeState.tabState), eq(3), eq(0), eq(TabLaunchType.FROM_RESTORE));
        verify(mTabCreator)
                .createFrozenTab(
                        eq(preWebState.tabState), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE));
        verify(mTabCreator, never())
                .createFrozenTab(eq(nonActiveNtp.tabState), anyInt(), anyInt(), anyInt());
        verify(mTabCreator)
                .createFrozenTab(
                        eq(postWebState.tabState), eq(4), eq(2), eq(TabLaunchType.FROM_RESTORE));
        verify(mDelegate).onActiveTabRestored(eq(false));
        verify(mDelegate).onFinished(eq(false));
    }

    @Test
    public void testStartFalse_ArchivedOrchestrator_PreservesCleanNtps() {
        stubSynthesizeWebContentsState(ByteBuffer.allocateDirect(16));
        mRestorer = createRestorerForOrchestrator(TabOrchestratorType.ARCHIVED);

        LoadedTabState ntpState = createLoadedTabStateWithoutContents(1, UrlConstants.NTP_URL);
        when(mStorageLoadedData.getLoadedTabStates()).thenReturn(new LoadedTabState[] {ntpState});
        when(mStorageLoadedData.getActiveTabIndex()).thenReturn(-1);
        stubCreateFrozenTab(ntpState.tabState, 1, 0, UrlConstants.NTP_URL);

        HistogramWatcher histogram =
                HistogramWatcher.newSingleRecordWatcher("Tabs.TabStateStore.FilteredTabCount", 0);
        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ false);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabCreator)
                .createFrozenTab(
                        eq(ntpState.tabState), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE));
        histogram.assertExpected();
    }

    @Test
    public void testStartFalse_HeadlessOrchestrator_SkipsCleanNtps() {
        stubSynthesizeWebContentsState(ByteBuffer.allocateDirect(16));
        mRestorer = createRestorerForOrchestrator(TabOrchestratorType.HEADLESS);

        LoadedTabState nonActiveNtp = createLoadedTabStateWithoutContents(1, UrlConstants.NTP_URL);
        LoadedTabState activeNtp = createLoadedTabStateWithoutContents(2, UrlConstants.NTP_URL);
        LoadedTabState webState = createLoadedTabStateWithoutContents(3, UrlConstants.GOOGLE_URL);
        when(mStorageLoadedData.getLoadedTabStates())
                .thenReturn(new LoadedTabState[] {nonActiveNtp, activeNtp, webState});
        when(mStorageLoadedData.getActiveTabIndex()).thenReturn(1);
        stubCreateFrozenTab(activeNtp.tabState, 2, 0, UrlConstants.NTP_URL);
        stubCreateFrozenTab(webState.tabState, 3, 1, UrlConstants.GOOGLE_URL);

        HistogramWatcher histogram =
                HistogramWatcher.newSingleRecordWatcher("Tabs.TabStateStore.FilteredTabCount", 1);
        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ false);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabCreator, never())
                .createFrozenTab(eq(nonActiveNtp.tabState), anyInt(), anyInt(), anyInt());
        verify(mTabCreator)
                .createFrozenTab(
                        eq(activeNtp.tabState), eq(2), eq(0), eq(TabLaunchType.FROM_RESTORE));
        verify(mTabCreator)
                .createFrozenTab(
                        eq(webState.tabState), eq(3), eq(1), eq(TabLaunchType.FROM_RESTORE));
        histogram.assertExpected();
    }

    @Test
    public void testStartFalse_NavigableAndWebUiAndCleanNtpFiltering() {
        stubSynthesizeWebContentsState(ByteBuffer.allocateDirect(16));
        LoadedTabState navigableNtp =
                createLoadedTabStateWithEntryCount(1, UrlConstants.NTP_URL, /* entryCount= */ 2);
        LoadedTabState webUiNtp =
                createLoadedTabStateWithoutContents(2, UrlConstants.NTP_NON_NATIVE_URL);
        LoadedTabState singleEntryCleanNtp =
                createLoadedTabStateWithEntryCount(3, UrlConstants.NTP_URL, /* entryCount= */ 1);
        LoadedTabState activeWebTab = createLoadedTabState(4, UrlConstants.GOOGLE_URL);
        when(mStorageLoadedData.getLoadedTabStates())
                .thenReturn(
                        new LoadedTabState[] {
                            navigableNtp, webUiNtp, singleEntryCleanNtp, activeWebTab,
                        });
        when(mStorageLoadedData.getActiveTabIndex()).thenReturn(3);
        stubCreateFrozenTab(navigableNtp.tabState, 1, 0, UrlConstants.NTP_URL);
        stubCreateFrozenTab(webUiNtp.tabState, 2, 1, UrlConstants.NTP_NON_NATIVE_URL);
        stubCreateFrozenTab(activeWebTab.tabState, 4, 2, UrlConstants.GOOGLE_URL);

        HistogramWatcher histogram =
                HistogramWatcher.newSingleRecordWatcher("Tabs.TabStateStore.FilteredTabCount", 1);
        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ false);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabCreator)
                .createFrozenTab(
                        eq(navigableNtp.tabState), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE));
        verify(mTabCreator)
                .createFrozenTab(
                        eq(webUiNtp.tabState), eq(2), eq(1), eq(TabLaunchType.FROM_RESTORE));
        verify(mTabCreator, never())
                .createFrozenTab(eq(singleEntryCleanNtp.tabState), anyInt(), anyInt(), anyInt());
        verify(mTabCreator)
                .createFrozenTab(
                        eq(activeWebTab.tabState), eq(4), eq(2), eq(TabLaunchType.FROM_RESTORE));
        histogram.assertExpected();
    }

    @Test
    public void testRestoreTabStateForId_CleanNonActiveNtpNotSkippedWhenRequested() {
        stubSynthesizeWebContentsState(ByteBuffer.allocateDirect(16));
        LoadedTabState cleanNtp = createLoadedTabStateWithoutContents(1, UrlConstants.NTP_URL);
        LoadedTabState webState = createLoadedTabState(2, UrlConstants.GOOGLE_URL);
        when(mStorageLoadedData.getLoadedTabStates())
                .thenReturn(new LoadedTabState[] {cleanNtp, webState});
        when(mStorageLoadedData.getActiveTabIndex()).thenReturn(1);
        stubCreateFrozenTab(cleanNtp.tabState, 1, 0, UrlConstants.NTP_URL);
        stubCreateFrozenTab(webState.tabState, 2, 1, UrlConstants.GOOGLE_URL);

        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ false);
        assertTrue(mRestorer.restoreTabStateForId(1));
        assertFalse(mRestorer.restoreTabStateForId(1));
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabCreator, times(1))
                .createFrozenTab(
                        eq(cleanNtp.tabState), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE));
        verify(mTabCreator, times(1))
                .createFrozenTab(
                        eq(webState.tabState), eq(2), eq(1), eq(TabLaunchType.FROM_RESTORE));
    }

    private TabRestorer createRestorer(boolean incognito, boolean isAuthoritative) {
        return new TabRestorer(
                TabOrchestratorType.TABBED,
                incognito,
                mDelegate,
                mTabCreator,
                () -> mBatch,
                mTabModelSelector,
                /* isFromRecreating= */ false,
                isAuthoritative);
    }

    private TabState restoreSingleNonActiveTab(
            int tabId, @Nullable WebContentsState contentsState) {
        TabState tabState = new TabState();
        tabState.url = new GURL(UrlConstants.GOOGLE_URL);
        tabState.contentsState = contentsState;

        Tab tab = mock(Tab.class);
        when(tab.getUrl()).thenReturn(new GURL(UrlConstants.GOOGLE_URL));
        when(mTabCreator.createFrozenTab(
                        eq(tabState), eq(tabId), eq(0), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab);

        when(mStorageLoadedData.getLoadedTabStates())
                .thenReturn(new LoadedTabState[] {new LoadedTabState(tabId, tabState)});
        mRestorer.onDataLoaded(mStorageLoadedData);
        mRestorer.start(/* restoreActiveTabImmediately= */ false);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        return tabState;
    }

    private TabRestorer createRestorerForOrchestrator(@TabOrchestratorType int orchestratorType) {
        return new TabRestorer(
                orchestratorType,
                /* incognito= */ false,
                mDelegate,
                mTabCreator,
                () -> mBatch,
                mTabModelSelector,
                /* isFromRecreating= */ false,
                /* isAuthoritative= */ true);
    }

    private static LoadedTabState createLoadedTabStateWithoutContents(@TabId int id, String url) {
        TabState tabState = new TabState();
        tabState.url = new GURL(url);
        return new LoadedTabState(id, tabState);
    }

    private LoadedTabState createLoadedTabStateWithEntryCount(
            @TabId int id, String url, int entryCount) {
        TabState tabState = new TabState();
        tabState.url = new GURL(url);
        ByteBuffer buffer = ByteBuffer.allocateDirect(1);
        when(mWebContentsStateJni.getMetadata(same(buffer), anyInt()))
                .thenReturn(
                        new WebContentsStateMetadata(
                                "New Tab", url, /* isOffTheRecord= */ false, entryCount));
        tabState.contentsState =
                new WebContentsState(buffer, WebContentsState.CONTENTS_STATE_CURRENT_VERSION);
        return new LoadedTabState(id, tabState);
    }

    private void stubCreateFrozenTab(TabState tabState, @TabId int tabId, int index, String url) {
        Tab tab = mock(Tab.class);
        when(tab.getUrl()).thenReturn(new GURL(url));
        when(mTabCreator.createFrozenTab(
                        eq(tabState), eq(tabId), eq(index), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab);
    }
}
