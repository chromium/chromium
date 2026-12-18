// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.tabmodel;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.util.SparseIntArray;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.FakeTimeTestRule;
import org.chromium.base.FeatureOverrides;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.app.tabmodel.ArchivedTabModelOrchestrator.ArchivedTabsClearBrowsingDataOutcome;
import org.chromium.chrome.browser.app.tabmodel.ArchivedTabModelOrchestrator.LeaseReason;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.browsing_data.BrowsingDataBridge;
import org.chromium.chrome.browser.browsing_data.BrowsingDataBridgeJni;
import org.chromium.chrome.browser.browsing_data.BrowsingDataType;
import org.chromium.chrome.browser.browsing_data.TimePeriod;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileTokenProvider;
import org.chromium.chrome.browser.session_crypto.SessionStateCryptor;
import org.chromium.chrome.browser.tab.MockTab;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabArchiveSettings;
import org.chromium.chrome.browser.tab.TabArchiver;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.tab_restore.HistoricalTabModelObserver;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tab_ui.close_all_tabs.CloseAllTabsHelper;
import org.chromium.chrome.browser.tabmodel.ArchivedTabModelSelectorHolder;
import org.chromium.chrome.browser.tabmodel.EmptyTabModel;
import org.chromium.chrome.browser.tabmodel.StubTabModel;
import org.chromium.chrome.browser.tabmodel.TabCollectionTabModelImpl;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabCreatorManager;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorBase;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorObserver;
import org.chromium.chrome.browser.tabmodel.TabPersistencePolicy;
import org.chromium.chrome.browser.tabmodel.TabPersistentStore;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureCallback;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModel;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.ui.base.WindowAndroid;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Set;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.function.Supplier;

