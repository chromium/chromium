// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.tabmodel;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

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
import org.mockito.quality.Strictness;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.app.tabmodel.ArchivedTabModelOrchestrator.LeaseReason;
import org.chromium.chrome.browser.app.tabmodel.TabStateStore.TabStateStoreCleaner;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileTokenProvider;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabArchiveSettings;
import org.chromium.chrome.browser.tab.TabStateStorageService;
import org.chromium.chrome.browser.tab.TabStateStorageServiceFactory;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabmodel.PersistentStoreMigrationManager.StoreType;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorBase;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorObserver;
import org.chromium.chrome.browser.tabmodel.TabPersistentStoreImpl.TabPersistentStoreImplCleaner;
import org.chromium.chrome.browser.tabmodel.TabbedModeTabPersistencePolicy;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;

import java.util.Collections;
import java.util.List;
import java.util.Set;

/** Unit tests for {@link PersistentStoreCleaner}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures({
    ChromeFeatureList.TAB_STORAGE_SQLITE_PROTOTYPE,
    ChromeFeatureList.SCHEDULE_WINDOW_CLEANING
})
public class PersistentStoreCleanerUnitTest {
    private static final int ARCHIVED_TAB_ID = 10;
    private static final int TAB_ID = 11;
    private static final int CUSTOM_TAB_ID = 12;

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private TabModelOrchestrator mOrchestrator;
    @Mock private TabModelSelectorBase mSelector;
    @Mock private TabModel mTabModel;
    @Mock private Profile mProfile;
    @Mock private TabPersistentStoreImplCleaner mLegacyStoreCleaner;
    @Mock private TabStateStoreCleaner mTabStateStoreCleaner;
    @Mock private ArchivedTabModelOrchestrator mArchivedTabModelOrchestrator;
    @Mock private Destroyable mLease;

    @Mock private TabContentManager mTabContentManager;
    @Mock private TabContentManager mSecondTabContentManager;
    @Mock private TabContentManager mDestroyedTabContentManager;
    @Mock private TabWindowManager mTabWindowManager;
    @Mock private TabModelSelector mArchivedTabModelSelector;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TabModelSelector mCustomTabModelSelector;
    @Mock private TabModel mArchivedTabModel;
    @Mock private Tab mArchivedTab;
    @Mock private Tab mTab;
    @Mock private TabModel mCustomTabModel;
    @Mock private Tab mCustomTab;
    @Mock private TabStateStorageService mTabStateStorageService;
    @Mock private TabbedModeTabPersistencePolicy mPersistencePolicy;

    @Captor private ArgumentCaptor<TabWindowManager.Observer> mObserverCaptor;
    @Captor private ArgumentCaptor<TabModelSelectorObserver> mSelectorObserverCaptor;
    @Captor private ArgumentCaptor<int[]> mTabIdsCaptor;
    @Captor private ArgumentCaptor<List<String>> mWindowTagsCaptor;

    private PersistentStoreCleaner mCleaner;

    @Before
    public void setUp() {
        lenient().when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        lenient().when(mProfile.getBaseName()).thenReturn("Default");
        ArchivedTabModelOrchestrator.setInstanceForTesting(mArchivedTabModelOrchestrator);

        mCleaner =
                PersistentStoreCleaner.createForTesting(
                        mProfile, mTabStateStoreCleaner, mLegacyStoreCleaner, mPersistencePolicy);

        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);
        TabStateStorageServiceFactory.setForTesting(mTabStateStorageService);
    }

    private void stubArchivedTabsLease() {
        when(mArchivedTabModelOrchestrator.acquireLease(anyInt())).thenReturn(mLease);
    }

    private void stubArchivedSelector() {
        when(mTabWindowManager.getArchivedTabModelSelector()).thenReturn(mArchivedTabModelSelector);
        when(mArchivedTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mArchivedTabModelSelector.getModels())
                .thenReturn(Collections.singletonList(mArchivedTabModel));
        when(mArchivedTabModel.iterator())
                .thenReturn(Collections.singletonList(mArchivedTab).iterator());
        when(mArchivedTab.getId()).thenReturn(ARCHIVED_TAB_ID);
    }

    private void stubRegularSelector() {
        when(mTabWindowManager.getAllTabModelSelectors())
                .thenReturn(Collections.singletonList(mTabModelSelector));
        when(mTabWindowManager.getWindowIdForSelector(mTabModelSelector)).thenReturn(1);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mTabModelSelector.getModels()).thenReturn(Collections.singletonList(mTabModel));
        when(mTabModel.iterator()).thenReturn(Collections.singletonList(mTab).iterator());
        when(mTab.getId()).thenReturn(TAB_ID);
    }

    private void stubCustomTabSelector(int taskId) {
        when(mTabWindowManager.getCustomTabsTabModelSelectors())
                .thenReturn(Collections.singletonList(mCustomTabModelSelector));
        when(mTabWindowManager.getTaskIdForCustomTab(mCustomTabModelSelector)).thenReturn(taskId);
        when(mCustomTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mCustomTabModelSelector.getModels())
                .thenReturn(Collections.singletonList(mCustomTabModel));
        when(mCustomTabModel.iterator())
                .thenReturn(Collections.singletonList(mCustomTab).iterator());
        when(mCustomTab.getId()).thenReturn(CUSTOM_TAB_ID);
    }

    private void stubAllSelectors() {
        stubArchivedSelector();
        stubRegularSelector();
        stubCustomTabSelector(/* taskId= */ 2);
    }

    @After
    public void tearDown() {
        ArchivedTabModelOrchestrator.setInstanceForTesting(null);
        TabWindowManagerSingleton.resetTabModelSelectorFactoryForTesting();
    }

    @Test
    public void testScheduleCleanUnusedData_AllInitialized() {
        stubArchivedTabsLease();
        stubAllSelectors();
        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(true);

        mCleaner.scheduleCleanUnusedData(mTabContentManager);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabContentManager).removeAllTabThumbnailsExceptForIds(mTabIdsCaptor.capture());
        assertArrayEquals(
                new int[] {ARCHIVED_TAB_ID, TAB_ID, CUSTOM_TAB_ID}, mTabIdsCaptor.getValue());

        verify(mTabStateStorageService).clearAllWindowsExcept(mWindowTagsCaptor.capture());
        List<String> windowTags = mWindowTagsCaptor.getValue();
        assertArrayEquals(
                new String[] {TabWindowManager.ARCHIVED_WINDOW_TAG, "1", "Custom_2"},
                windowTags.toArray());
    }

    @Test
    public void testScheduleCleanUnusedData_NotAllInitialized() {
        stubArchivedTabsLease();
        stubAllSelectors();
        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(false);

        mCleaner.scheduleCleanUnusedData(mTabContentManager);
        assertNull(mCleaner.getArchivedTabsLeaseForTesting());
        verify(mArchivedTabModelOrchestrator, never()).acquireLease(anyInt());

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabContentManager, never()).removeAllTabThumbnailsExceptForIds(any());
        verify(mTabStateStorageService, never()).clearAllWindowsExcept(any());

        verify(mTabWindowManager).addObserver(mObserverCaptor.capture());
        TabWindowManager.Observer observer = mObserverCaptor.getValue();
        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(true);
        observer.onAllTabModelStateInitialized();

        assertNotNull(mCleaner.getArchivedTabsLeaseForTesting());
        verify(mArchivedTabModelOrchestrator)
                .acquireLease(eq(LeaseReason.PERSISTENT_STORE_CLEANER));

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabContentManager).removeAllTabThumbnailsExceptForIds(mTabIdsCaptor.capture());
        assertArrayEquals(
                new int[] {ARCHIVED_TAB_ID, TAB_ID, CUSTOM_TAB_ID}, mTabIdsCaptor.getValue());

        verify(mTabStateStorageService).clearAllWindowsExcept(mWindowTagsCaptor.capture());
        List<String> windowTags = mWindowTagsCaptor.getValue();
        assertArrayEquals(
                new String[] {TabWindowManager.ARCHIVED_WINDOW_TAG, "1", "Custom_2"},
                windowTags.toArray());

        verify(mLease).destroy();
        verify(mTabWindowManager).removeObserver(observer);
        assertNull(mCleaner.getArchivedTabsLeaseForTesting());
        assertFalse(mCleaner.hasUnusedDataDepsForTesting());
    }

    @Test
    public void testCleanUnusedDeps_RemovesTabWindowManagerObserver() {
        stubArchivedTabsLease();
        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(false);

        mCleaner.scheduleCleanUnusedData(mTabContentManager);
        assertNull(mCleaner.getArchivedTabsLeaseForTesting());

        verify(mTabWindowManager).addObserver(mObserverCaptor.capture());
        TabWindowManager.Observer observer = mObserverCaptor.getValue();

        when(mTabContentManager.isDestroyed()).thenReturn(true);
        observer.onAllTabModelStateInitialized();

        assertNotNull(mCleaner.getArchivedTabsLeaseForTesting());
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabWindowManager).removeObserver(observer);
        verify(mLease).destroy();
        assertNull(mCleaner.getArchivedTabsLeaseForTesting());
        assertFalse(mCleaner.hasUnusedDataDepsForTesting());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.TAB_STORAGE_SQLITE_PROTOTYPE)
    public void testScheduleCleanUnusedData_TabStorageDisabled() {
        stubArchivedTabsLease();
        stubAllSelectors();
        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(true);

        mCleaner.scheduleCleanUnusedData(mTabContentManager);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabContentManager).removeAllTabThumbnailsExceptForIds(mTabIdsCaptor.capture());
        assertArrayEquals(
                new int[] {ARCHIVED_TAB_ID, TAB_ID, CUSTOM_TAB_ID}, mTabIdsCaptor.getValue());

        verify(mTabStateStorageService, never()).clearAllWindowsExcept(any());
    }

    @Test
    public void testCleanUnusedWindows_ManagerDestroyed() {
        stubArchivedTabsLease();
        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(true);
        when(mTabContentManager.isDestroyed()).thenReturn(true);

        mCleaner.scheduleCleanUnusedData(mTabContentManager);
        assertNotNull(mCleaner.getArchivedTabsLeaseForTesting());
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabContentManager, never()).removeAllTabThumbnailsExceptForIds(any());
        verify(mLease).destroy();
        assertNull(mCleaner.getArchivedTabsLeaseForTesting());
    }

    @Test
    public void testCleanUnusedWindows_ArchivedSelectorNull() {
        stubArchivedTabsLease();
        stubRegularSelector();
        stubCustomTabSelector(/* taskId= */ 2);
        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(true);
        when(mTabWindowManager.getArchivedTabModelSelector()).thenReturn(null);
        when(mTabWindowManager.getArchivedTabIdSnapshot()).thenReturn(null);

        mCleaner.scheduleCleanUnusedData(mTabContentManager);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabContentManager, never()).removeAllTabThumbnailsExceptForIds(any());

        verify(mTabStateStorageService).clearAllWindowsExcept(mWindowTagsCaptor.capture());
        List<String> windowTags = mWindowTagsCaptor.getValue();
        assertArrayEquals(
                new String[] {TabWindowManager.ARCHIVED_WINDOW_TAG, "1", "Custom_2"},
                windowTags.toArray());
        verify(mLease).destroy();
        assertNull(mCleaner.getArchivedTabsLeaseForTesting());
    }

    @Test
    public void testCleanUnusedWindows_SelectorsNotInitialized_RetainsLeaseUntilInit() {
        stubArchivedTabsLease();
        stubArchivedSelector();
        stubCustomTabSelector(/* taskId= */ 2);
        when(mTabWindowManager.getAllTabModelSelectors())
                .thenReturn(Collections.singletonList(mTabModelSelector));
        when(mTabWindowManager.getWindowIdForSelector(mTabModelSelector)).thenReturn(1);
        when(mTabModelSelector.getModels()).thenReturn(Collections.singletonList(mTabModel));
        when(mTabModel.iterator()).thenReturn(Collections.singletonList(mTab).iterator());
        when(mTab.getId()).thenReturn(TAB_ID);
        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(true);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(false);

        mCleaner.scheduleCleanUnusedData(mTabContentManager);
        assertNotNull(mCleaner.getArchivedTabsLeaseForTesting());
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabContentManager, never()).removeAllTabThumbnailsExceptForIds(any());
        verify(mLease, never()).destroy();
        assertNotNull(mCleaner.getArchivedTabsLeaseForTesting());

        // Verify observer was registered on the uninitialized selector.
        verify(mTabModelSelector, atLeastOnce()).addObserver(mSelectorObserverCaptor.capture());

        // Now initialize the selector and notify observer.
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        for (TabModelSelectorObserver observer : mSelectorObserverCaptor.getAllValues()) {
            observer.onTabStateInitialized();
        }
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabContentManager).removeAllTabThumbnailsExceptForIds(any());
        verify(mLease).destroy();
        assertNull(mCleaner.getArchivedTabsLeaseForTesting());
    }

    @Test
    public void testCleanUnusedWindows_SelectorDestroyedBeforeInit_AbortsAndReleasesLease() {
        stubArchivedTabsLease();
        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(true);
        when(mTabWindowManager.getArchivedTabModelSelector()).thenReturn(null);
        when(mTabWindowManager.getAllTabModelSelectors())
                .thenReturn(Collections.singletonList(mTabModelSelector));
        when(mTabWindowManager.getWindowIdForSelector(mTabModelSelector)).thenReturn(1);
        when(mTabWindowManager.getCustomTabsTabModelSelectors())
                .thenReturn(Collections.emptyList());
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(false);

        mCleaner.scheduleCleanUnusedData(mTabContentManager);
        assertNotNull(mCleaner.getArchivedTabsLeaseForTesting());
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabModelSelector, atLeastOnce()).addObserver(mSelectorObserverCaptor.capture());
        when(mTabWindowManager.getAllTabModelSelectors()).thenReturn(Collections.emptyList());
        for (TabModelSelectorObserver observer : mSelectorObserverCaptor.getAllValues()) {
            observer.onDestroyed();
        }
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabContentManager, never()).removeAllTabThumbnailsExceptForIds(any());
        verify(mTabStateStorageService, never()).clearAllWindowsExcept(any());
        assertNull(mCleaner.getArchivedTabsLeaseForTesting());
        assertFalse(mCleaner.hasUnusedDataDepsForTesting());
        verify(mLease).destroy();
    }

    @Test
    public void
            testCleanUnusedWindows_SelectorDestroyedBeforeInit_OtherSelectorsRemain_ProceedsWithCleanup() {
        stubArchivedTabsLease();
        stubArchivedSelector();
        stubCustomTabSelector(/* taskId= */ 2);
        when(mTabWindowManager.getAllTabModelSelectors())
                .thenReturn(Collections.singletonList(mTabModelSelector));
        when(mTabWindowManager.getWindowIdForSelector(mTabModelSelector)).thenReturn(1);
        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(true);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(false);

        mCleaner.scheduleCleanUnusedData(mTabContentManager);
        assertNotNull(mCleaner.getArchivedTabsLeaseForTesting());
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabContentManager, never()).removeAllTabThumbnailsExceptForIds(any());
        verify(mLease, never()).destroy();

        verify(mTabModelSelector, atLeastOnce()).addObserver(mSelectorObserverCaptor.capture());
        when(mTabWindowManager.getAllTabModelSelectors()).thenReturn(Collections.emptyList());
        for (TabModelSelectorObserver observer : mSelectorObserverCaptor.getAllValues()) {
            observer.onDestroyed();
        }
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabContentManager).removeAllTabThumbnailsExceptForIds(mTabIdsCaptor.capture());
        assertArrayEquals(new int[] {ARCHIVED_TAB_ID, CUSTOM_TAB_ID}, mTabIdsCaptor.getValue());

        verify(mTabStateStorageService).clearAllWindowsExcept(mWindowTagsCaptor.capture());
        List<String> windowTags = mWindowTagsCaptor.getValue();
        assertArrayEquals(
                new String[] {TabWindowManager.ARCHIVED_WINDOW_TAG, "Custom_2"},
                windowTags.toArray());

        assertNull(mCleaner.getArchivedTabsLeaseForTesting());
        assertFalse(mCleaner.hasUnusedDataDepsForTesting());
        verify(mLease).destroy();
    }

    @Test
    public void testScheduleCleanUnusedData_ZeroArchivedTabs_NotInstantiated() {
        ArchivedTabModelOrchestrator.setInstanceForTesting(/* instance= */ null);
        TabArchiveSettings.getInstance().setArchivedTabCount(/* count= */ 0);
        stubAllSelectors();
        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(true);

        mCleaner.scheduleCleanUnusedData(mTabContentManager);
        assertNull(mCleaner.getArchivedTabsLeaseForTesting());

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabContentManager).removeAllTabThumbnailsExceptForIds(mTabIdsCaptor.capture());
        assertArrayEquals(
                new int[] {ARCHIVED_TAB_ID, TAB_ID, CUSTOM_TAB_ID}, mTabIdsCaptor.getValue());

        verify(mTabStateStorageService).clearAllWindowsExcept(mWindowTagsCaptor.capture());
        List<String> windowTags = mWindowTagsCaptor.getValue();
        assertArrayEquals(
                new String[] {TabWindowManager.ARCHIVED_WINDOW_TAG, "1", "Custom_2"},
                windowTags.toArray());
        assertNull(mCleaner.getArchivedTabsLeaseForTesting());
    }

    @Test
    public void
            testScheduleCleanUnusedData_UnsetArchivedTabCount_ArchivedSelectorNull_SkipsThumbnailCleanup() {
        ArchivedTabModelOrchestrator.setInstanceForTesting(/* instance= */ null);
        TabArchiveSettings.getInstance().resetSettingsForTesting();
        stubRegularSelector();
        stubCustomTabSelector(/* taskId= */ 2);
        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(true);
        when(mTabWindowManager.getArchivedTabModelSelector()).thenReturn(null);
        when(mTabWindowManager.getArchivedTabIdSnapshot()).thenReturn(null);

        mCleaner.scheduleCleanUnusedData(mTabContentManager);
        assertNull(mCleaner.getArchivedTabsLeaseForTesting());

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabContentManager, never()).removeAllTabThumbnailsExceptForIds(any());
        verify(mTabStateStorageService).clearAllWindowsExcept(mWindowTagsCaptor.capture());
        List<String> windowTags = mWindowTagsCaptor.getValue();
        assertArrayEquals(
                new String[] {TabWindowManager.ARCHIVED_WINDOW_TAG, "1", "Custom_2"},
                windowTags.toArray());
    }

    @Test
    public void testScheduleCleanUnusedData_HasArchivedTabs_AcquiresAndReleasesLease() {
        ArchivedTabModelOrchestrator.setInstanceForTesting(mArchivedTabModelOrchestrator);
        stubArchivedTabsLease();
        stubAllSelectors();
        TabArchiveSettings.getInstance().setArchivedTabCount(/* count= */ 3);
        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(true);

        mCleaner.scheduleCleanUnusedData(mTabContentManager);
        verify(mArchivedTabModelOrchestrator)
                .acquireLease(eq(LeaseReason.PERSISTENT_STORE_CLEANER));
        assertNotNull(mCleaner.getArchivedTabsLeaseForTesting());

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mLease).destroy();
        assertNull(mCleaner.getArchivedTabsLeaseForTesting());
    }

    @Test
    public void
            testScheduleCleanUnusedData_InstantiatedLater_AcquiresLeaseInMaybeCleanUnusedWindows() {
        ArchivedTabModelOrchestrator.setInstanceForTesting(/* instance= */ null);
        stubArchivedTabsLease();
        stubAllSelectors();
        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(false);

        mCleaner.scheduleCleanUnusedData(mTabContentManager);
        assertNull(mCleaner.getArchivedTabsLeaseForTesting());

        ArchivedTabModelOrchestrator.setInstanceForTesting(mArchivedTabModelOrchestrator);
        verify(mTabWindowManager).addObserver(mObserverCaptor.capture());
        TabWindowManager.Observer observer = mObserverCaptor.getValue();
        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(true);
        observer.onAllTabModelStateInitialized();

        assertNotNull(mCleaner.getArchivedTabsLeaseForTesting());
        verify(mArchivedTabModelOrchestrator)
                .acquireLease(eq(LeaseReason.PERSISTENT_STORE_CLEANER));

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mLease).destroy();
        verify(mTabWindowManager).removeObserver(observer);
        assertNull(mCleaner.getArchivedTabsLeaseForTesting());
        assertFalse(mCleaner.hasUnusedDataDepsForTesting());
    }

    @Test
    public void
            testScheduleCleanUnusedData_HasArchivedTabs_ArchivedSelectorNull_SkipsThumbnailCleanup() {
        ArchivedTabModelOrchestrator.setInstanceForTesting(mArchivedTabModelOrchestrator);
        stubArchivedTabsLease();
        stubRegularSelector();
        stubCustomTabSelector(/* taskId= */ 2);
        TabArchiveSettings.getInstance().setArchivedTabCount(/* count= */ 3);
        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(true);
        when(mTabWindowManager.getArchivedTabModelSelector()).thenReturn(null);
        when(mTabWindowManager.getArchivedTabIdSnapshot()).thenReturn(null);

        mCleaner.scheduleCleanUnusedData(mTabContentManager);
        assertNotNull(mCleaner.getArchivedTabsLeaseForTesting());

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabContentManager, never()).removeAllTabThumbnailsExceptForIds(any());
        verify(mTabStateStorageService).clearAllWindowsExcept(mWindowTagsCaptor.capture());
        List<String> windowTags = mWindowTagsCaptor.getValue();
        assertArrayEquals(
                new String[] {TabWindowManager.ARCHIVED_WINDOW_TAG, "1", "Custom_2"},
                windowTags.toArray());
        verify(mLease).destroy();
        assertNull(mCleaner.getArchivedTabsLeaseForTesting());
    }

    @Test
    public void testCleanUnusedWindows_EmptySelectors_AbortsWithoutDeletingData() {
        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(true);
        when(mTabWindowManager.getAllTabModelSelectors()).thenReturn(Collections.emptyList());
        when(mTabWindowManager.getCustomTabsTabModelSelectors())
                .thenReturn(Collections.emptyList());

        mCleaner.scheduleCleanUnusedData(mTabContentManager);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabWindowManager, never()).getArchivedTabModelSelector();
        verify(mTabContentManager, never()).removeAllTabThumbnailsExceptForIds(any());
        verify(mTabStateStorageService, never()).clearAllWindowsExcept(any());
        assertFalse(mCleaner.hasUnusedDataDepsForTesting());
    }

    @Test
    public void testCleanUnusedWindows_OnlyArchivedSelector_AbortsWithoutDeletingData() {
        stubArchivedTabsLease();
        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(true);
        when(mTabWindowManager.getAllTabModelSelectors()).thenReturn(Collections.emptyList());
        when(mTabWindowManager.getCustomTabsTabModelSelectors())
                .thenReturn(Collections.emptyList());

        mCleaner.scheduleCleanUnusedData(mTabContentManager);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabWindowManager, never()).getArchivedTabModelSelector();
        verify(mTabContentManager, never()).removeAllTabThumbnailsExceptForIds(any());
        verify(mTabStateStorageService, never()).clearAllWindowsExcept(any());
        verify(mLease).destroy();
        assertNull(mCleaner.getArchivedTabsLeaseForTesting());
        assertFalse(mCleaner.hasUnusedDataDepsForTesting());
    }

    @Test
    public void testCleanWindow_BothStoresActive() {
        when(mOrchestrator.getAuthoritativeStoreType()).thenReturn(StoreType.LEGACY);
        when(mOrchestrator.getShadowStoreType()).thenReturn(StoreType.TAB_STATE_STORE);

        mCleaner.cleanWindowForUnavailableStores(1, mOrchestrator);

        verify(mLegacyStoreCleaner, never()).cleanupStateFile(anyInt(), any(), any(), any());
        verify(mTabStateStoreCleaner, never()).cleanupStateFile(anyInt(), any());
    }

    @Test
    public void testCleanWindow_LegacyOnly() {
        when(mOrchestrator.getTabModelSelector()).thenReturn(mSelector);
        when(mOrchestrator.getAuthoritativeStoreType()).thenReturn(StoreType.LEGACY);
        when(mOrchestrator.getShadowStoreType()).thenReturn(StoreType.INVALID);

        mCleaner.cleanWindowForUnavailableStores(1, mOrchestrator);

        verify(mLegacyStoreCleaner, never()).cleanupStateFile(anyInt(), any(), any(), any());
        verify(mTabStateStoreCleaner).cleanupStateFile(eq(1), eq(mProfile));
    }

    @Test
    public void testCleanWindow_TabStateStoreOnly() {
        when(mOrchestrator.getAuthoritativeStoreType()).thenReturn(StoreType.TAB_STATE_STORE);
        when(mOrchestrator.getShadowStoreType()).thenReturn(StoreType.INVALID);

        mCleaner.cleanWindowForUnavailableStores(1, mOrchestrator);

        verify(mLegacyStoreCleaner).cleanupStateFile(eq(1), any(), any(), any());
        verify(mTabStateStoreCleaner, never()).cleanupStateFile(anyInt(), any());
    }

    @Test
    public void testClearState_BothStoresActive() {
        when(mOrchestrator.getAuthoritativeStoreType()).thenReturn(StoreType.LEGACY);
        when(mOrchestrator.getShadowStoreType()).thenReturn(StoreType.TAB_STATE_STORE);

        mCleaner.clearState(mOrchestrator);

        verify(mLegacyStoreCleaner, never()).clearState(any(), any(), any());
        verify(mTabStateStoreCleaner, never()).clearState(any());
    }

    @Test
    public void testClearState_NeitherStoreActive() {
        stubDefaultProfileToken();
        when(mOrchestrator.getTabModelSelector()).thenReturn(mSelector);
        when(mOrchestrator.getAuthoritativeStoreType()).thenReturn(StoreType.INVALID);
        when(mOrchestrator.getShadowStoreType()).thenReturn(StoreType.INVALID);

        mCleaner.clearState(mOrchestrator);

        verify(mLegacyStoreCleaner)
                .clearState(eq(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN), any(), any());
        verify(mTabStateStoreCleaner).clearState(eq(mProfile));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.TAB_STORAGE_SQLITE_PROTOTYPE)
    public void testCleanWindow_TabStateStoreDisabled() {
        when(mOrchestrator.getAuthoritativeStoreType()).thenReturn(StoreType.INVALID);
        when(mOrchestrator.getShadowStoreType()).thenReturn(StoreType.INVALID);

        mCleaner.cleanWindowForUnavailableStores(1, mOrchestrator);

        verify(mLegacyStoreCleaner).cleanupStateFile(eq(1), any(), any(), any());
        verify(mTabStateStoreCleaner, never()).cleanupStateFile(anyInt(), any());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.TAB_STORAGE_SQLITE_PROTOTYPE)
    public void testClearState_TabStateStoreDisabled() {
        stubDefaultProfileToken();
        when(mOrchestrator.getAuthoritativeStoreType()).thenReturn(StoreType.INVALID);
        when(mOrchestrator.getShadowStoreType()).thenReturn(StoreType.INVALID);

        mCleaner.clearState(mOrchestrator);

        verify(mLegacyStoreCleaner)
                .clearState(eq(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN), any(), any());
        verify(mTabStateStoreCleaner, never()).clearState(any());
    }

    @Test
    public void testClearState_TabStateStoreOnly() {
        stubDefaultProfileToken();
        when(mOrchestrator.getAuthoritativeStoreType()).thenReturn(StoreType.TAB_STATE_STORE);
        when(mOrchestrator.getShadowStoreType()).thenReturn(StoreType.INVALID);

        mCleaner.clearState(mOrchestrator);

        verify(mLegacyStoreCleaner)
                .clearState(eq(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN), any(), any());
        verify(mTabStateStoreCleaner, never()).clearState(any());
    }

    @Test
    public void testRemoveTabContentManager_RemovesOnlyManager_CleansUnusedDeps() {
        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(false);

        mCleaner.scheduleCleanUnusedData(mTabContentManager);
        assertTrue(mCleaner.hasUnusedDataDepsForTesting());

        verify(mTabWindowManager).addObserver(mObserverCaptor.capture());
        TabWindowManager.Observer observer = mObserverCaptor.getValue();

        mCleaner.removeTabContentManager(mTabContentManager);
        assertFalse(mCleaner.hasUnusedDataDepsForTesting());
        verify(mTabWindowManager).removeObserver(observer);
    }

    @Test
    public void testRemoveTabContentManager_MultipleManagers() {
        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(false);

        mCleaner.scheduleCleanUnusedData(mTabContentManager);
        mCleaner.scheduleCleanUnusedData(mSecondTabContentManager);
        assertTrue(mCleaner.hasUnusedDataDepsForTesting());

        mCleaner.removeTabContentManager(mTabContentManager);
        assertTrue(mCleaner.hasUnusedDataDepsForTesting());

        mCleaner.removeTabContentManager(mSecondTabContentManager);
        assertFalse(mCleaner.hasUnusedDataDepsForTesting());
    }

    @Test
    public void testScheduleCleanUnusedData_PrunesDestroyedManagers() {
        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(false);
        when(mDestroyedTabContentManager.isDestroyed()).thenReturn(true);

        mCleaner.scheduleCleanUnusedData(mDestroyedTabContentManager);
        mCleaner.scheduleCleanUnusedData(mTabContentManager);
        assertTrue(mCleaner.hasUnusedDataDepsForTesting());

        mCleaner.removeTabContentManager(mTabContentManager);
        assertFalse(mCleaner.hasUnusedDataDepsForTesting());
    }

    @Test
    public void testCleanUnusedWindows_IgnoresStaleDepsAfterRemove() {
        stubArchivedTabsLease();
        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(true);

        mCleaner.scheduleCleanUnusedData(mTabContentManager);
        assertTrue(mCleaner.hasUnusedDataDepsForTesting());

        mCleaner.removeTabContentManager(mTabContentManager);
        assertFalse(mCleaner.hasUnusedDataDepsForTesting());

        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(false);
        mCleaner.scheduleCleanUnusedData(mSecondTabContentManager);
        assertTrue(mCleaner.hasUnusedDataDepsForTesting());

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        assertTrue(mCleaner.hasUnusedDataDepsForTesting());
    }

    @Test
    public void testRemoveTabContentManager_RemovesSelectorObserverAndIgnoresStaleCallback() {
        stubArchivedTabsLease();
        when(mTabWindowManager.getAllTabModelSelectors())
                .thenReturn(Collections.singletonList(mTabModelSelector));
        when(mTabWindowManager.getWindowIdForSelector(mTabModelSelector)).thenReturn(1);
        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(true);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(false);

        mCleaner.scheduleCleanUnusedData(mTabContentManager);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabModelSelector).addObserver(mSelectorObserverCaptor.capture());
        TabModelSelectorObserver staleObserver = mSelectorObserverCaptor.getValue();

        mCleaner.removeTabContentManager(mTabContentManager);
        assertFalse(mCleaner.hasUnusedDataDepsForTesting());
        verify(mTabModelSelector).removeObserver(staleObserver);

        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(false);
        mCleaner.scheduleCleanUnusedData(mSecondTabContentManager);
        assertTrue(mCleaner.hasUnusedDataDepsForTesting());
        assertNull(mCleaner.getArchivedTabsLeaseForTesting());

        staleObserver.onTabStateInitialized();
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        assertNull(mCleaner.getArchivedTabsLeaseForTesting());
        assertTrue(mCleaner.hasUnusedDataDepsForTesting());
    }

    @Test
    public void testPersistentStoreCleanerFactory_getIfInstantiatedForProfile() {
        PersistentStoreCleanerFactory.setForTesting(null);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mProfile.getBaseName()).thenReturn(ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        assertNull(PersistentStoreCleanerFactory.getIfInstantiatedForProfile(mProfile));

        PersistentStoreCleaner cleaner = PersistentStoreCleanerFactory.getForProfile(mProfile);
        assertEquals(cleaner, PersistentStoreCleanerFactory.getIfInstantiatedForProfile(mProfile));

        when(mProfile.shutdownStarted()).thenReturn(true);
        assertNull(PersistentStoreCleanerFactory.getIfInstantiatedForProfile(mProfile));
        assertNull(PersistentStoreCleanerFactory.getIfInstantiatedForProfile(null));
        ProfileManager.onProfileDestroyed(mProfile);
    }

    @Test
    public void testDestroy_CleansUnusedDepsAndIgnoresSubsequentSchedule() {
        stubArchivedTabsLease();
        when(mTabWindowManager.getAllTabModelSelectors())
                .thenReturn(Collections.singletonList(mTabModelSelector));
        when(mTabWindowManager.getWindowIdForSelector(mTabModelSelector)).thenReturn(1);
        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(false);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(false);

        mCleaner.scheduleCleanUnusedData(mTabContentManager);
        verify(mTabWindowManager).addObserver(mObserverCaptor.capture());
        TabWindowManager.Observer windowObserver = mObserverCaptor.getValue();

        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(true);
        windowObserver.onAllTabModelStateInitialized();
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        assertNotNull(mCleaner.getArchivedTabsLeaseForTesting());
        verify(mTabModelSelector).addObserver(mSelectorObserverCaptor.capture());
        TabModelSelectorObserver selectorObserver = mSelectorObserverCaptor.getValue();

        mCleaner.destroy();
        assertFalse(mCleaner.hasUnusedDataDepsForTesting());
        verify(mTabWindowManager).removeObserver(windowObserver);
        verify(mTabModelSelector).removeObserver(selectorObserver);
        verify(mLease).destroy();

        mCleaner.scheduleCleanUnusedData(mSecondTabContentManager);
        assertFalse(mCleaner.hasUnusedDataDepsForTesting());
    }

    @Test
    public void testProfileDestroyed_DestroysCleanerAndReleasesDeps() {
        PersistentStoreCleanerFactory.setForTesting(null);
        stubArchivedTabsLease();
        when(mTabWindowManager.getAllTabModelSelectors())
                .thenReturn(Collections.singletonList(mTabModelSelector));
        when(mTabWindowManager.getWindowIdForSelector(mTabModelSelector)).thenReturn(1);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mProfile.getBaseName()).thenReturn(ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(true);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(false);

        PersistentStoreCleaner cleaner = PersistentStoreCleanerFactory.getForProfile(mProfile);
        cleaner.scheduleCleanUnusedData(mTabContentManager);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        assertTrue(cleaner.hasUnusedDataDepsForTesting());
        assertNotNull(cleaner.getArchivedTabsLeaseForTesting());
        verify(mTabModelSelector).addObserver(mSelectorObserverCaptor.capture());

        ProfileManager.onProfileDestroyed(mProfile);

        assertFalse(cleaner.hasUnusedDataDepsForTesting());
        verify(mTabModelSelector).removeObserver(mSelectorObserverCaptor.getValue());
        verify(mLease).destroy();
        assertNull(PersistentStoreCleanerFactory.getIfInstantiatedForProfile(mProfile));
    }

    @Test
    public void
            testCleanUnusedWindows_AllTabStateBecomesUninitializedBeforeRun_DefersUntilReinitialized() {
        stubArchivedTabsLease();
        stubAllSelectors();
        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(true);

        mCleaner.scheduleCleanUnusedData(mTabContentManager);
        assertNotNull(mCleaner.getArchivedTabsLeaseForTesting());

        // Simulate a sibling window entering Activity.recreate() before the posted cleanup runs.
        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(false);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabContentManager, never()).removeAllTabThumbnailsExceptForIds(any());
        verify(mTabStateStorageService, never()).clearAllWindowsExcept(any());
        verify(mLease, never()).destroy();
        assertNotNull(mCleaner.getArchivedTabsLeaseForTesting());
        verify(mTabWindowManager).addObserver(mObserverCaptor.capture());
        TabWindowManager.Observer observer = mObserverCaptor.getValue();

        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(true);
        observer.onAllTabModelStateInitialized();
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabContentManager).removeAllTabThumbnailsExceptForIds(mTabIdsCaptor.capture());
        assertArrayEquals(
                new int[] {ARCHIVED_TAB_ID, TAB_ID, CUSTOM_TAB_ID}, mTabIdsCaptor.getValue());
        verify(mTabStateStorageService).clearAllWindowsExcept(mWindowTagsCaptor.capture());
        assertArrayEquals(
                new String[] {TabWindowManager.ARCHIVED_WINDOW_TAG, "1", "Custom_2"},
                mWindowTagsCaptor.getValue().toArray());
        verify(mLease).destroy();
        verify(mTabWindowManager).removeObserver(observer);
        assertNull(mCleaner.getArchivedTabsLeaseForTesting());
        assertFalse(mCleaner.hasUnusedDataDepsForTesting());
    }

    @Test
    public void testCleanUnusedWindows_CustomTabUsesFormattedWindowTag() {
        stubArchivedTabsLease();
        stubArchivedSelector();
        stubRegularSelector();
        stubCustomTabSelector(/* taskId= */ 7);
        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(true);

        mCleaner.scheduleCleanUnusedData(mTabContentManager);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabStateStorageService).clearAllWindowsExcept(mWindowTagsCaptor.capture());
        assertArrayEquals(
                new String[] {TabWindowManager.ARCHIVED_WINDOW_TAG, "1", "Custom_7"},
                mWindowTagsCaptor.getValue().toArray());

        verify(mPersistencePolicy).clearAllWindowsExceptFor(mWindowTagsCaptor.capture());
        assertArrayEquals(
                new String[] {TabWindowManager.ARCHIVED_WINDOW_TAG, "1", "Custom_7"},
                mWindowTagsCaptor.getValue().toArray());
    }

    @Test
    public void testScheduleCleanUnusedData_ArchivedSelectorNull_UsesSnapshotWhenAvailable() {
        ArchivedTabModelOrchestrator.setInstanceForTesting(/* instance= */ null);
        TabArchiveSettings.getInstance().setArchivedTabCount(/* count= */ 1);
        stubRegularSelector();
        stubCustomTabSelector(/* taskId= */ 2);
        when(mTabWindowManager.isAllTabStateInitialized()).thenReturn(true);
        when(mTabWindowManager.getArchivedTabModelSelector()).thenReturn(null);
        when(mTabWindowManager.getArchivedTabIdSnapshot()).thenReturn(Set.of(ARCHIVED_TAB_ID));

        mCleaner.scheduleCleanUnusedData(mTabContentManager);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabContentManager).removeAllTabThumbnailsExceptForIds(mTabIdsCaptor.capture());
        assertArrayEquals(
                new int[] {TAB_ID, CUSTOM_TAB_ID, ARCHIVED_TAB_ID}, mTabIdsCaptor.getValue());
        verify(mTabStateStorageService).clearAllWindowsExcept(mWindowTagsCaptor.capture());
        assertArrayEquals(
                new String[] {TabWindowManager.ARCHIVED_WINDOW_TAG, "1", "Custom_2"},
                mWindowTagsCaptor.getValue().toArray());
    }

    private void stubDefaultProfileToken() {
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mProfile.getBaseName()).thenReturn(ProfileManager.DEFAULT_PROFILE_BASE_NAME);
    }
}