/** Unit tests for {@link ArchivedTabModelOrchestrator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ArchivedTabModelOrchestratorUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);
    @Rule public FakeTimeTestRule mFakeTimeTestRule = new FakeTimeTestRule();

    @Mock private TabPersistentStore mMockTabPersistentStore;
    @Mock private TabPersistentStore mMockShadowTabPersistentStore;
    @Mock private TabModelSelectorBase mMockTabModelSelector;
    @Mock private TabPersistencePolicy mMockTabPersistencePolicy;
    @Mock private Profile mMockProfile;
    @Mock private TabCreator mMockArchivedTabCreator;
    @Mock private WindowAndroid mMockWindowAndroid;
    @Mock private SessionStateCryptor mMockSessionStateCryptor;
    @Mock private TabGroupSyncService mMockTabGroupSyncService;
    @Mock private TabPersistentStore mMockTabbedPersistentStore;
    @Mock private TabArchiver mMockTabArchiver;

    private ArchivedTabModelOrchestrator mOrchestrator;

    @Before
    public void setUp() {
        mOrchestrator = new ArchivedTabModelOrchestrator(mMockProfile);
        mOrchestrator.initForTesting(
                mMockTabModelSelector,
                mMockTabPersistentStore,
                mMockTabPersistencePolicy,
                mMockShadowTabPersistentStore);
        mOrchestrator.setArchivedTabCreatorForTesting(mMockArchivedTabCreator);
        mOrchestrator.setWindowAndroidForTesting(mMockWindowAndroid);
        mOrchestrator.setSessionStateCryptorForTesting(mMockSessionStateCryptor);
        mOrchestrator.setTabGroupSyncServiceForTesting(mMockTabGroupSyncService);
        mOrchestrator.setOriginalProfileTokenForTesting(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN);
    }

    @After
    public void tearDown() {
        ArchivedTabModelOrchestrator.getActivityTabModelOrchestratorsForTesting().clear();
        ArchivedTabModelOrchestrator.destroyProfileKeyedMap();
        ProfileManager.onProfileDestroyed(mMockProfile);
        ArchivedTabModelOrchestrator.setInstanceForTesting(null);
        TabArchiveSettings.getInstance().resetSettingsForTesting();
        TabArchiveSettings.setInstanceForTesting(null);
        TabWindowManagerSingleton.resetTabModelSelectorFactoryForTesting();
    }

    @Test
    public void testLoadStatePassesIgnoreRegularFiles() {
        mOrchestrator.loadState(
                /* ignoreIncognitoFiles= */ true,
                /* ignoreRegularFiles= */ true,
                /* onStandardActiveIndexRead= */ null);

        verify(mMockTabPersistentStore).loadState(eq(true), eq(true));
    }

    @Test
    public void testLoadStatePassesNoIgnoreRegularFiles() {
        mOrchestrator.loadState(
                /* ignoreIncognitoFiles= */ true,
                /* ignoreRegularFiles= */ false,
                /* onStandardActiveIndexRead= */ null);

        verify(mMockTabPersistentStore).loadState(eq(true), eq(false));
    }

    @Test
    public void testGetTabCountSupplier() {
        assertEquals(0, mOrchestrator.getTabCountSupplier().get().intValue());

        mOrchestrator.getTabArchiveSettings().setArchivedTabCount(3);
        assertEquals(3, mOrchestrator.getTabCountSupplier().get().intValue());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testAcquireLeaseAndRelease() {
        ArchivedTabModelOrchestrator.setInstanceForTesting(mOrchestrator);

        assertEquals(0, mOrchestrator.getLeaseCountForTesting());
        assertNull(mOrchestrator.getGracePeriodTeardownRunnableForTesting());

        Destroyable lease1 =
                ArchivedTabModelOrchestrator.acquireLease(mMockProfile, LeaseReason.FOR_TESTING);
        assertNotNull(lease1);
        assertEquals(1, mOrchestrator.getLeaseCountForTesting());
        assertNull(mOrchestrator.getGracePeriodTeardownRunnableForTesting());

        Destroyable lease2 =
                ArchivedTabModelOrchestrator.acquireLease(mMockProfile, LeaseReason.FOR_TESTING);
        assertNotNull(lease2);
        assertEquals(2, mOrchestrator.getLeaseCountForTesting());

        lease1.destroy();
        assertEquals(1, mOrchestrator.getLeaseCountForTesting());
        assertNull(mOrchestrator.getGracePeriodTeardownRunnableForTesting());

        // Repeated destruction of the same token does not decrement lease count further.
        lease1.destroy();
        assertEquals(1, mOrchestrator.getLeaseCountForTesting());

        lease2.destroy();
        assertEquals(0, mOrchestrator.getLeaseCountForTesting());
        assertNotNull(mOrchestrator.getGracePeriodTeardownRunnableForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testGracePeriodCancelledOnNewLease() {
        ArchivedTabModelOrchestrator.setInstanceForTesting(mOrchestrator);

        Destroyable lease =
                ArchivedTabModelOrchestrator.acquireLease(mMockProfile, LeaseReason.FOR_TESTING);
        assertNotNull(lease);
        lease.destroy();

        assertEquals(0, mOrchestrator.getLeaseCountForTesting());
        assertNotNull(mOrchestrator.getGracePeriodTeardownRunnableForTesting());

        // Re-acquire before grace period expiration.
        Destroyable lease2 =
                ArchivedTabModelOrchestrator.acquireLease(mMockProfile, LeaseReason.FOR_TESTING);
        assertNotNull(lease2);
        assertEquals(1, mOrchestrator.getLeaseCountForTesting());
        assertNull(mOrchestrator.getGracePeriodTeardownRunnableForTesting());

        lease2.destroy();
        assertEquals(0, mOrchestrator.getLeaseCountForTesting());
        assertNotNull(mOrchestrator.getGracePeriodTeardownRunnableForTesting());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testAcquireLeaseAndTeardownFlagDisabled() {
        ArchivedTabModelOrchestrator.setInstanceForTesting(mOrchestrator);

        Destroyable lease =
                ArchivedTabModelOrchestrator.acquireLease(mMockProfile, LeaseReason.FOR_TESTING);
        assertNotNull(lease);
        assertEquals(0, mOrchestrator.getLeaseCountForTesting());
        assertNull(mOrchestrator.getGracePeriodTeardownRunnableForTesting());

        lease.destroy();
        assertEquals(0, mOrchestrator.getLeaseCountForTesting());
        assertNull(mOrchestrator.getGracePeriodTeardownRunnableForTesting());

        mOrchestrator.markTabModelsInitialized();
        when(mMockTabModelSelector.isTabStateInitialized()).thenReturn(true);
        mOrchestrator.setTabModelSelectorForTesting(mMockTabModelSelector);
        mOrchestrator.setOriginalProfileTokenForTesting(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN);
        mOrchestrator.performTeardownForTesting();
        verify(mMockTabPersistentStore, never()).saveState();
    }

    @Test
    public void testGetTabContentManager_fallbackToSavedActivityOrchestrators() {
        Profile otherProfile = mock(Profile.class);
        TabbedModeTabModelOrchestrator otherActivityOrchestrator =
                mock(TabbedModeTabModelOrchestrator.class);
        TabContentManager otherManager = mock(TabContentManager.class);
        when(otherManager.isDestroyed()).thenReturn(false);
        when(otherActivityOrchestrator.getOriginalProfile()).thenReturn(otherProfile);
        when(otherActivityOrchestrator.getTabContentManager()).thenReturn(otherManager);

        TabbedModeTabModelOrchestrator matchingActivityOrchestrator =
                mock(TabbedModeTabModelOrchestrator.class);
        TabContentManager matchingManager = mock(TabContentManager.class);
        when(matchingManager.isDestroyed()).thenReturn(false);
        when(matchingActivityOrchestrator.getOriginalProfile()).thenReturn(mMockProfile);
        when(matchingActivityOrchestrator.getTabContentManager()).thenReturn(matchingManager);

        ArchivedTabModelOrchestrator.registerSavedActivityOrchestratorForTesting(
                otherActivityOrchestrator);
        assertEquals(otherManager, mOrchestrator.getTabContentManager());

        ArchivedTabModelOrchestrator.registerSavedActivityOrchestratorForTesting(
                matchingActivityOrchestrator);
        assertEquals(matchingManager, mOrchestrator.getTabContentManager());

        // When matching manager is destroyed, falls back to non-destroyed manager, and returns null
        // when all managers are destroyed.
        when(matchingManager.isDestroyed()).thenReturn(true);
        assertEquals(otherManager, mOrchestrator.getTabContentManager());
        when(otherManager.isDestroyed()).thenReturn(true);
        assertNull(mOrchestrator.getTabContentManager());
    }

    @Test
    public void testTabStateInitializedSupplier() {
        assertFalse(mOrchestrator.isTabStateInitialized());
        assertFalse(mOrchestrator.getTabStateInitializedSupplier().get());

        AtomicBoolean callbackFired = new AtomicBoolean(false);
        mOrchestrator.runOnTabStateInitialized(() -> callbackFired.set(true));
        AtomicBoolean cancelledCallbackFired = new AtomicBoolean(false);
        Destroyable cancelledHandle =
                mOrchestrator.runOnTabStateInitialized(() -> cancelledCallbackFired.set(true));
        cancelledHandle.destroy();
        assertFalse(callbackFired.get());

        when(mMockTabModelSelector.isTabStateInitialized()).thenReturn(true);
        mOrchestrator.setTabModelSelectorForTesting(mMockTabModelSelector);

        assertTrue(mOrchestrator.isTabStateInitialized());
        assertTrue(mOrchestrator.getTabStateInitializedSupplier().get());
        assertTrue(callbackFired.get());
        assertFalse(cancelledCallbackFired.get());

        // Running when already initialized runs synchronously.
        AtomicBoolean secondCallbackFired = new AtomicBoolean(false);
        mOrchestrator.runOnTabStateInitialized(() -> secondCallbackFired.set(true));
        assertTrue(secondCallbackFired.get());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testTeardownSavesStateOnlyWhenInitialized() {
        // Case 1: Tab state not initialized -> saveState() should not be called.
        assertFalse(mOrchestrator.isTabStateInitialized());
        mOrchestrator.markTabModelsInitialized();
        mOrchestrator.performTeardownForTesting();
        verify(mMockTabPersistentStore, never()).saveState();

        // Recreate for Case 2.
        mOrchestrator = new ArchivedTabModelOrchestrator(mMockProfile);
        mOrchestrator.initForTesting(
                mMockTabModelSelector,
                mMockTabPersistentStore,
                mMockTabPersistencePolicy,
                mMockShadowTabPersistentStore);
        mOrchestrator.markTabModelsInitialized();
        when(mMockTabModelSelector.isTabStateInitialized()).thenReturn(true);
        mOrchestrator.setTabModelSelectorForTesting(mMockTabModelSelector);
        mOrchestrator.setOriginalProfileTokenForTesting(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN);
        assertTrue(mOrchestrator.isTabStateInitialized());

        mOrchestrator.performTeardownForTesting();
        verify(mMockTabPersistentStore).saveState();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testIsInstantiatedForProfile() {
        stubValidProfile(mMockProfile);
        assertFalse(ArchivedTabModelOrchestrator.isInstantiatedForProfile(mMockProfile));
        assertNull(ArchivedTabModelOrchestrator.getIfInstantiatedForProfile(mMockProfile));

        ArchivedTabModelOrchestrator orchestrator =
                ArchivedTabModelOrchestrator.getForProfile(mMockProfile);
        assertNotNull(orchestrator);
        assertTrue(ArchivedTabModelOrchestrator.isInstantiatedForProfile(mMockProfile));
        assertEquals(
                orchestrator,
                ArchivedTabModelOrchestrator.getIfInstantiatedForProfile(mMockProfile));

        orchestrator.performTeardownForTesting();
        assertFalse(ArchivedTabModelOrchestrator.isInstantiatedForProfile(mMockProfile));
        assertNull(ArchivedTabModelOrchestrator.getIfInstantiatedForProfile(mMockProfile));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testRescueArchivedTabs_DuplicateCall_CompletesOrchestrator() {
        TabbedModeTabModelOrchestrator mockOrchestrator =
                mock(TabbedModeTabModelOrchestrator.class);

        mOrchestrator.setRescueTabsCalledForTesting(/* called= */ true);
        mOrchestrator.rescueArchivedTabs(mockOrchestrator);

        verify(mockOrchestrator).onRescueArchivedTabsCompleted();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testProfileBoundaryGuards() {
        Profile uninitializedProfile = mock(Profile.class);
        when(uninitializedProfile.isNativeInitialized()).thenReturn(false);

        Profile shutdownProfile = mock(Profile.class);
        when(shutdownProfile.isNativeInitialized()).thenReturn(true);
        when(shutdownProfile.shutdownStarted()).thenReturn(true);

        Profile otrProfile = mock(Profile.class);
        when(otrProfile.isNativeInitialized()).thenReturn(true);
        when(otrProfile.shutdownStarted()).thenReturn(false);
        when(otrProfile.isOffTheRecord()).thenReturn(true);

        assertNull(ArchivedTabModelOrchestrator.acquireLease(null, LeaseReason.FOR_TESTING));
        assertNull(
                ArchivedTabModelOrchestrator.acquireLease(
                        uninitializedProfile, LeaseReason.FOR_TESTING));
        assertNull(
                ArchivedTabModelOrchestrator.acquireLease(
                        shutdownProfile, LeaseReason.FOR_TESTING));
        assertNull(ArchivedTabModelOrchestrator.acquireLease(otrProfile, LeaseReason.FOR_TESTING));

        assertFalse(ArchivedTabModelOrchestrator.isInstantiatedForProfile(null));
        assertFalse(ArchivedTabModelOrchestrator.isInstantiatedForProfile(uninitializedProfile));
        assertFalse(ArchivedTabModelOrchestrator.isInstantiatedForProfile(shutdownProfile));
        assertFalse(ArchivedTabModelOrchestrator.isInstantiatedForProfile(otrProfile));

        assertNull(ArchivedTabModelOrchestrator.getIfInstantiatedForProfile(null));
        assertNull(ArchivedTabModelOrchestrator.getIfInstantiatedForProfile(uninitializedProfile));
        assertNull(ArchivedTabModelOrchestrator.getIfInstantiatedForProfile(shutdownProfile));
        assertNull(ArchivedTabModelOrchestrator.getIfInstantiatedForProfile(otrProfile));

        assertThrows(Throwable.class, () -> ArchivedTabModelOrchestrator.getForProfile(null));
        assertThrows(
                Throwable.class,
                () -> ArchivedTabModelOrchestrator.getForProfile(uninitializedProfile));
        assertThrows(
                Throwable.class, () -> ArchivedTabModelOrchestrator.getForProfile(shutdownProfile));
        assertThrows(
                IllegalStateException.class,
                () -> ArchivedTabModelOrchestrator.getForProfile(otrProfile));
    }

    @Test
    public void testRunOnTabStateInitialized_DestroyedDuringBroadcast_SkipsCallback() {
        mOrchestrator
                .getTabStateInitializedSupplier()
                .addSyncObserver(
                        initialized -> {
                            if (initialized) {
                                mOrchestrator.destroy();
                            }
                        });
        Runnable callback = mock(Runnable.class);
        mOrchestrator.runOnTabStateInitialized(callback);

        mOrchestrator.setTabStateInitializedForTesting(true);

        verify(callback, never()).run();
    }

    @Test
    public void testInstanceForTestingBypassesProfileCheck() {
        Profile mockProfile = mock(Profile.class);
        // Note: mockProfile.isNativeInitialized() returns false by default for mocks.
        ArchivedTabModelOrchestrator.setInstanceForTesting(mOrchestrator);

        assertTrue(ArchivedTabModelOrchestrator.isInstantiatedForProfile(mockProfile));
        assertEquals(mOrchestrator, ArchivedTabModelOrchestrator.getForProfile(mockProfile));
        assertEquals(
                mOrchestrator,
                ArchivedTabModelOrchestrator.getIfInstantiatedForProfile(mockProfile));
        Destroyable lease =
                ArchivedTabModelOrchestrator.acquireLease(mockProfile, LeaseReason.FOR_TESTING);
        assertNotNull(lease);
        lease.destroy();

        mOrchestrator.destroy();
        assertFalse(ArchivedTabModelOrchestrator.isInstantiatedForProfile(mockProfile));
        assertNull(ArchivedTabModelOrchestrator.getIfInstantiatedForProfile(mockProfile));
        assertNull(ArchivedTabModelOrchestrator.acquireLease(mockProfile, LeaseReason.FOR_TESTING));
    }

    @Test
    public void testOrchestratorDestroyDoesNotDestroyTabArchiveSettings() {
        TabArchiveSettings settings = TabArchiveSettings.getInstance();
        settings.setArchivedTabCount(5);
        assertEquals(5, settings.getArchivedTabCount());

        mOrchestrator.destroy();

        // Singleton settings and supplier remain intact and functional.
        assertEquals(5, settings.getArchivedTabCount());
        settings.setArchivedTabCount(10);
        assertEquals(10, settings.getArchivedTabCount());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testTeardownMetrics() {
        var timeResidentWatcher =
                HistogramWatcher.newSingleRecordWatcher("Tabs.ArchivedTabs.TimeResidentMs", 5000);

        mFakeTimeTestRule.advanceMillis(5000);
        mOrchestrator.performTeardownForTesting();
        // Subsequent destroy() call should be a no-op and not double-record.
        mOrchestrator.destroy();

        timeResidentWatcher.assertExpected();
    }

    @Test
    public void testOnSettingChanged_WhenOrchestratorsEmpty_DoesNotRescue() {
        TabArchiver mockArchiver = mock(TabArchiver.class);
        mOrchestrator.setTabArchiverForTesting(mockArchiver);
        mOrchestrator.setTabGroupSyncServiceForTesting(mock(TabGroupSyncService.class));

        when(mMockTabModelSelector.isTabStateInitialized()).thenReturn(true);
        mOrchestrator.setTabModelSelectorForTesting(mMockTabModelSelector);

        mOrchestrator.getTabArchiveSettings().setArchiveEnabled(false);
        mOrchestrator.getTabArchiveSettingsObserverForTesting().onSettingChanged();

        verify(mockArchiver, never()).rescueArchivedTabs(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testOnSettingChanged_PreservesRegisteredOrchestratorAcrossTeardown() {
        TabbedModeTabModelOrchestrator mockTabbedOrchestrator =
                mock(TabbedModeTabModelOrchestrator.class);
        TabModelSelectorBase mockSelector = mock(TabModelSelectorBase.class);
        TabCreatorManager mockCreatorManager = mock(TabCreatorManager.class);
        TabCreator mockCreator = mock(TabCreator.class);
        when(mockTabbedOrchestrator.getTabModelSelector()).thenReturn(mockSelector);
        when(mockTabbedOrchestrator.getTabPersistentStore()).thenReturn(mMockTabbedPersistentStore);
        when(mockSelector.isTabStateInitialized()).thenReturn(true);
        when(mockSelector.getTabCreatorManager()).thenReturn(mockCreatorManager);
        when(mockCreatorManager.getTabCreator(/* incognito= */ false)).thenReturn(mockCreator);

        ArchivedTabModelOrchestrator.registerSavedActivityOrchestratorForTesting(
                mockTabbedOrchestrator);
        mOrchestrator.performTeardownForTesting();

        ArchivedTabModelOrchestrator newOrchestrator =
                new ArchivedTabModelOrchestrator(mMockProfile);
        when(mMockTabModelSelector.isTabStateInitialized()).thenReturn(true);
        newOrchestrator.initForTesting(
                mMockTabModelSelector,
                mMockTabPersistentStore,
                mMockTabPersistencePolicy,
                mMockShadowTabPersistentStore);
        TabArchiver mockArchiver = mock(TabArchiver.class);
        newOrchestrator.setTabArchiverForTesting(mockArchiver);
        when(mMockTabGroupSyncService.getAllGroupIds()).thenReturn(new String[0]);
        newOrchestrator.setTabGroupSyncServiceForTesting(mMockTabGroupSyncService);
        newOrchestrator.setArchivedTabCreatorForTesting(mMockArchivedTabCreator);
        newOrchestrator.setWindowAndroidForTesting(mMockWindowAndroid);
        newOrchestrator.setSessionStateCryptorForTesting(mMockSessionStateCryptor);
        newOrchestrator.setOriginalProfileTokenForTesting(
                ProfileTokenProvider.DEFAULT_PROFILE_TOKEN);

        newOrchestrator.getTabArchiveSettings().setArchiveEnabled(false);
        newOrchestrator.getTabArchiveSettingsObserverForTesting().onSettingChanged();

        verify(mockArchiver).rescueArchivedTabs(eq(mockCreator));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testOnSettingChanged_UnregisteredOrchestratorNotPreservedAcrossTeardown() {
        TabbedModeTabModelOrchestrator mockTabbedOrchestrator =
                mock(TabbedModeTabModelOrchestrator.class);
        ArchivedTabModelOrchestrator.registerSavedActivityOrchestratorForTesting(
                mockTabbedOrchestrator);
        ArchivedTabModelOrchestrator.unregisterTabModelOrchestrator(mockTabbedOrchestrator);
        mOrchestrator.performTeardownForTesting();

        assertTrue(
                ArchivedTabModelOrchestrator.getActivityTabModelOrchestratorsForTesting()
                        .isEmpty());
        assertFalse(ArchivedTabModelOrchestrator.isOrchestratorRegistered(mockTabbedOrchestrator));
    }

    @Test
    public void testOnSettingChanged_ArchiveEnabled_DoesNotRescue() {
        TabArchiver mockArchiver = mock(TabArchiver.class);
        mOrchestrator.setTabArchiverForTesting(mockArchiver);
        mOrchestrator.setTabGroupSyncServiceForTesting(mMockTabGroupSyncService);

        when(mMockTabModelSelector.isTabStateInitialized()).thenReturn(true);
        mOrchestrator.setTabModelSelectorForTesting(mMockTabModelSelector);

        mOrchestrator.getTabArchiveSettings().setArchiveEnabled(true);
        mOrchestrator.getTabArchiveSettingsObserverForTesting().onSettingChanged();

        verify(mockArchiver, never()).rescueArchivedTabs(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testRescueArchivedTabs_AcquiresAndReleasesLease() {
        TabbedModeTabModelOrchestrator mockOrchestrator =
                mock(TabbedModeTabModelOrchestrator.class);
        TabModelSelectorBase mockSelector = mock(TabModelSelectorBase.class);
        TabCreatorManager mockCreatorManager = mock(TabCreatorManager.class);
        TabCreator mockCreator = mock(TabCreator.class);
        when(mockOrchestrator.getTabModelSelector()).thenReturn(mockSelector);
        when(mockOrchestrator.getTabPersistentStore()).thenReturn(mMockTabbedPersistentStore);
        when(mockSelector.getTabCreatorManager()).thenReturn(mockCreatorManager);
        when(mockCreatorManager.getTabCreator(/* incognito= */ false)).thenReturn(mockCreator);

        TabArchiver mockArchiver = mock(TabArchiver.class);
        mOrchestrator.setTabArchiverForTesting(mockArchiver);
        when(mMockTabGroupSyncService.getAllGroupIds()).thenReturn(new String[0]);
        mOrchestrator.setTabGroupSyncServiceForTesting(mMockTabGroupSyncService);

        when(mMockTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mockSelector.isTabStateInitialized()).thenReturn(false);

        ArgumentCaptor<TabModelSelectorObserver> observerCaptor =
                ArgumentCaptor.forClass(TabModelSelectorObserver.class);

        mOrchestrator.rescueArchivedTabs(mockOrchestrator);

        assertNotNull(mOrchestrator.getRescueLeaseForTesting());
        assertEquals(1, mOrchestrator.getLeaseCountForTesting());
        verify(mockArchiver, never()).rescueArchivedTabs(any());

        verify(mockSelector).addObserver(observerCaptor.capture());
        observerCaptor.getValue().onTabStateInitialized();

        verify(mockArchiver).rescueArchivedTabs(eq(mockCreator));
        assertNull(mOrchestrator.getRescueLeaseForTesting());
        assertEquals(0, mOrchestrator.getLeaseCountForTesting());
        verify(mockOrchestrator).onRescueArchivedTabsCompleted();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testRescueArchivedTabs_DestroyReleasesLease() {
        TabbedModeTabModelOrchestrator mockOrchestrator =
                mock(TabbedModeTabModelOrchestrator.class);
        TabModelSelectorBase mockSelector = mock(TabModelSelectorBase.class);
        when(mockOrchestrator.getTabModelSelector()).thenReturn(mockSelector);
        when(mMockTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mockSelector.isTabStateInitialized()).thenReturn(false);
        when(mMockTabGroupSyncService.getAllGroupIds()).thenReturn(new String[0]);

        mOrchestrator.rescueArchivedTabs(mockOrchestrator);

        assertNotNull(mOrchestrator.getRescueLeaseForTesting());
        assertEquals(1, mOrchestrator.getLeaseCountForTesting());

        mOrchestrator.destroy();

        assertNull(mOrchestrator.getRescueLeaseForTesting());
        assertEquals(0, mOrchestrator.getLeaseCountForTesting());
        verify(mockOrchestrator).onRescueArchivedTabsCompleted();
    }

    @Test
    public void testSetInstanceForTesting_NullReset() {
        when(mMockProfile.isNativeInitialized()).thenReturn(true);
        ArchivedTabModelOrchestrator.setInstanceForTesting(mOrchestrator);
        assertTrue(ArchivedTabModelOrchestrator.isInstantiatedForProfile(mMockProfile));
        assertEquals(mOrchestrator, ArchivedTabModelOrchestrator.getForProfile(mMockProfile));

        ArchivedTabModelOrchestrator.setInstanceForTesting(null);
        ArchivedTabModelOrchestrator.destroyProfileKeyedMap();
        assertFalse(ArchivedTabModelOrchestrator.isInstantiatedForProfile(mMockProfile));
    }

    @Test
    public void testDestroy_ClearsObservers() {
        ArchivedTabModelOrchestrator.Observer mockObserver =
                mock(ArchivedTabModelOrchestrator.Observer.class);

        mOrchestrator.addObserver(mockObserver);
        assertFalse(mOrchestrator.getObserversForTesting().isEmpty());

        mOrchestrator.destroy();

        assertTrue(mOrchestrator.getObserversForTesting().isEmpty());
    }

    @Test
    public void testDestroyProfileKeyedMap_GuardsLookupsAndReentrancyDuringDestroy() {
        ArchivedTabModelOrchestrator.setInstanceForTesting(null);
        stubValidProfile(mMockProfile);
        Profile secondProfile = mock(Profile.class);
        stubValidProfile(secondProfile);

        ArchivedTabModelOrchestrator firstOrchestrator =
                ArchivedTabModelOrchestrator.getForProfile(mMockProfile);
        ArchivedTabModelOrchestrator secondOrchestrator =
                ArchivedTabModelOrchestrator.getForProfile(secondProfile);
        WindowAndroid mockWindow = mock(WindowAndroid.class);
        firstOrchestrator.setWindowAndroidForTesting(mockWindow);
        secondOrchestrator.setWindowAndroidForTesting(mockWindow);
        int[] destroyCount = new int[1];
        doAnswer(
                        inv -> {
                            if (destroyCount[0] == 0) {
                                assertFalse(
                                        ArchivedTabModelOrchestrator.isInstantiatedForProfile(
                                                mMockProfile));
                                assertNull(
                                        ArchivedTabModelOrchestrator.getIfInstantiatedForProfile(
                                                mMockProfile));
                                assertFalse(
                                        ArchivedTabModelOrchestrator.isInstantiatedForProfile(
                                                secondProfile));
                                assertNull(
                                        ArchivedTabModelOrchestrator.getIfInstantiatedForProfile(
                                                secondProfile));
                                ArchivedTabModelOrchestrator.destroyProfileKeyedMap();
                            }
                            destroyCount[0]++;
                            return null;
                        })
                .when(mockWindow)
                .destroy();

        ArchivedTabModelOrchestrator.destroyProfileKeyedMap();

        assertEquals(2, destroyCount[0]);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testPerformTeardown_ClearsObservers() {
        ArchivedTabModelOrchestrator.Observer mockObserver =
                mock(ArchivedTabModelOrchestrator.Observer.class);

        mOrchestrator.addObserver(mockObserver);
        assertFalse(mOrchestrator.getObserversForTesting().isEmpty());

        mOrchestrator.performTeardownForTesting();

        assertTrue(mOrchestrator.getObserversForTesting().isEmpty());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testPerformTeardown_EvictsBeforeDestroy() {
        stubValidProfile(mMockProfile);
        ArchivedTabModelOrchestrator orchestrator =
                ArchivedTabModelOrchestrator.getForProfile(mMockProfile);
        orchestrator.initForTesting(
                mMockTabModelSelector,
                mMockTabPersistentStore,
                mMockTabPersistencePolicy,
                mMockShadowTabPersistentStore);
        WindowAndroid mockWindow = mock(WindowAndroid.class);
        orchestrator.setWindowAndroidForTesting(mockWindow);
        orchestrator.setOriginalProfileTokenForTesting(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN);

        AtomicBoolean destroyCallbackRan = new AtomicBoolean(false);
        doAnswer(
                        inv -> {
                            destroyCallbackRan.set(true);
                            assertFalse(
                                    ArchivedTabModelOrchestrator.isInstantiatedForProfile(
                                            mMockProfile));
                            assertNull(
                                    ArchivedTabModelOrchestrator.getIfInstantiatedForProfile(
                                            mMockProfile));
                            assertNull(ArchivedTabModelSelectorHolder.getInstance(mMockProfile));
                            return null;
                        })
                .when(mockWindow)
                .destroy();

        orchestrator.performTeardownForTesting();
        assertTrue(destroyCallbackRan.get());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testRescueArchivedTabs_DuplicateCallWhileInFlight_CompletesOnceAfterRescue() {
        TabbedModeTabModelOrchestrator mockOrchestrator =
                mock(TabbedModeTabModelOrchestrator.class);
        TabModelSelectorBase mockSelector = mock(TabModelSelectorBase.class);
        TabCreatorManager mockCreatorManager = mock(TabCreatorManager.class);
        TabCreator mockCreator = mock(TabCreator.class);
        when(mockOrchestrator.getTabModelSelector()).thenReturn(mockSelector);
        when(mockOrchestrator.getTabPersistentStore()).thenReturn(mMockTabbedPersistentStore);
        when(mockSelector.getTabCreatorManager()).thenReturn(mockCreatorManager);
        when(mockCreatorManager.getTabCreator(/* incognito= */ false)).thenReturn(mockCreator);

        TabArchiver mockArchiver = mock(TabArchiver.class);
        mOrchestrator.setTabArchiverForTesting(mockArchiver);
        when(mMockTabGroupSyncService.getAllGroupIds()).thenReturn(new String[0]);
        mOrchestrator.setTabGroupSyncServiceForTesting(mMockTabGroupSyncService);

        when(mMockTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mockSelector.isTabStateInitialized()).thenReturn(false);

        ArgumentCaptor<TabModelSelectorObserver> observerCaptor =
                ArgumentCaptor.forClass(TabModelSelectorObserver.class);

        // First call starts an async rescue waiting on mockSelector tab state initialization.
        mOrchestrator.rescueArchivedTabs(mockOrchestrator);
        // Second call while rescue is still in flight must NOT fire completion prematurely.
        mOrchestrator.rescueArchivedTabs(mockOrchestrator);

        verify(mockOrchestrator, never()).onRescueArchivedTabsCompleted();
        verify(mockArchiver, never()).rescueArchivedTabs(any());

        verify(mockSelector).addObserver(observerCaptor.capture());
        observerCaptor.getValue().onTabStateInitialized();

        verify(mockArchiver).rescueArchivedTabs(eq(mockCreator));
        verify(mockOrchestrator, times(1)).onRescueArchivedTabsCompleted();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testRescueArchivedTabs_ActiveOrchestratorUnregistered_HandsOffToNextPending() {
        ArchivedTabModelOrchestrator.setInstanceForTesting(mOrchestrator);
        mOrchestrator.setTabArchiverForTesting(mMockTabArchiver);
        when(mMockTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mMockTabGroupSyncService.getAllGroupIds()).thenReturn(new String[0]);

        // Unregistering a lone in-flight rescue orchestrator releases the rescue lease.
        TabbedModeTabModelOrchestrator lone = createMockActivityOrchestrator(null, null);
        stubSelector(lone, /* tabStateInitialized= */ false);
        mOrchestrator.rescueArchivedTabs(lone);
        assertEquals(1, mOrchestrator.getLeaseCountForTesting());
        assertNotNull(mOrchestrator.getRescueLeaseForTesting());
        ArchivedTabModelOrchestrator.unregisterTabModelOrchestrator(lone);
        assertEquals(0, mOrchestrator.getLeaseCountForTesting());
        assertNull(mOrchestrator.getRescueLeaseForTesting());

        TabbedModeTabModelOrchestrator first = createMockActivityOrchestrator(null, null);
        TabModelSelectorBase firstSelector = stubSelector(first, /* tabStateInitialized= */ false);
        TabbedModeTabModelOrchestrator second = createMockActivityOrchestrator(null, null);
        TabModelSelectorBase secondSelector =
                stubSelector(second, /* tabStateInitialized= */ false);
        when(second.getTabPersistentStore()).thenReturn(mock(TabPersistentStore.class));
        TabCreator secondCreator = stubTabCreator(secondSelector);
        ArgumentCaptor<TabModelSelectorObserver> firstObs =
                ArgumentCaptor.forClass(TabModelSelectorObserver.class);
        ArgumentCaptor<TabModelSelectorObserver> secondObs =
                ArgumentCaptor.forClass(TabModelSelectorObserver.class);

        mOrchestrator.rescueArchivedTabs(first);
        mOrchestrator.rescueArchivedTabs(second);
        verify(firstSelector).addObserver(firstObs.capture());
        verify(secondSelector).addObserver(secondObs.capture());

        when(first.isDestroyed()).thenReturn(true);
        ArchivedTabModelOrchestrator.unregisterTabModelOrchestrator(first);
        assertEquals(1, mOrchestrator.getLeaseCountForTesting());

        firstObs.getValue().onTabStateInitialized();
        verify(mMockTabArchiver, never()).rescueArchivedTabs(any());
        verify(first, never()).onRescueArchivedTabsCompleted();

        secondObs.getValue().onTabStateInitialized();
        verify(mMockTabArchiver).rescueArchivedTabs(eq(secondCreator));
        verify(second).onRescueArchivedTabsCompleted();
        assertEquals(0, mOrchestrator.getLeaseCountForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testDoDeclutterPass_DestroyedBeforeCompletion_SafeNoOp() {
        TabbedModeTabModelOrchestrator mockOrchestrator =
                mock(TabbedModeTabModelOrchestrator.class);
        TabModelSelectorBase mockSelector = mock(TabModelSelectorBase.class);
        when(mockOrchestrator.getTabModelSelector()).thenReturn(mockSelector);
        when(mockOrchestrator.getTabPersistentStore()).thenReturn(mMockTabbedPersistentStore);
        when(mMockTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mockSelector.isTabStateInitialized()).thenReturn(true);

        TabArchiver mockArchiver = mock(TabArchiver.class);
        mOrchestrator.setTabArchiverForTesting(mockArchiver);
        mOrchestrator.setTabGroupSyncServiceForTesting(mMockTabGroupSyncService);
        mOrchestrator.getTabArchiveSettings().setArchiveEnabled(true);

        ArgumentCaptor<TabArchiver.Observer> observerCaptor =
                ArgumentCaptor.forClass(TabArchiver.Observer.class);

        mOrchestrator.doDeclutterPass(mockOrchestrator);
        verify(mockArchiver).addObserver(observerCaptor.capture());
        verify(mMockTabbedPersistentStore).pauseSaveTabList();
        verify(mMockTabPersistentStore).pauseSaveTabList();

        mOrchestrator.destroy();
        verify(mockArchiver).removeObserver(observerCaptor.getValue());
        verify(mMockTabPersistentStore).resumeSaveTabList();
        verify(mMockTabbedPersistentStore).resumeSaveTabList();
        verify(mockOrchestrator).onDeclutterPassCompleted();

        clearInvocations(mockOrchestrator);
        // Subsequent observer callback is a safe no-op and does not double-complete.
        observerCaptor.getValue().onDeclutterPassCompleted();
        verify(mockOrchestrator, never()).onDeclutterPassCompleted();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testDoDeclutterPass_ConcurrentMultiWindow_DoesNotPrematurelyCompleteFirstWindow() {
        TabbedModeTabModelOrchestrator mockOrchestrator1 =
                mock(TabbedModeTabModelOrchestrator.class);
        TabModelSelectorBase mockSelector1 = mock(TabModelSelectorBase.class);
        TabPersistentStore mockStore1 = mock(TabPersistentStore.class);
        when(mockOrchestrator1.getTabModelSelector()).thenReturn(mockSelector1);
        when(mockOrchestrator1.getTabPersistentStore()).thenReturn(mockStore1);
        when(mockSelector1.isTabStateInitialized()).thenReturn(true);

        TabbedModeTabModelOrchestrator mockOrchestrator2 =
                mock(TabbedModeTabModelOrchestrator.class);
        TabModelSelectorBase mockSelector2 = mock(TabModelSelectorBase.class);
        TabPersistentStore mockStore2 = mock(TabPersistentStore.class);
        when(mockOrchestrator2.getTabModelSelector()).thenReturn(mockSelector2);
        when(mockOrchestrator2.getTabPersistentStore()).thenReturn(mockStore2);
        when(mockSelector2.isTabStateInitialized()).thenReturn(true);

        when(mMockTabModelSelector.isTabStateInitialized()).thenReturn(true);

        TabArchiver mockArchiver = mock(TabArchiver.class);
        mOrchestrator.setTabArchiverForTesting(mockArchiver);
        mOrchestrator.setTabGroupSyncServiceForTesting(mMockTabGroupSyncService);
        mOrchestrator.getTabArchiveSettings().setArchiveEnabled(true);

        ArgumentCaptor<TabArchiver.Observer> observerCaptor =
                ArgumentCaptor.forClass(TabArchiver.Observer.class);

        mOrchestrator.doDeclutterPass(mockOrchestrator1);
        mOrchestrator.doDeclutterPass(mockOrchestrator2);

        verify(mockArchiver, times(2)).addObserver(observerCaptor.capture());
        verify(mockStore1).pauseSaveTabList();
        verify(mockStore2).pauseSaveTabList();

        // Starting the second window's declutter pass while the first is in flight must not
        // prematurely resume the first window's store or complete its declutter pass.
        verify(mockArchiver, never()).removeObserver(any());
        verify(mockStore1, never()).resumeSaveTabList();
        verify(mockOrchestrator1, never()).onDeclutterPassCompleted();

        TabArchiver.Observer observer1 = observerCaptor.getAllValues().get(0);
        TabArchiver.Observer observer2 = observerCaptor.getAllValues().get(1);

        observer1.onDeclutterPassCompleted();
        verify(mockArchiver).removeObserver(observer1);
        verify(mockStore1).resumeSaveTabList();
        verify(mockOrchestrator1).onDeclutterPassCompleted();
        verify(mockStore2, never()).resumeSaveTabList();
        verify(mockOrchestrator2, never()).onDeclutterPassCompleted();

        observer2.onDeclutterPassCompleted();
        verify(mockArchiver).removeObserver(observer2);
        verify(mockStore2).resumeSaveTabList();
        verify(mockOrchestrator2).onDeclutterPassCompleted();
    }

    @Test
    public void testUnarchiveTabsAndGetUndoCallback_PreconditionGuards() {
        stubValidProfile(mMockProfile);
        TabModelSelector selector = mock(TabModelSelector.class);

        TabModel nullProfileTabModel = mock(TabModel.class);
        when(nullProfileTabModel.getProfile()).thenReturn(null);
        when(selector.getModel(/* incognito= */ false)).thenReturn(nullProfileTabModel);
        assertNull(unarchiveThroughDelegate(selector));

        MockTabModel regularTabModel = new MockTabModel(mMockProfile, /* delegate= */ null);
        when(selector.getModel(/* incognito= */ false)).thenReturn(regularTabModel);
        assertNull(unarchiveThroughDelegate(selector));

        ArchivedTabModelOrchestrator orchestrator =
                ArchivedTabModelOrchestrator.getForProfile(mMockProfile);
        orchestrator.initForTesting(
                mMockTabModelSelector,
                mMockTabPersistentStore,
                mMockTabPersistencePolicy,
                mMockShadowTabPersistentStore);
        orchestrator.setOriginalProfileTokenForTesting(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN);
        assertNull(unarchiveThroughDelegate(selector));

        orchestrator.markTabModelsInitialized();
        MockTabModel archivedTabModel = new MockTabModel(mMockProfile, /* delegate= */ null);
        archivedTabModel.addTab(20);
        when(mMockTabModelSelector.getModel(/* incognito= */ false)).thenReturn(archivedTabModel);
        // Tab state not yet initialized -> still returns null even with archived tabs.
        assertNull(unarchiveThroughDelegate(selector));

        orchestrator.setTabStateInitializedForTesting(true);
        archivedTabModel = new MockTabModel(mMockProfile, /* delegate= */ null);
        when(mMockTabModelSelector.getModel(/* incognito= */ false)).thenReturn(archivedTabModel);
        assertNull(unarchiveThroughDelegate(selector));

        archivedTabModel.addTab(20);
        when(selector.getModel(/* incognito= */ false))
                .thenReturn(new StubTabModel(/* isIncognito= */ false, mMockProfile));
        assertNull(unarchiveThroughDelegate(selector));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testUnarchiveTabsAndGetUndoCallback_UnarchivesAndUndoesArchivedTabs() {
        UnarchiveUndoTestFixture fixture = setUpUnarchiveUndoTestFixture();

        UndoClosureCallback undoCallback = unarchiveThroughDelegate(fixture.selector);
        assertNotNull(undoCallback);
        verify(fixture.mockArchiver)
                .unarchiveAndRestoreTabs(
                        eq(fixture.regularCreator),
                        eq(List.of(fixture.archivedTab)),
                        eq(true),
                        eq(false));
        assertEquals(0, fixture.archivedTabModel.getCount());
        assertEquals(2, fixture.regularTabModel.getCount());
        verify(fixture.selector, never()).addObserver(any());

        SparseIntArray oldToNewTabIds = identityTabIdMap(fixture.archivedTab.getId());
        undoCallback.onUndo(oldToNewTabIds);
        undoCallback.onUndo(oldToNewTabIds);
        verify(fixture.mockArchiver, times(1))
                .archiveAndRemoveTabs(fixture.regularTabModel, List.of(fixture.archivedTab));
        assertEquals(0, fixture.orchestrator.getLeaseCountForTesting());
        verify(fixture.selector, never()).addObserver(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testUnarchiveTabsAndGetUndoCallback_UndoGuards() {
        // Guard 1: Orchestrator torn down before undo runs.
        UnarchiveUndoTestFixture teardownFixture = setUpUnarchiveUndoTestFixture();
        UndoClosureCallback teardownUndo = unarchiveThroughDelegate(teardownFixture.selector);
        assertNotNull(teardownUndo);
        verify(teardownFixture.selector, never()).addObserver(any());
        teardownFixture.orchestrator.performTeardownForTesting();
        teardownUndo.onUndo(identityTabIdMap(teardownFixture.archivedTab.getId()));
        verify(teardownFixture.mockArchiver, never()).archiveAndRemoveTabs(any(), any());
        assertFalse(ArchivedTabModelOrchestrator.isInstantiatedForProfile(mMockProfile));
        verify(teardownFixture.selector, never()).addObserver(any());

        // Guard 2: Selector cleared its models before undo runs.
        ArchivedTabModelOrchestrator.destroyProfileKeyedMap();
        UnarchiveUndoTestFixture destroyedFixture = setUpUnarchiveUndoTestFixture();
        UndoClosureCallback destroyedUndo = unarchiveThroughDelegate(destroyedFixture.selector);
        assertNotNull(destroyedUndo);
        verify(destroyedFixture.selector, never()).addObserver(any());
        when(destroyedFixture.selector.getModel(/* incognito= */ false))
                .thenReturn(EmptyTabModel.getInstance(/* isIncognito= */ false));
        destroyedUndo.onUndo(identityTabIdMap(destroyedFixture.archivedTab.getId()));
        verify(destroyedFixture.mockArchiver, never()).archiveAndRemoveTabs(any(), any());
        verify(destroyedFixture.selector, never()).addObserver(any());
        assertNull(destroyedFixture.orchestrator.getGracePeriodTeardownRunnableForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testUnarchiveTabsAndGetUndoCallback_AsyncInitAborted() {
        // Case 1: Selector destroyed during async init wait.
        UnarchiveUndoTestFixture selectorFixture = setUpUnarchiveUndoTestFixture();
        TabArchiver selectorNextArchiver = mock(TabArchiver.class);
        ArchivedTabModelOrchestrator selectorNextOrchestrator =
                startAsyncUndoAfterTeardown(selectorFixture, selectorNextArchiver);
        for (TabModelSelectorObserver observer :
                new ArrayList<>(selectorFixture.selectorObservers)) {
            observer.onDestroyed();
        }
        assertTrue(selectorFixture.selectorObservers.isEmpty());
        assertEquals(0, selectorNextOrchestrator.getLeaseCountForTesting());
        clearInvocations(selectorFixture.selector);
        selectorNextOrchestrator.setTabStateInitializedForTesting(true);
        verify(selectorFixture.selector, never()).getModel(anyBoolean());
        verify(selectorNextArchiver, never()).archiveAndRemoveTabs(any(), any());

        // Case 2: Orchestrator destroyed during async init wait.
        ArchivedTabModelOrchestrator.destroyProfileKeyedMap();
        UnarchiveUndoTestFixture orchestratorFixture = setUpUnarchiveUndoTestFixture();
        TabArchiver orchestratorNextArchiver = mock(TabArchiver.class);
        ArchivedTabModelOrchestrator orchestratorNext =
                startAsyncUndoAfterTeardown(orchestratorFixture, orchestratorNextArchiver);
        orchestratorNext.destroy();
        assertTrue(orchestratorFixture.selectorObservers.isEmpty());
        assertEquals(0, orchestratorNext.getLeaseCountForTesting());
        verify(orchestratorNextArchiver, never()).archiveAndRemoveTabs(any(), any());

        // Case 3: Profile shuts down during async init wait.
        ArchivedTabModelOrchestrator.destroyProfileKeyedMap();
        UnarchiveUndoTestFixture profileFixture = setUpUnarchiveUndoTestFixture();
        TabArchiver profileNextArchiver = mock(TabArchiver.class);
        ArchivedTabModelOrchestrator profileNextOrchestrator =
                startAsyncUndoAfterTeardown(profileFixture, profileNextArchiver);
        when(mMockProfile.shutdownStarted()).thenReturn(true);
        clearInvocations(profileFixture.selector);
        profileNextOrchestrator.setTabStateInitializedForTesting(true);
        verify(profileFixture.selector, never()).getModel(anyBoolean());
        verify(profileNextArchiver, never()).archiveAndRemoveTabs(any(), any());
        assertEquals(0, profileNextOrchestrator.getLeaseCountForTesting());
        assertTrue(profileFixture.selectorObservers.isEmpty());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testUnarchiveTabsAndGetUndoCallback_TeardownAndAsyncInitCompletesUndo() {
        UnarchiveUndoTestFixture fixture = setUpUnarchiveUndoTestFixture();
        TabArchiver nextArchiver = mock(TabArchiver.class);
        ArchivedTabModelOrchestrator nextOrchestrator =
                startAsyncUndoAfterTeardown(fixture, nextArchiver);

        nextOrchestrator.setTabStateInitializedForTesting(true);

        verify(nextArchiver)
                .archiveAndRemoveTabs(fixture.regularTabModel, List.of(fixture.archivedTab));
        assertTrue(fixture.selectorObservers.isEmpty());
        assertEquals(0, nextOrchestrator.getLeaseCountForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testUnarchiveTabsAndGetUndoCallback_FiltersClosingAndDestroyedTabsOnUndo() {
        UnarchiveUndoTestFixture fixture = setUpUnarchiveUndoTestFixture();
        MockTab closingTab = fixture.archivedTabModel.addTab(21);
        MockTab destroyedTab = fixture.archivedTabModel.addTab(22);

        UndoClosureCallback undoCallback = unarchiveThroughDelegate(fixture.selector);
        assertNotNull(undoCallback);

        closingTab.setClosing(true);
        destroyedTab.destroy();
        undoCallback.onUndo(identityTabIdMap(20, 21, 22));

        verify(fixture.mockArchiver)
                .archiveAndRemoveTabs(fixture.regularTabModel, List.of(fixture.archivedTab));
        assertEquals(0, fixture.orchestrator.getLeaseCountForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testUnarchiveTabsAndGetUndoCallback_RemappedTabIdsSync() {
        UnarchiveUndoTestFixture fixture = setUpUnarchiveUndoTestFixture();

        UndoClosureCallback undoCallback = unarchiveThroughDelegate(fixture.selector);
        assertNotNull(undoCallback);

        // Keep old tab 20 in regularTabModel alongside remapped tabs 200 and 100 to verify only
        // the remapped archived tab 200 is re-archived.
        MockTab remappedArchivedTab = fixture.regularTabModel.addTab(200);
        fixture.regularTabModel.addTab(100);

        undoCallback.onUndo(tabIdMap(20, 200, 1, 100));

        verify(fixture.mockArchiver)
                .archiveAndRemoveTabs(fixture.regularTabModel, List.of(remappedArchivedTab));
        assertEquals(0, fixture.orchestrator.getLeaseCountForTesting());
        verify(fixture.selector, never()).addObserver(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void
            testUnarchiveTabsAndGetUndoCallback_TeardownAndAsyncInitCompletesUndo_RemappedIds() {
        UnarchiveUndoTestFixture fixture = setUpUnarchiveUndoTestFixture();
        TabArchiver nextArchiver = mock(TabArchiver.class);
        ArchivedTabModelOrchestrator nextOrchestrator =
                startAsyncUndoAfterTeardown(fixture, nextArchiver, tabIdMap(20, 200));

        MockTab remappedArchivedTab = fixture.regularTabModel.addTab(200);
        nextOrchestrator.setTabStateInitializedForTesting(true);

        verify(nextArchiver)
                .archiveAndRemoveTabs(fixture.regularTabModel, List.of(remappedArchivedTab));
        assertTrue(fixture.selectorObservers.isEmpty());
        assertEquals(0, nextOrchestrator.getLeaseCountForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testUnarchiveTabsAndGetUndoCallback_PartialRestoreWithoutOldIdFallback() {
        UnarchiveUndoTestFixture fixture = setUpUnarchiveUndoTestFixture();
        fixture.archivedTabModel.addTab(21);
        fixture.archivedTabModel.addTab(22);

        UndoClosureCallback undoCallback = unarchiveThroughDelegate(fixture.selector);
        assertNotNull(undoCallback);

        // Old tabs 20, 21, and 22 remain in regularTabModel; only 20 has a valid remapped ID.
        MockTab remappedTab = fixture.regularTabModel.addTab(200);
        undoCallback.onUndo(tabIdMap(20, 200, 21, Tab.INVALID_TAB_ID));

        verify(fixture.mockArchiver)
                .archiveAndRemoveTabs(fixture.regularTabModel, List.of(remappedTab));
        assertEquals(0, fixture.orchestrator.getLeaseCountForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testUnarchiveTabsAndGetUndoCallback_EmptyRemappedTabIds_ReturnsEarlyWithoutLease() {
        UnarchiveUndoTestFixture fixture = setUpUnarchiveUndoTestFixture();
        UndoClosureCallback undoCallback = unarchiveThroughDelegate(fixture.selector);
        assertNotNull(undoCallback);
        fixture.orchestrator.performTeardownForTesting();

        TabArchiver nextArchiver = mock(TabArchiver.class);
        ArchivedTabModelOrchestrator nextOrchestrator =
                createProfileOrchestrator(/* tabStateInitialized= */ false, nextArchiver);
        fixture.regularTabModel.addTab(100);

        undoCallback.onUndo(tabIdMap(1, 100));

        assertEquals(0, nextOrchestrator.getLeaseCountForTesting());
        assertNull(nextOrchestrator.getGracePeriodTeardownRunnableForTesting());
        verify(fixture.selector, never()).addObserver(any());
        nextOrchestrator.setTabStateInitializedForTesting(true);
        verify(nextArchiver, never()).archiveAndRemoveTabs(any(), any());
        verify(fixture.mockArchiver, never()).archiveAndRemoveTabs(any(), any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testCreateCloseAllTabsDelegate_ZeroArchivedTabsSkipsLeaseAndInit() {
        ArchivedTabModelOrchestrator.destroyProfileKeyedMap();
        stubValidProfile(mMockProfile);
        TabArchiveSettings.getInstance().setArchivedTabCount(0);
        TabModelSelector selector = mock(TabModelSelector.class);
        MockTabModel regularTabModel = new MockTabModel(mMockProfile, /* delegate= */ null);
        when(selector.getModel(/* incognito= */ false)).thenReturn(regularTabModel);

        CloseAllTabsHelper.ArchivedTabsDelegate delegate =
                ArchivedTabModelOrchestrator.createCloseAllTabsDelegate(selector);
        assertNull(delegate.prepareForCloseAll(mock(Runnable.class)));
        assertFalse(ArchivedTabModelOrchestrator.isInstantiatedForProfile(mMockProfile));
        assertNull(delegate.unarchiveAndGetUndoCallback());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testCreateCloseAllTabsDelegate_ReadyTabStateSchedulesGracePeriodTeardown() {
        UnarchiveUndoTestFixture fixture = setUpUnarchiveUndoTestFixture();
        TabArchiveSettings.getInstance().setArchivedTabCount(1);
        CloseAllTabsHelper.ArchivedTabsDelegate delegate =
                ArchivedTabModelOrchestrator.createCloseAllTabsDelegate(fixture.selector);
        assertNull(fixture.orchestrator.getGracePeriodTeardownRunnableForTesting());

        Runnable onReadyToClose = mock(Runnable.class);
        assertNull(delegate.prepareForCloseAll(onReadyToClose));
        assertEquals(0, fixture.orchestrator.getLeaseCountForTesting());
        assertNotNull(fixture.orchestrator.getGracePeriodTeardownRunnableForTesting());
        verify(onReadyToClose, never()).run();

        UndoClosureCallback undoCallback = delegate.unarchiveAndGetUndoCallback();
        assertNotNull(undoCallback);
        verify(fixture.mockArchiver)
                .unarchiveAndRestoreTabs(
                        eq(fixture.regularCreator),
                        eq(List.of(fixture.archivedTab)),
                        eq(true),
                        eq(false));
        assertEquals(0, fixture.orchestrator.getLeaseCountForTesting());

        ShadowLooper.idleMainLooper(5000, TimeUnit.MILLISECONDS);
        assertFalse(ArchivedTabModelOrchestrator.isInstantiatedForProfile(mMockProfile));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testCreateCloseAllTabsDelegate_WaitsForInitAndReleasesLeaseLifecycle() {
        UnarchiveUndoTestFixture fixture = setUpUnarchiveUndoTestFixture();
        TabArchiveSettings.getInstance().setArchivedTabCount(1);
        fixture.orchestrator.setTabStateInitializedForTesting(false);
        CloseAllTabsHelper.ArchivedTabsDelegate delegate =
                ArchivedTabModelOrchestrator.createCloseAllTabsDelegate(fixture.selector);

        Runnable onReadyToClose = mock(Runnable.class);
        Destroyable handle = delegate.prepareForCloseAll(onReadyToClose);
        assertNotNull(handle);
        assertEquals(1, fixture.orchestrator.getLeaseCountForTesting());
        verify(onReadyToClose, never()).run();

        // Initialization completes: invokes callback while keeping lease held until unarchiving.
        fixture.orchestrator.setTabStateInitializedForTesting(true);
        verify(onReadyToClose).run();
        assertEquals(1, fixture.orchestrator.getLeaseCountForTesting());

        UndoClosureCallback undoCallback = delegate.unarchiveAndGetUndoCallback();
        assertEquals(0, fixture.orchestrator.getLeaseCountForTesting());
        verify(fixture.mockArchiver)
                .unarchiveAndRestoreTabs(
                        eq(fixture.regularCreator),
                        eq(List.of(fixture.archivedTab)),
                        eq(true),
                        eq(false));
        assertNotNull(undoCallback);

        // Canceling a second pending wait releases lease and unregisters observers without invoking
        // callback even if tab state finishes initializing afterward.
        fixture.orchestrator.setTabStateInitializedForTesting(false);
        Runnable cancelReady = mock(Runnable.class);
        Destroyable cancelHandle = delegate.prepareForCloseAll(cancelReady);
        assertNotNull(cancelHandle);
        assertEquals(1, fixture.orchestrator.getLeaseCountForTesting());
        cancelHandle.destroy();
        assertEquals(0, fixture.orchestrator.getLeaseCountForTesting());
        fixture.orchestrator.setTabStateInitializedForTesting(true);
        verify(cancelReady, never()).run();

        // Destroying orchestrator while waiting invokes callback; unarchiving releases lease.
        fixture.orchestrator.setTabStateInitializedForTesting(false);
        Runnable destroyReady = mock(Runnable.class);
        Destroyable destroyHandle = delegate.prepareForCloseAll(destroyReady);
        assertNotNull(destroyHandle);
        assertEquals(1, fixture.orchestrator.getLeaseCountForTesting());
        fixture.orchestrator.destroy();
        verify(destroyReady).run();
        assertNull(delegate.unarchiveAndGetUndoCallback());
        assertEquals(0, fixture.orchestrator.getLeaseCountForTesting());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void
            testActivityOrchestratorUnregister_DetachesTabContentManagerAndSkipsDestroyedDeclutter() {
        ArchivedTabModelOrchestrator.setInstanceForTesting(null);
        var mockArchivedTabModel = mock(TabCollectionTabModelImpl.class);
        when(mMockTabModelSelector.getModel(false)).thenReturn(mockArchivedTabModel);
        when(mMockTabModelSelector.isTabStateInitialized()).thenReturn(true);
        var orchestrator = createProfileOrchestrator(true, mMockTabArchiver);
        orchestrator.getTabArchiveSettings().setArchiveEnabled(true);

        // Registering binds TabContentManager to both persistence policy and TabCollectionTabModel.
        TabContentManager oldManager = mock(TabContentManager.class);
        var oldOrch = createMockActivityOrchestrator(mMockProfile, oldManager);
        TabModelSelectorBase oldSelector = stubSelector(oldOrch, /* tabStateInitialized= */ false);
        ArchivedTabModelOrchestrator.registerActivityOrchestrator(oldOrch);
        verify(mMockTabPersistencePolicy).setTabContentManager(oldManager);
        verify(mockArchivedTabModel).setTabContentManager(oldManager);

        // Destroying an orchestrator before selector init detaches TabContentManager and skips
        // declutter when the stale selector observer fires.
        var oldSelectorObs = ArgumentCaptor.forClass(TabModelSelectorObserver.class);
        orchestrator.doDeclutterPass(oldOrch);
        verify(oldSelector).addObserver(oldSelectorObs.capture());

        when(oldOrch.isDestroyed()).thenReturn(true);
        ArchivedTabModelOrchestrator.unregisterTabModelOrchestrator(oldOrch);
        verify(mMockTabPersistencePolicy).setTabContentManager(null);
        verify(mockArchivedTabModel).setTabContentManager(null);

        oldSelectorObs.getValue().onTabStateInitialized();
        verify(mMockTabArchiver, never()).doArchivePass(any());
        verify(oldOrch, never()).onDeclutterPassCompleted();

        // Re-registering rebinds TabContentManager; destroying mid-declutter resumes only the
        // archived store and skips callbacks on the destroyed orchestrator.
        TabContentManager newManager = mock(TabContentManager.class);
        var newOrch = createMockActivityOrchestrator(mMockProfile, newManager);
        stubSelector(newOrch, /* tabStateInitialized= */ true);
        TabPersistentStore newStore = mock(TabPersistentStore.class);
        when(newOrch.getTabPersistentStore()).thenReturn(newStore);
        ArchivedTabModelOrchestrator.registerActivityOrchestrator(newOrch);
        verify(mMockTabPersistencePolicy).setTabContentManager(newManager);
        verify(mockArchivedTabModel).setTabContentManager(newManager);

        var archiverObs = ArgumentCaptor.forClass(TabArchiver.Observer.class);
        orchestrator.doDeclutterPass(newOrch);
        verify(mMockTabArchiver).addObserver(archiverObs.capture());

        when(newOrch.isDestroyed()).thenReturn(true);
        ArchivedTabModelOrchestrator.unregisterTabModelOrchestrator(newOrch);
        archiverObs.getValue().onDeclutterPassCompleted();

        verify(mMockTabPersistentStore).resumeSaveTabList();
        verify(newStore, never()).resumeSaveTabList();
        verify(newOrch, never()).onDeclutterPassCompleted();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testTabWindowManagerObserver_DestroysProfileMapOnAllWindowsDestroyed() {
        ArchivedTabModelOrchestrator.setInstanceForTesting(null);
        TabWindowManager mockTabWindowManager = mock(TabWindowManager.class);
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mockTabWindowManager);

        var orchestrator = createProfileOrchestrator(true, mMockTabArchiver);
        ArgumentCaptor<TabWindowManager.Observer> observerCaptor =
                ArgumentCaptor.forClass(TabWindowManager.Observer.class);
        verify(mockTabWindowManager).addObserver(observerCaptor.capture());

        // Survives activity orchestrator unregister and re-register while windows remain alive.
        TabbedModeTabModelOrchestrator oldOrch =
                createMockActivityOrchestrator(mMockProfile, mock(TabContentManager.class));
        ArchivedTabModelOrchestrator.registerActivityOrchestrator(oldOrch);
        ArchivedTabModelOrchestrator.unregisterTabModelOrchestrator(oldOrch);
        TabbedModeTabModelOrchestrator newOrch =
                createMockActivityOrchestrator(mMockProfile, mock(TabContentManager.class));
        ArchivedTabModelOrchestrator.registerActivityOrchestrator(newOrch);

        assertSame(
                orchestrator,
                ArchivedTabModelOrchestrator.getIfInstantiatedForProfile(mMockProfile));
        assertFalse(orchestrator.isDestroyed());

        observerCaptor.getValue().onAllWindowsDestroyed();

        assertTrue(orchestrator.isDestroyed());
        assertNull(ArchivedTabModelOrchestrator.getIfInstantiatedForProfile(mMockProfile));
        verify(mockTabWindowManager).removeObserver(observerCaptor.getValue());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testResetTabWindowManagerSingleton_DestroysProfileMap() {
        ArchivedTabModelOrchestrator.setInstanceForTesting(null);
        TabWindowManagerSingleton.resetTabModelSelectorFactoryForTesting();

        var orchestrator = createProfileOrchestrator(true, mMockTabArchiver);
        assertSame(
                orchestrator,
                ArchivedTabModelOrchestrator.getIfInstantiatedForProfile(mMockProfile));

        TabWindowManagerSingleton.resetTabModelSelectorFactoryForTesting();

        assertTrue(orchestrator.isDestroyed());
        assertNull(ArchivedTabModelOrchestrator.getIfInstantiatedForProfile(mMockProfile));

        // Replacing the live TabWindowManager instance in tests also tears down the map.
        var replacedOrchestrator = createProfileOrchestrator(true, mMockTabArchiver);
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mock(TabWindowManager.class));
        assertTrue(replacedOrchestrator.isDestroyed());
        assertNull(ArchivedTabModelOrchestrator.getIfInstantiatedForProfile(mMockProfile));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testRegisterActivityOrchestrator_RebindsHistoricalObserverBeforeDeferredStartup() {
        ArchivedTabModelOrchestrator.setInstanceForTesting(null);
        HistoricalTabModelObserver historicalObserver = mock(HistoricalTabModelObserver.class);
        var orchestrator = createProfileOrchestrator(true, mMockTabArchiver);
        orchestrator.setHistoricalTabModelObserverForTesting(historicalObserver);

        TabbedModeTabModelOrchestrator oldOrch =
                createMockActivityOrchestrator(mMockProfile, mock(TabContentManager.class));
        Supplier<@Nullable TabModel> oldSupplier = () -> mock(TabModel.class);
        when(oldOrch.getArchivedHistoricalObserverSupplier()).thenReturn(oldSupplier);
        ArchivedTabModelOrchestrator.registerActivityOrchestrator(oldOrch);
        verify(historicalObserver).addSecondaryTabModelSupplier(oldSupplier);

        // Simulate Activity teardown before recreate, removing the old regular TabModel supplier.
        ArchivedTabModelOrchestrator.unregisterTabModelOrchestrator(oldOrch);
        verify(historicalObserver).removeSecondaryTabModelSupplier(oldSupplier);

        // Simulate replacement Activity registering in onNativeLibraryReady before deferred
        // startup; the historical observer supplier is rebound.
        TabbedModeTabModelOrchestrator newOrch =
                createMockActivityOrchestrator(mMockProfile, mock(TabContentManager.class));
        Supplier<@Nullable TabModel> newSupplier = () -> mock(TabModel.class);
        when(newOrch.getArchivedHistoricalObserverSupplier()).thenReturn(newSupplier);
        ArchivedTabModelOrchestrator.registerActivityOrchestrator(newOrch);
        verify(historicalObserver).addSecondaryTabModelSupplier(newSupplier);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testRegisterTabModelOrchestrator_FromRecreating_SkipsInitialArchivePass() {
        ArchivedTabModelOrchestrator.setInstanceForTesting(null);
        when(mMockTabModelSelector.isTabStateInitialized()).thenReturn(true);
        var orchestrator =
                createProfileOrchestrator(/* tabStateInitialized= */ true, mMockTabArchiver);
        orchestrator.getTabArchiveSettings().setArchiveEnabled(true);

        TabbedModeTabModelOrchestrator recreatedOrch =
                createMockActivityOrchestrator(mMockProfile, mock(TabContentManager.class));
        TabModelSelectorBase recreatedSelector =
                stubSelector(recreatedOrch, /* tabStateInitialized= */ false);
        when(recreatedOrch.getTabPersistentStore()).thenReturn(mock(TabPersistentStore.class));
        when(recreatedOrch.isFromRecreating()).thenReturn(true);

        ArgumentCaptor<TabModelSelectorObserver> selectorObs =
                ArgumentCaptor.forClass(TabModelSelectorObserver.class);
        orchestrator.registerTabModelOrchestrator(recreatedOrch);
        verify(recreatedSelector).addObserver(selectorObs.capture());
        verify(mMockTabArchiver, never()).doArchivePass(any());
        verify(mMockTabArchiver, never()).onArchivePassSkipped();
        verify(recreatedOrch, never()).onDeclutterPassCompleted();

        when(recreatedSelector.isTabStateInitialized()).thenReturn(true);
        selectorObs.getValue().onTabStateInitialized();

        verify(mMockTabArchiver, never()).doArchivePass(any());
        verify(mMockTabArchiver).onArchivePassSkipped();
        verify(recreatedOrch).onDeclutterPassCompleted();

        // Subsequent recurring declutter pass on the same recreated orchestrator still archives.
        orchestrator.doDeclutterPass(recreatedOrch);
        verify(mMockTabArchiver).doArchivePass(recreatedSelector);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testPerformTeardown_SnapshotsArchivedTabIdsAfterSaveState() {
        stubValidProfile(mMockProfile);
        TabWindowManager mockTabWindowManager = mock(TabWindowManager.class);
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mockTabWindowManager);

        // Non-empty archived model snapshots all tab IDs after saveState().
        ArchivedTabModelOrchestrator orchestrator =
                ArchivedTabModelOrchestrator.getForProfile(mMockProfile);
        TabModelSelectorBase selector =
                initOrchestratorForTeardownTest(
                        orchestrator,
                        /* tabStateInitialized= */ true,
                        /* stubModels= */ true,
                        101,
                        202);

        orchestrator.performTeardownForTesting();

        InOrder inOrder = inOrder(mMockTabPersistentStore, mockTabWindowManager);
        inOrder.verify(mMockTabPersistentStore).saveState();
        inOrder.verify(mockTabWindowManager)
                .onArchivedTabModelSelectorDestroyed(selector, Set.of(101, 202));

        // Empty initialized archived model snapshots an empty non-null Set, NOT null.
        ArchivedTabModelOrchestrator.destroyProfileKeyedMap();
        clearInvocations(mockTabWindowManager, mMockTabPersistentStore);
        ArchivedTabModelOrchestrator emptyOrchestrator =
                ArchivedTabModelOrchestrator.getForProfile(mMockProfile);
        TabModelSelectorBase emptySelector =
                initOrchestratorForTeardownTest(
                        emptyOrchestrator, /* tabStateInitialized= */ true, /* stubModels= */ true);

        emptyOrchestrator.performTeardownForTesting();

        verify(mockTabWindowManager)
                .onArchivedTabModelSelectorDestroyed(emptySelector, Collections.emptySet());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testPerformTeardown_MidRestoreOrStaleOwner_PassesNullSnapshot() {
        stubValidProfile(mMockProfile);
        TabWindowManager mockTabWindowManager = mock(TabWindowManager.class);
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mockTabWindowManager);

        // Case 1: Mid-restore (tab state not initialized) -> null snapshot.
        ArchivedTabModelOrchestrator midRestoreOrchestrator =
                ArchivedTabModelOrchestrator.getForProfile(mMockProfile);
        TabModelSelectorBase midRestoreSelector =
                initOrchestratorForTeardownTest(
                        midRestoreOrchestrator,
                        /* tabStateInitialized= */ false,
                        /* stubModels= */ false);

        midRestoreOrchestrator.performTeardownForTesting();

        verify(mMockTabPersistentStore, never()).saveState();
        verify(midRestoreSelector, never()).getModels();
        verify(mockTabWindowManager).onArchivedTabModelSelectorDestroyed(midRestoreSelector, null);

        // Case 2: Stale non-owner instance -> null snapshot and no saveState().
        ArchivedTabModelOrchestrator.destroyProfileKeyedMap();
        clearInvocations(mockTabWindowManager, mMockTabPersistentStore);
        ArchivedTabModelOrchestrator activeOrchestrator =
                ArchivedTabModelOrchestrator.getForProfile(mMockProfile);
        ArchivedTabModelOrchestrator staleOrchestrator =
                new ArchivedTabModelOrchestrator(mMockProfile);
        TabModelSelectorBase staleSelector =
                initOrchestratorForTeardownTest(
                        staleOrchestrator,
                        /* tabStateInitialized= */ true,
                        /* stubModels= */ false);

        staleOrchestrator.performTeardownForTesting();

        verify(mMockTabPersistentStore, never()).saveState();
        verify(staleSelector, never()).getModels();
        verify(mockTabWindowManager).onArchivedTabModelSelectorDestroyed(staleSelector, null);
        assertSame(
                activeOrchestrator,
                ArchivedTabModelOrchestrator.getIfInstantiatedForProfile(mMockProfile));
    }

    private void stubValidProfile(Profile profile) {
        when(profile.isNativeInitialized()).thenReturn(true);
        when(profile.getOriginalProfile()).thenReturn(profile);
    }

    private TabModelSelectorBase initOrchestratorForTeardownTest(
            ArchivedTabModelOrchestrator orchestrator,
            boolean tabStateInitialized,
            boolean stubModels,
            int... tabIds) {
        TabModelSelectorBase selector = mock(TabModelSelectorBase.class);
        if (stubModels) {
            MockTabModel archivedModel = new MockTabModel(mMockProfile, /* delegate= */ null);
            for (int tabId : tabIds) {
                archivedModel.addTab(tabId);
            }
            when(selector.getModels()).thenReturn(List.of(archivedModel));
        }
        orchestrator.initForTesting(
                selector,
                mMockTabPersistentStore,
                mMockTabPersistencePolicy,
                mMockShadowTabPersistentStore);
        orchestrator.setOriginalProfileTokenForTesting(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN);
        orchestrator.markTabModelsInitialized();
        if (tabStateInitialized) {
            orchestrator.setTabStateInitializedForTesting(true);
        }
        return selector;
    }

    private void runBrowsingDataAndExpectOutcome(
            Callback<@Nullable Destroyable> onReady,
            @ArchivedTabModelOrchestrator.ArchivedTabsClearBrowsingDataOutcome int outcome) {
        try (var ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Tabs.ArchivedTabs.ClearBrowsingData.Outcome", outcome)) {
            ArchivedTabModelOrchestrator.runWithArchivedTabsReadyForBrowsingData(
                    mMockProfile, onReady);
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    @SuppressWarnings("unchecked")
    public void testRunWithArchivedTabsReadyForBrowsingData_earlyExitsAndSync() {
        stubValidProfile(mMockProfile);
        Callback<@Nullable Destroyable> onReady = mock(Callback.class);

        // Fast-skip when uninstantiated and archived tab count is 0.
        TabArchiveSettings.getInstance().setArchivedTabCount(0);
        runBrowsingDataAndExpectOutcome(onReady, ArchivedTabsClearBrowsingDataOutcome.FAST_SKIP);
        verify(onReady).onResult(null);
        assertFalse(ArchivedTabModelOrchestrator.isInstantiatedForProfile(mMockProfile));

        // Uninstantiated with archivedTabCount > 0 (missing TabContentManager) -> NO_ORCHESTRATOR.
        clearInvocations(onReady);
        TabArchiveSettings.getInstance().setArchivedTabCount(1);
        runBrowsingDataAndExpectOutcome(
                onReady, ArchivedTabsClearBrowsingDataOutcome.NO_ORCHESTRATOR);
        verify(onReady).onResult(null);

        // Uninitialized tab models -> NO_ORCHESTRATOR, 0 lease.
        clearInvocations(onReady);
        ArchivedTabModelOrchestrator.setInstanceForTesting(mOrchestrator);
        runBrowsingDataAndExpectOutcome(
                onReady, ArchivedTabsClearBrowsingDataOutcome.NO_ORCHESTRATOR);
        verify(onReady).onResult(null);
        assertEquals(0, mOrchestrator.getLeaseCountForTesting());

        // Ready sync -> READY_SYNC, holds lease until destroyed.
        clearInvocations(onReady);
        mOrchestrator.markTabModelsInitialized();
        mOrchestrator.setTabStateInitializedForTesting(true);
        runBrowsingDataAndExpectOutcome(onReady, ArchivedTabsClearBrowsingDataOutcome.READY_SYNC);
        ArgumentCaptor<@Nullable Destroyable> lease = ArgumentCaptor.forClass(Destroyable.class);
        verify(onReady).onResult(lease.capture());
        assertNotNull(lease.getValue());
        assertEquals(1, mOrchestrator.getLeaseCountForTesting());
        lease.getValue().destroy();
        assertEquals(0, mOrchestrator.getLeaseCountForTesting());

        // Flag disabled -> bypasses lease and records no outcome.
        clearInvocations(onReady);
        FeatureOverrides.disable(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN);
        try (var ignored =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Tabs.ArchivedTabs.ClearBrowsingData.Outcome")
                        .build()) {
            ArchivedTabModelOrchestrator.runWithArchivedTabsReadyForBrowsingData(
                    mMockProfile, onReady);
        }
        verify(onReady).onResult(null);
        assertEquals(0, mOrchestrator.getLeaseCountForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    @SuppressWarnings("unchecked")
    public void testRunWithArchivedTabsReadyForBrowsingData_asyncAndTimeout() {
        stubValidProfile(mMockProfile);
        String outcomeHist = "Tabs.ArchivedTabs.ClearBrowsingData.Outcome";
        String waitHist = "Tabs.ArchivedTabs.ClearBrowsingData.WaitTimeMs";
        ArchivedTabModelOrchestrator.setInstanceForTesting(mOrchestrator);
        mOrchestrator.markTabModelsInitialized();
        Callback<@Nullable Destroyable> onReady = mock(Callback.class);

        // Async init posts onReady(lease) rather than running inline; 10s advance doesn't re-fire.
        ArchivedTabModelOrchestrator.runWithArchivedTabsReadyForBrowsingData(mMockProfile, onReady);
        assertEquals(1, mOrchestrator.getLeaseCountForTesting());
        try (var ignored =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                outcomeHist, ArchivedTabsClearBrowsingDataOutcome.READY_ASYNC)
                        .expectAnyRecord(waitHist)
                        .build()) {
            mOrchestrator.setTabStateInitializedForTesting(true);
            verify(onReady, never()).onResult(any());
            ShadowLooper.idleMainLooper();
        }
        ArgumentCaptor<@Nullable Destroyable> lease = ArgumentCaptor.forClass(Destroyable.class);
        verify(onReady, times(1)).onResult(lease.capture());
        assertNotNull(lease.getValue());
        ShadowLooper.idleMainLooper(10_000, TimeUnit.MILLISECONDS);
        verify(onReady, times(1)).onResult(any());
        lease.getValue().destroy();
        assertEquals(0, mOrchestrator.getLeaseCountForTesting());

        // Fresh uninitialized wait: 10s advance -> TIMEOUT, releases lease, late init ignored.
        clearInvocations(onReady);
        mOrchestrator.setTabStateInitializedForTesting(false);
        ArchivedTabModelOrchestrator.runWithArchivedTabsReadyForBrowsingData(mMockProfile, onReady);
        assertEquals(1, mOrchestrator.getLeaseCountForTesting());
        try (var ignored =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(outcomeHist, ArchivedTabsClearBrowsingDataOutcome.TIMEOUT)
                        .expectIntRecord(waitHist, 10_000)
                        .build()) {
            mFakeTimeTestRule.advanceMillis(10_000);
            ShadowLooper.idleMainLooper(10_000, TimeUnit.MILLISECONDS);
        }
        assertEquals(0, mOrchestrator.getLeaseCountForTesting());
        verify(onReady, times(1)).onResult(null);
        mOrchestrator.setTabStateInitializedForTesting(true);
        ShadowLooper.idleMainLooper();
        verify(onReady, times(1)).onResult(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    @SuppressWarnings("unchecked")
    public void testRunWithArchivedTabsReadyForBrowsingData_destroyedWhileWaiting() {
        stubValidProfile(mMockProfile);
        ArchivedTabModelOrchestrator.setInstanceForTesting(mOrchestrator);
        mOrchestrator.markTabModelsInitialized();
        Callback<@Nullable Destroyable> onReady = mock(Callback.class);

        ArchivedTabModelOrchestrator.runWithArchivedTabsReadyForBrowsingData(mMockProfile, onReady);
        assertEquals(1, mOrchestrator.getLeaseCountForTesting());
        try (var ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Tabs.ArchivedTabs.ClearBrowsingData.Outcome",
                        ArchivedTabsClearBrowsingDataOutcome.DESTROYED_WHILE_WAITING)) {
            mOrchestrator.destroy();
            assertEquals(0, mOrchestrator.getLeaseCountForTesting());
            verify(onReady, never()).onResult(any());
            ShadowLooper.idleMainLooper();
        }
        verify(onReady, times(1)).onResult(null);

        // Init completes and posts callback, then orchestrator is destroyed before it runs.
        ArchivedTabModelOrchestrator.setInstanceForTesting(null);
        TabArchiveSettings.getInstance().setArchivedTabCount(1);
        ArchivedTabModelOrchestrator postDestroyed =
                createProfileOrchestrator(/* tabStateInitialized= */ false, mMockTabArchiver);
        clearInvocations(onReady);
        ArchivedTabModelOrchestrator.runWithArchivedTabsReadyForBrowsingData(mMockProfile, onReady);
        try (var ignored =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Tabs.ArchivedTabs.ClearBrowsingData.Outcome",
                                ArchivedTabsClearBrowsingDataOutcome.DESTROYED_WHILE_WAITING)
                        .expectAnyRecord("Tabs.ArchivedTabs.ClearBrowsingData.WaitTimeMs")
                        .build()) {
            postDestroyed.setTabStateInitializedForTesting(true);
            postDestroyed.destroy();
            assertEquals(1, postDestroyed.getLeaseCountForTesting());
            ShadowLooper.idleMainLooper();
        }
        assertEquals(0, postDestroyed.getLeaseCountForTesting());
        verify(onReady, times(1)).onResult(null);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testBrowsingDataDelegateServiceImpl() {
        BrowsingDataBridge.Natives mockJni = mock(BrowsingDataBridge.Natives.class);
        BrowsingDataBridgeJni.setInstanceForTesting(mockJni);
        BrowsingDataBridge.OnClearBrowsingDataListener listener =
                mock(BrowsingDataBridge.OnClearBrowsingDataListener.class);
        int[] tabs = {BrowsingDataType.TABS};
        ArgumentCaptor<BrowsingDataBridge.OnClearBrowsingDataListener> jniListener =
                ArgumentCaptor.forClass(BrowsingDataBridge.OnClearBrowsingDataListener.class);

        ArchivedTabModelOrchestrator profileOrch =
                createProfileOrchestrator(/* tabStateInitialized= */ true, mMockTabArchiver);
        BrowsingDataBridge.getForProfile(mMockProfile)
                .clearBrowsingData(listener, tabs, TimePeriod.ALL_TIME);
        assertEquals(1, profileOrch.getLeaseCountForTesting());
        verify(mockJni)
                .clearBrowsingData(
                        eq(mMockProfile),
                        jniListener.capture(),
                        eq(tabs),
                        eq(TimePeriod.ALL_TIME),
                        any(),
                        any());
        jniListener.getValue().onBrowsingDataCleared();
        assertEquals(0, profileOrch.getLeaseCountForTesting());
        verify(listener).onBrowsingDataCleared();

        ArchivedTabModelOrchestrator.destroyProfileKeyedMap();
        TabArchiveSettings.getInstance().setArchivedTabCount(1);
        BrowsingDataBridge.getForProfile(mMockProfile)
                .clearBrowsingData(listener, tabs, TimePeriod.ALL_TIME);
        verify(mockJni)
                .clearBrowsingData(
                        eq(mMockProfile),
                        eq(listener),
                        eq(tabs),
                        eq(TimePeriod.ALL_TIME),
                        any(),
                        any());
    }

    private static class UnarchiveUndoTestFixture {
        public final List<TabModelSelectorObserver> selectorObservers = new ArrayList<>();
        public ArchivedTabModelOrchestrator orchestrator;
        public MockTabModel regularTabModel;
        public MockTabModel archivedTabModel;
        public MockTab archivedTab;
        public TabArchiver mockArchiver;
        public TabModelSelector selector;
        public TabCreator regularCreator;
    }

    private @Nullable UndoClosureCallback unarchiveThroughDelegate(TabModelSelector selector) {
        return ArchivedTabModelOrchestrator.createCloseAllTabsDelegate(selector)
                .unarchiveAndGetUndoCallback();
    }

    private TabbedModeTabModelOrchestrator createMockActivityOrchestrator(
            @Nullable Profile profile, @Nullable TabContentManager tabContentManager) {
        TabbedModeTabModelOrchestrator orchestrator = mock(TabbedModeTabModelOrchestrator.class);
        if (profile != null) when(orchestrator.getOriginalProfile()).thenReturn(profile);
        if (tabContentManager != null) {
            when(orchestrator.getTabContentManager()).thenReturn(tabContentManager);
        }
        return orchestrator;
    }

    private TabModelSelectorBase stubSelector(
            TabbedModeTabModelOrchestrator orchestrator, boolean tabStateInitialized) {
        TabModelSelectorBase selector = mock(TabModelSelectorBase.class);
        when(orchestrator.getTabModelSelector()).thenReturn(selector);
        if (tabStateInitialized) {
            when(selector.isTabStateInitialized()).thenReturn(true);
        }
        return selector;
    }

    private TabCreator stubTabCreator(TabModelSelectorBase selector) {
        TabCreatorManager creatorManager = mock(TabCreatorManager.class);
        TabCreator creator = mock(TabCreator.class);
        when(selector.getTabCreatorManager()).thenReturn(creatorManager);
        when(creatorManager.getTabCreator(false)).thenReturn(creator);
        return creator;
    }

    private ArchivedTabModelOrchestrator createProfileOrchestrator(
            boolean tabStateInitialized, TabArchiver archiver) {
        stubValidProfile(mMockProfile);
        ArchivedTabModelOrchestrator orchestrator =
                ArchivedTabModelOrchestrator.getForProfile(mMockProfile);
        orchestrator.initForTesting(
                mMockTabModelSelector,
                mMockTabPersistentStore,
                mMockTabPersistencePolicy,
                mMockShadowTabPersistentStore);
        orchestrator.setArchivedTabCreatorForTesting(mMockArchivedTabCreator);
        orchestrator.setWindowAndroidForTesting(mMockWindowAndroid);
        orchestrator.setSessionStateCryptorForTesting(mMockSessionStateCryptor);
        orchestrator.setTabGroupSyncServiceForTesting(mMockTabGroupSyncService);
        orchestrator.setOriginalProfileTokenForTesting(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN);
        orchestrator.markTabModelsInitialized();
        orchestrator.setTabStateInitializedForTesting(tabStateInitialized);
        orchestrator.setTabArchiverForTesting(archiver);
        return orchestrator;
    }

    private UnarchiveUndoTestFixture setUpUnarchiveUndoTestFixture() {
        UnarchiveUndoTestFixture fixture = new UnarchiveUndoTestFixture();
        fixture.regularTabModel = new MockTabModel(mMockProfile, /* delegate= */ null);
        fixture.regularTabModel.addTab(10);
        fixture.archivedTabModel = new MockTabModel(mMockProfile, /* delegate= */ null);
        fixture.archivedTab = fixture.archivedTabModel.addTab(20);
        when(mMockTabModelSelector.getModel(/* incognito= */ false))
                .thenReturn(fixture.archivedTabModel);

        fixture.mockArchiver = mock(TabArchiver.class);
        fixture.orchestrator =
                createProfileOrchestrator(/* tabStateInitialized= */ true, fixture.mockArchiver);

        fixture.selector = mock(TabModelSelector.class);
        TabCreatorManager creatorManager = mock(TabCreatorManager.class);
        fixture.regularCreator = mock(TabCreator.class);
        when(fixture.selector.getModel(/* incognito= */ false)).thenReturn(fixture.regularTabModel);
        when(fixture.selector.getTabCreatorManager()).thenReturn(creatorManager);
        when(creatorManager.getTabCreator(/* incognito= */ false))
                .thenReturn(fixture.regularCreator);
        doAnswer(
                        inv -> {
                            List<Tab> tabs = inv.getArgument(1);
                            for (Tab tab : tabs) {
                                fixture.archivedTabModel.removeTab(tab);
                                fixture.regularTabModel.addTab(
                                        tab,
                                        /* index= */ 0,
                                        TabLaunchType.FROM_RESTORE,
                                        TabCreationState.FROZEN_ON_RESTORE);
                            }
                            return null;
                        })
                .when(fixture.mockArchiver)
                .unarchiveAndRestoreTabs(eq(fixture.regularCreator), any(), eq(true), eq(false));
        return fixture;
    }

    private ArchivedTabModelOrchestrator startAsyncUndoAfterTeardown(
            UnarchiveUndoTestFixture fixture, TabArchiver nextArchiver) {
        return startAsyncUndoAfterTeardown(
                fixture, nextArchiver, identityTabIdMap(fixture.archivedTab.getId()));
    }

    private ArchivedTabModelOrchestrator startAsyncUndoAfterTeardown(
            UnarchiveUndoTestFixture fixture,
            TabArchiver nextArchiver,
            SparseIntArray oldToNewTabIds) {
        UndoClosureCallback undoCallback = unarchiveThroughDelegate(fixture.selector);
        assertNotNull(undoCallback);
        verify(fixture.selector, never()).addObserver(any());
        fixture.orchestrator.performTeardownForTesting();

        doAnswer(
                        inv -> {
                            fixture.selectorObservers.add(inv.getArgument(0));
                            return null;
                        })
                .when(fixture.selector)
                .addObserver(any());
        doAnswer(
                        inv -> {
                            fixture.selectorObservers.remove(inv.getArgument(0));
                            return null;
                        })
                .when(fixture.selector)
                .removeObserver(any());

        ArchivedTabModelOrchestrator nextOrchestrator =
                createProfileOrchestrator(/* tabStateInitialized= */ false, nextArchiver);
        undoCallback.onUndo(oldToNewTabIds);
        undoCallback.onUndo(oldToNewTabIds);
        assertEquals(1, nextOrchestrator.getLeaseCountForTesting());
        assertEquals(1, fixture.selectorObservers.size());
        return nextOrchestrator;
    }

    private static SparseIntArray identityTabIdMap(int... tabIds) {
        SparseIntArray map = new SparseIntArray(tabIds.length);
        for (int id : tabIds) {
            map.put(id, id);
        }
        return map;
    }

    private static SparseIntArray tabIdMap(int... oldNewPairs) {
        assertEquals(0, oldNewPairs.length % 2);
        SparseIntArray map = new SparseIntArray(oldNewPairs.length / 2);
        for (int i = 0; i < oldNewPairs.length; i += 2) {
            map.put(oldNewPairs[i], oldNewPairs[i + 1]);
        }
        return map;
    }
}
