// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.tabmodel;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.ActivityManager;
import android.content.Context;
import android.content.ContextWrapper;
import android.util.Pair;

import androidx.test.core.app.ApplicationProvider;

import org.jni_zero.JniUniquePtr;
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
import org.robolectric.Robolectric;
import org.robolectric.shadow.api.Shadow;
import org.robolectric.shadows.ShadowContextImpl;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Holder;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.task.AsyncTask;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.DeferredStartupHandler;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.PersistedInstanceType;
import org.chromium.chrome.browser.multiwindow.MultiWindowTestUtils;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.recent_tabs.RecentlyClosedBridge;
import org.chromium.chrome.browser.recent_tabs.RecentlyClosedBridgeJni;
import org.chromium.chrome.browser.session_crypto.SessionStateCryptor;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabArchiveSettings;
import org.chromium.chrome.browser.tab.TabStateStorageService;
import org.chromium.chrome.browser.tab.TabStateStorageServiceFactory;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabmodel.MismatchedIndicesHandler;
import org.chromium.chrome.browser.tabmodel.NextTabPolicy.NextTabPolicySupplier;
import org.chromium.chrome.browser.tabmodel.SupportedProfileType;
import org.chromium.chrome.browser.tabmodel.TabCreatorManager;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelJniBridge;
import org.chromium.chrome.browser.tabmodel.TabModelJniBridgeJni;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorBase;
import org.chromium.chrome.browser.tabmodel.TabPersistentStoreImpl;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.ui.modaldialog.ModalDialogManager;

import java.io.DataInputStream;
import java.util.ArrayList;
import java.util.List;
import java.util.function.Supplier;

/** Tests for {@link TabbedModeTabModelOrchestrator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabbedModeTabModelOrchestratorUnitTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private TabCreatorManager mTabCreatorManager;
    @Mock private ProfileProvider mProfileProvider;
    @Mock private Profile mProfile;
    @Mock private NextTabPolicySupplier mNextTabPolicySupplier;
    @Mock private MismatchedIndicesHandler mMismatchedIndicesHandler;
    @Mock private ActivityLifecycleDispatcher mActivityLifecycleDispatcher;
    @Mock private ArchivedTabModelOrchestrator mArchivedTabModelOrchestrator;
    @Mock private Destroyable mDeclutterLease;
    @Mock private TabContentManager mTabContentManager;
    @Mock private DeferredStartupHandler mDeferredStartupHandler;
    @Mock private TabModelJniBridge.Natives mTabModelJniBridgeJni;
    @Mock private RecentlyClosedBridge.Natives mRecentlyClosedBridgeJni;
    @Mock private TabWindowManager mTabWindowManager;
    @Mock private TabModelSelectorBase mTabModelSelector;
    @Mock private TabModel mTabModel;
    @Mock private Tab mTab;
    @Mock private TabStateStorageService mTabStateStorageService;
    @Mock private PersistentStoreCleaner mPersistentStoreCleaner;
    @Captor private ArgumentCaptor<Runnable> mRunnableCaptor;
    @Captor private ArgumentCaptor<Supplier<TabModel>> mSupplierCaptor;

    private ChromeTabbedActivity mChromeActivity;
    private final OneshotSupplierImpl<ProfileProvider> mProfileProviderSupplier =
            new OneshotSupplierImpl<>();
    private SessionStateCryptor mSessionStateCryptor;
    private final List<TabModelJniBridge> mInitializedTabModels = new ArrayList<>();
    private long mNextTabModelBridgePtr = 1L;
    private JniUniquePtr<RecentlyClosedBridge.NativeRecentlyClosedTabsBridge>
            mNativeRecentlyClosedBridge;
    private final SettableNonNullObservableSupplier<Boolean> mDeferredStartupPostedSupplier =
            ObservableSuppliers.createNonNull(false);

    // TabbedModeTabModelOrchestrator running on Android S where tab merging into other instance
    // is not performed.
    private class TabbedModeTabModelOrchestratorApi31 extends TabbedModeTabModelOrchestrator {
        public TabbedModeTabModelOrchestratorApi31() {
            super(
                    /* tabMergingEnabled= */ false,
                    mActivityLifecycleDispatcher,
                    mSessionStateCryptor,
                    ObservableSuppliers.createNonNull(false),
                    /* isFromRecreating= */ false,
                    mDeferredStartupPostedSupplier);
        }

        @Override
        protected boolean isMultiInstanceApi31Enabled() {
            return true;
        }
    }

    @Before
    public void setUp() {
        mChromeActivity = Robolectric.buildActivity(ChromeTabbedActivity.class).get();
        mProfileProviderSupplier.set(mProfileProvider);
        when(mProfile.isNativeInitialized()).thenReturn(true);
        when(mProfileProvider.getOriginalProfile()).thenReturn(mProfile);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mTabModel.getCurrentTabSupplier()).thenReturn(ObservableSuppliers.alwaysNull());
        when(mTabModelSelector.getCurrentTabModelSupplier())
                .thenReturn(ObservableSuppliers.createMonotonic(mTabModel));
        when(mTabModelSelector.getProfile(anyBoolean())).thenReturn(mProfile);
        when(mArchivedTabModelOrchestrator.acquireLease(anyInt())).thenReturn(mDeclutterLease);
        mSessionStateCryptor = new SessionStateCryptor();
        TabModelJniBridgeJni.setInstanceForTesting(mTabModelJniBridgeJni);
        when(mTabModelJniBridgeJni.init(any(), any(), anyInt(), any(), anyInt()))
                .thenAnswer(
                        inv -> {
                            mInitializedTabModels.add(inv.getArgument(0));
                            return JniUniquePtr.createForTesting(mNextTabModelBridgePtr++);
                        });
        RecentlyClosedBridgeJni.setInstanceForTesting(mRecentlyClosedBridgeJni);
        mNativeRecentlyClosedBridge = JniUniquePtr.createForTesting(1L);
        when(mRecentlyClosedBridgeJni.init(any(), any())).thenReturn(mNativeRecentlyClosedBridge);
        TabStateStorageServiceFactory.setForTesting(mTabStateStorageService);
        when(mTabStateStorageService.generateKey(any())).thenReturn(new byte[1]);
        PersistentStoreCleanerFactory.setForTesting(mPersistentStoreCleaner);
    }

    @After
    public void tearDown() {
        // TabbedModeTabModelOrchestrator gets a new TabModelSelector from TabWindowManagerSingleton
        // for every test case, so TabWindowManagerSingleton has to be reset to avoid running out of
        // assignment slots.
        mNativeRecentlyClosedBridge.destroy();
        ArchivedTabModelOrchestrator.destroyProfileKeyedMap();
        for (TabModelJniBridge model : mInitializedTabModels) {
            if (model.isNativeInitialized()) {
                model.destroy();
            }
        }
        ArchivedTabModelOrchestrator.setInstanceForTesting(null);
        TabArchiveSettings.getInstance().resetSettingsForTesting();
        TabWindowManagerSingleton.resetTabModelSelectorFactoryForTesting();
        MultiWindowTestUtils.resetInstanceInfo();
    }

    @Test
    @Feature({"TabPersistentStore"})
    public void testMergeTabsOnStartupAfterUpgradeToMultiInstanceSupport() {
        // If there is no instance, this is the first startup since upgrading to multi-instance-
        // supported version. Any tab state file left in the previous version should be
        // taken into account so as not to lose tabs in it.
        assertEquals(0, MultiWindowUtils.getInstanceCount(PersistedInstanceType.ANY));
        TabbedModeTabModelOrchestrator orchestrator = new TabbedModeTabModelOrchestratorApi31();
        orchestrator.createTabModels(
                mChromeActivity,
                mModalDialogManager,
                mProfileProviderSupplier,
                mTabCreatorManager,
                mNextTabPolicySupplier,
                mMismatchedIndicesHandler,
                0,
                SupportedProfileType.MIXED);
        List<Pair<AsyncTask<DataInputStream>, String>> tabStatesToMerge;
        TabPersistentStoreImpl tabPersistentStore =
                (TabPersistentStoreImpl) orchestrator.getTabPersistentStore();
        tabStatesToMerge = tabPersistentStore.getTabListToMergeTasksForTesting();
        assertFalse("Should have a tab state file to merge", tabStatesToMerge.isEmpty());

        MultiWindowTestUtils.enableMultiInstance();
        MultiWindowTestUtils.createInstance(/* instanceId= */ 0, "https://url.com", 1, 57);
        assertEquals(1, MultiWindowUtils.getInstanceCount(PersistedInstanceType.ANY));

        // Once an instance is created, no more merging is allowed.
        orchestrator = new TabbedModeTabModelOrchestratorApi31();
        orchestrator.createTabModels(
                mChromeActivity,
                mModalDialogManager,
                mProfileProviderSupplier,
                mTabCreatorManager,
                mNextTabPolicySupplier,
                mMismatchedIndicesHandler,
                1,
                SupportedProfileType.MIXED);
        tabPersistentStore = (TabPersistentStoreImpl) orchestrator.getTabPersistentStore();
        tabStatesToMerge = tabPersistentStore.getTabListToMergeTasksForTesting();
        assertTrue("Should not have any tab state file to merge", tabStatesToMerge.isEmpty());
    }

    @Test
    @Feature({"TabPersistentStore"})
    public void testNoMergeOnStartupIfMigrationAlreadyRan() {
        // If file migration has already run, no more merging is allowed even if there is no
        // instance (e.g. all instances are swiped away).
        assertEquals(0, MultiWindowUtils.getInstanceCount(PersistedInstanceType.ANY));
        ChromeSharedPreferences.getInstance()
                .writeBoolean(
                        ChromePreferenceKeys.TABMODEL_HAS_RUN_MULTI_INSTANCE_FILE_MIGRATION, true);

        TabbedModeTabModelOrchestrator orchestrator = new TabbedModeTabModelOrchestratorApi31();
        orchestrator.createTabModels(
                mChromeActivity,
                mModalDialogManager,
                mProfileProviderSupplier,
                mTabCreatorManager,
                mNextTabPolicySupplier,
                mMismatchedIndicesHandler,
                0,
                SupportedProfileType.MIXED);
        TabPersistentStoreImpl tabPersistentStore =
                (TabPersistentStoreImpl) orchestrator.getTabPersistentStore();
        List<Pair<AsyncTask<DataInputStream>, String>> tabStatesToMerge =
                tabPersistentStore.getTabListToMergeTasksForTesting();
        assertTrue("Should not have any tab state file to merge", tabStatesToMerge.isEmpty());
    }

    @Test
    @Feature({"TabPersistentStore"})
    public void testCreateTabModels_migrationAlreadyRan_skipsGetAppTasks() {
        MultiWindowTestUtils.enableMultiInstance();
        MultiWindowTestUtils.createPersistedInstanceWithoutAppTaskCache(
                /* instanceId= */ 1, /* taskId= */ 42);
        ActivityManager activityManager = mock(ActivityManager.class);
        ShadowContextImpl shadowContext =
                Shadow.extract(
                        ((ContextWrapper) ApplicationProvider.getApplicationContext())
                                .getBaseContext());
        shadowContext.setSystemService(Context.ACTIVITY_SERVICE, activityManager);
        ChromeSharedPreferences.getInstance()
                .writeBoolean(
                        ChromePreferenceKeys.TABMODEL_HAS_RUN_MULTI_INSTANCE_FILE_MIGRATION, true);
        TabbedModeTabModelOrchestrator orchestrator = new TabbedModeTabModelOrchestratorApi31();

        orchestrator.createTabModels(
                mChromeActivity,
                mModalDialogManager,
                mProfileProviderSupplier,
                mTabCreatorManager,
                mNextTabPolicySupplier,
                mMismatchedIndicesHandler,
                0,
                SupportedProfileType.MIXED);

        verify(activityManager, never()).getAppTasks();
    }

    @Test
    public void testCleanupInstance() {
        when(mTabModelSelector.getModel(anyBoolean())).thenReturn(mTabModel);
        when(mTabWindowManager.requestSelector(
                        any(), any(), any(), any(), any(), any(), anyInt(), anyInt()))
                .thenReturn(new Pair<>(0, mTabModelSelector));
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);

        TabbedModeTabModelOrchestrator orchestrator = new TabbedModeTabModelOrchestratorApi31();
        orchestrator.createTabModels(
                mChromeActivity,
                mModalDialogManager,
                mProfileProviderSupplier,
                mTabCreatorManager,
                mNextTabPolicySupplier,
                mMismatchedIndicesHandler,
                0,
                SupportedProfileType.MIXED);

        orchestrator.cleanupInstance(1);
        verify(mPersistentStoreCleaner).cleanWindowForUnavailableStores(1, orchestrator);
    }

    @Test
    public void testDestroy() {
        when(mTabModel.getProfile()).thenReturn(mProfile);
        when(mTabModel.getCurrentTabSupplier()).thenReturn(ObservableSuppliers.createNullable());
        when(mTabModelSelector.getModel(anyBoolean())).thenReturn(mTabModel);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mTabWindowManager.requestSelector(
                        any(), any(), any(), any(), any(), any(), anyInt(), anyInt()))
                .thenReturn(new Pair<>(0, mTabModelSelector));
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);
        ArchivedTabModelOrchestrator.setInstanceForTesting(mArchivedTabModelOrchestrator);
        DeferredStartupHandler.setInstanceForTests(mDeferredStartupHandler);

        TabbedModeTabModelOrchestrator orchestrator = new TabbedModeTabModelOrchestratorApi31();
        orchestrator.createTabModels(
                mChromeActivity,
                mModalDialogManager,
                mProfileProviderSupplier,
                mTabCreatorManager,
                mNextTabPolicySupplier,
                mMismatchedIndicesHandler,
                0,
                SupportedProfileType.MIXED);

        Holder<Boolean> storesInitializedCalled = new Holder<>(false);
        TabModelOrchestratorObserver observer =
                new TabModelOrchestratorObserver() {
                    @Override
                    public void onStoresInitialized() {
                        storesInitializedCalled.onResult(true);
                    }
                };

        orchestrator.addObserver(observer);
        assertFalse(orchestrator.areStoresInitialized());
        assertFalse(storesInitializedCalled.get());

        orchestrator.onNativeLibraryReady(mTabContentManager);
        verify(mPersistentStoreCleaner).scheduleCleanUnusedData(mTabContentManager);

        assertTrue(storesInitializedCalled.get());
        verify(mDeferredStartupHandler).addDeferredTask(mRunnableCaptor.capture());

        mRunnableCaptor.getValue().run();
        verify(mArchivedTabModelOrchestrator)
                .initializeHistoricalTabModelObserver(mSupplierCaptor.capture());

        orchestrator.destroy();
        verify(mArchivedTabModelOrchestrator).onActivityOrchestratorUnregistered(orchestrator);
        verify(mPersistentStoreCleaner).removeTabContentManager(mTabContentManager);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testDeclutterPassCompletionReleasesLease() {
        TabArchiveSettings.getInstance().setArchiveEnabled(/* enabled= */ true);
        when(mTabModel.getProfile()).thenReturn(mProfile);
        when(mTabModelSelector.getModel(anyBoolean())).thenReturn(mTabModel);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mTabWindowManager.requestSelector(
                        any(), any(), any(), any(), any(), any(), anyInt(), anyInt()))
                .thenReturn(new Pair<>(0, mTabModelSelector));
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);
        ArchivedTabModelOrchestrator.setInstanceForTesting(mArchivedTabModelOrchestrator);
        DeferredStartupHandler.setInstanceForTests(mDeferredStartupHandler);

        TabbedModeTabModelOrchestrator orchestrator = new TabbedModeTabModelOrchestratorApi31();
        orchestrator.createTabModels(
                mChromeActivity,
                mModalDialogManager,
                mProfileProviderSupplier,
                mTabCreatorManager,
                mNextTabPolicySupplier,
                mMismatchedIndicesHandler,
                0,
                SupportedProfileType.MIXED);

        orchestrator.onNativeLibraryReady(mTabContentManager);
        verify(mDeferredStartupHandler).addDeferredTask(mRunnableCaptor.capture());

        mRunnableCaptor.getValue().run();
        assertNotNull(orchestrator.getDeclutterLeaseForTesting());

        orchestrator.onDeclutterPassCompleted();
        assertNull(orchestrator.getDeclutterLeaseForTesting());
        verify(mPersistentStoreCleaner, atLeastOnce()).scheduleCleanUnusedData(mTabContentManager);
        orchestrator.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testRecurringDeclutterPassSchedulesAndAcquiresLease() {
        TabArchiveSettings.getInstance().setArchiveEnabled(/* enabled= */ true);
        when(mTabModel.getProfile()).thenReturn(mProfile);
        when(mTabModelSelector.getModel(anyBoolean())).thenReturn(mTabModel);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mTabWindowManager.requestSelector(
                        any(), any(), any(), any(), any(), any(), anyInt(), anyInt()))
                .thenReturn(new Pair<>(0, mTabModelSelector));
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);
        ArchivedTabModelOrchestrator.setInstanceForTesting(mArchivedTabModelOrchestrator);
        DeferredStartupHandler.setInstanceForTests(mDeferredStartupHandler);

        TabbedModeTabModelOrchestrator orchestrator = new TabbedModeTabModelOrchestratorApi31();
        orchestrator.createTabModels(
                mChromeActivity,
                mModalDialogManager,
                mProfileProviderSupplier,
                mTabCreatorManager,
                mNextTabPolicySupplier,
                mMismatchedIndicesHandler,
                0,
                SupportedProfileType.MIXED);

        orchestrator.onNativeLibraryReady(mTabContentManager);
        verify(mDeferredStartupHandler).addDeferredTask(mRunnableCaptor.capture());

        mRunnableCaptor.getValue().run();
        orchestrator.onDeclutterPassCompleted();
        assertNull(orchestrator.getDeclutterLeaseForTesting());

        // Fast-forward scheduled recurring declutter task.
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        assertNotNull(orchestrator.getDeclutterLeaseForTesting());
        verify(mArchivedTabModelOrchestrator)
                .acquireLease(ArchivedTabModelOrchestrator.LeaseReason.RECURRING_DECLUTTER_PASS);
        verify(mArchivedTabModelOrchestrator).doDeclutterPass(orchestrator);

        orchestrator.onDeclutterPassCompleted();
        assertNull(orchestrator.getDeclutterLeaseForTesting());
        orchestrator.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testRecurringDeclutterPassResumesWhenArchiveReEnabled() {
        TabArchiveSettings.getInstance().setArchiveEnabled(/* enabled= */ true);
        RobolectricUtil.runAllBackgroundAndUi();
        when(mTabModel.getProfile()).thenReturn(mProfile);
        when(mTabModelSelector.getModel(anyBoolean())).thenReturn(mTabModel);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mTabWindowManager.requestSelector(
                        any(), any(), any(), any(), any(), any(), anyInt(), anyInt()))
                .thenReturn(new Pair<>(0, mTabModelSelector));
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);
        ArchivedTabModelOrchestrator.setInstanceForTesting(mArchivedTabModelOrchestrator);
        DeferredStartupHandler.setInstanceForTests(mDeferredStartupHandler);

        TabbedModeTabModelOrchestrator orchestrator = new TabbedModeTabModelOrchestratorApi31();
        orchestrator.createTabModels(
                mChromeActivity,
                mModalDialogManager,
                mProfileProviderSupplier,
                mTabCreatorManager,
                mNextTabPolicySupplier,
                mMismatchedIndicesHandler,
                0,
                SupportedProfileType.MIXED);

        orchestrator.onNativeLibraryReady(mTabContentManager);
        verify(mDeferredStartupHandler).addDeferredTask(mRunnableCaptor.capture());

        mRunnableCaptor.getValue().run();
        orchestrator.onDeclutterPassCompleted();

        // Disable archiving before the scheduled recurring task runs. Because the orchestrator is
        // registered, disabling archiving triggers a rescue pass (whose rescue lease is owned by
        // ArchivedTabModelOrchestrator#rescueArchivedTabs).
        TabArchiveSettings.getInstance().setArchiveEnabled(/* enabled= */ false);
        RobolectricUtil.runAllBackgroundAndUi();
        assertNull(orchestrator.getDeclutterLeaseForTesting());
        verify(mArchivedTabModelOrchestrator, never())
                .acquireLease(ArchivedTabModelOrchestrator.LeaseReason.RESCUE_ARCHIVED_TABS);
        verify(mArchivedTabModelOrchestrator).rescueArchivedTabs(orchestrator);
        orchestrator.onRescueArchivedTabsCompleted();
        assertNull(orchestrator.getDeclutterLeaseForTesting());

        // Advancing the scheduled recurring task while archiving is disabled should be a no-op.
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        assertNull(orchestrator.getDeclutterLeaseForTesting());

        // Re-enable archiving in settings; observer should reschedule the recurring declutter pass.
        TabArchiveSettings.getInstance().setArchiveEnabled(/* enabled= */ true);
        RobolectricUtil.runAllBackgroundAndUi();
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        assertNotNull(orchestrator.getDeclutterLeaseForTesting());
        verify(mArchivedTabModelOrchestrator)
                .acquireLease(ArchivedTabModelOrchestrator.LeaseReason.RECURRING_DECLUTTER_PASS);
        verify(mArchivedTabModelOrchestrator).doDeclutterPass(orchestrator);
        orchestrator.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testRescuePassCompletionReleasesLease() {
        when(mTabModel.getProfile()).thenReturn(mProfile);
        when(mTabModelSelector.getModel(anyBoolean())).thenReturn(mTabModel);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mTabWindowManager.requestSelector(
                        any(), any(), any(), any(), any(), any(), anyInt(), anyInt()))
                .thenReturn(new Pair<>(0, mTabModelSelector));
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);
        ArchivedTabModelOrchestrator.setInstanceForTesting(mArchivedTabModelOrchestrator);
        DeferredStartupHandler.setInstanceForTests(mDeferredStartupHandler);

        TabbedModeTabModelOrchestrator orchestrator = new TabbedModeTabModelOrchestratorApi31();
        orchestrator.createTabModels(
                mChromeActivity,
                mModalDialogManager,
                mProfileProviderSupplier,
                mTabCreatorManager,
                mNextTabPolicySupplier,
                mMismatchedIndicesHandler,
                0,
                SupportedProfileType.MIXED);

        orchestrator.onNativeLibraryReady(mTabContentManager);
        verify(mDeferredStartupHandler).addDeferredTask(mRunnableCaptor.capture());

        mRunnableCaptor.getValue().run();
        assertNotNull(orchestrator.getDeclutterLeaseForTesting());

        orchestrator.onRescueArchivedTabsCompleted();
        assertNull(orchestrator.getDeclutterLeaseForTesting());
        verify(mPersistentStoreCleaner, atLeastOnce()).scheduleCleanUnusedData(mTabContentManager);
        orchestrator.destroy();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ARCHIVED_TABS_TEARDOWN)
    public void testDeclutterLeaseDisabledWhenFlagDisabled() {
        when(mTabModel.getProfile()).thenReturn(mProfile);
        when(mTabModelSelector.getModel(anyBoolean())).thenReturn(mTabModel);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mTabWindowManager.requestSelector(
                        any(), any(), any(), any(), any(), any(), anyInt(), anyInt()))
                .thenReturn(new Pair<>(0, mTabModelSelector));
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);
        ArchivedTabModelOrchestrator.setInstanceForTesting(mArchivedTabModelOrchestrator);
        DeferredStartupHandler.setInstanceForTests(mDeferredStartupHandler);

        TabbedModeTabModelOrchestrator orchestrator = new TabbedModeTabModelOrchestratorApi31();
        orchestrator.createTabModels(
                mChromeActivity,
                mModalDialogManager,
                mProfileProviderSupplier,
                mTabCreatorManager,
                mNextTabPolicySupplier,
                mMismatchedIndicesHandler,
                0,
                SupportedProfileType.MIXED);

        orchestrator.onNativeLibraryReady(mTabContentManager);
        verify(mDeferredStartupHandler).addDeferredTask(mRunnableCaptor.capture());

        mRunnableCaptor.getValue().run();
        assertNull(orchestrator.getDeclutterLeaseForTesting());
        verify(mPersistentStoreCleaner).scheduleCleanUnusedData(mTabContentManager);
        orchestrator.destroy();
    }

    @Test
    public void testOnNativeLibraryReadyRegistersActivityOrchestratorImmediately() {
        when(mTabModel.getProfile()).thenReturn(mProfile);
        when(mTabModelSelector.getModel(anyBoolean())).thenReturn(mTabModel);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(false);
        when(mTabWindowManager.requestSelector(
                        any(), any(), any(), any(), any(), any(), anyInt(), anyInt()))
                .thenReturn(new Pair<>(0, mTabModelSelector));
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);
        DeferredStartupHandler.setInstanceForTests(mDeferredStartupHandler);

        TabbedModeTabModelOrchestrator orchestrator = new TabbedModeTabModelOrchestratorApi31();
        orchestrator.createTabModels(
                mChromeActivity,
                mModalDialogManager,
                mProfileProviderSupplier,
                mTabCreatorManager,
                mNextTabPolicySupplier,
                mMismatchedIndicesHandler,
                0,
                SupportedProfileType.MIXED);

        assertFalse(ArchivedTabModelOrchestrator.isOrchestratorRegistered(orchestrator));
        orchestrator.onNativeLibraryReady(mTabContentManager);
        assertTrue(ArchivedTabModelOrchestrator.isOrchestratorRegistered(orchestrator));

        orchestrator.destroy();
        assertFalse(ArchivedTabModelOrchestrator.isOrchestratorRegistered(orchestrator));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.DEFER_ARCHIVED_TAB_MODEL_CREATION)
    public void
            testArchivedTabModelDeferredTask_defersUntilDeferredStartupPostedWhenCurrentTabLoading() {
        when(mTabModelSelector.getCurrentTab()).thenReturn(mTab);
        when(mTab.isLoading()).thenReturn(true);
        TabbedModeTabModelOrchestrator orchestrator = createOrchestratorForDeferredTaskTest();

        orchestrator.onNativeLibraryReady(mTabContentManager);
        verify(mDeferredStartupHandler, never()).addDeferredTask(any());
        verify(mDeferredStartupHandler, never()).queueDeferredTasksOnIdleHandler();
        assertTrue(mDeferredStartupPostedSupplier.hasObservers());

        mDeferredStartupPostedSupplier.set(true);
        verify(mDeferredStartupHandler).addDeferredTask(mRunnableCaptor.capture());
        verify(mDeferredStartupHandler).queueDeferredTasksOnIdleHandler();
        assertFalse(mDeferredStartupPostedSupplier.hasObservers());

        mRunnableCaptor.getValue().run();
        verify(mArchivedTabModelOrchestrator).registerTabModelOrchestrator(orchestrator);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.DEFER_ARCHIVED_TAB_MODEL_CREATION)
    public void testArchivedTabModelDeferredTask_queuesImmediatelyWhenCurrentTabNotLoading() {
        when(mTabModelSelector.getCurrentTab()).thenReturn(mTab);
        when(mTab.isLoading()).thenReturn(false);
        TabbedModeTabModelOrchestrator orchestrator = createOrchestratorForDeferredTaskTest();

        orchestrator.onNativeLibraryReady(mTabContentManager);
        verify(mDeferredStartupHandler).addDeferredTask(mRunnableCaptor.capture());
        verify(mDeferredStartupHandler).queueDeferredTasksOnIdleHandler();
        assertFalse(mDeferredStartupPostedSupplier.hasObservers());

        mRunnableCaptor.getValue().run();
        verify(mArchivedTabModelOrchestrator).registerTabModelOrchestrator(orchestrator);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.DEFER_ARCHIVED_TAB_MODEL_CREATION)
    public void testArchivedTabModelDeferredTask_queuesImmediatelyWhenCurrentTabNull() {
        when(mTabModelSelector.getCurrentTab()).thenReturn(null);
        TabbedModeTabModelOrchestrator orchestrator = createOrchestratorForDeferredTaskTest();

        orchestrator.onNativeLibraryReady(mTabContentManager);
        verify(mDeferredStartupHandler).addDeferredTask(any());
        verify(mDeferredStartupHandler).queueDeferredTasksOnIdleHandler();
        assertFalse(mDeferredStartupPostedSupplier.hasObservers());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.DEFER_ARCHIVED_TAB_MODEL_CREATION)
    public void testArchivedTabModelDeferredTask_queuesImmediatelyWhenFlagDisabled() {
        when(mTabModelSelector.getCurrentTab()).thenReturn(mTab);
        when(mTab.isLoading()).thenReturn(true);
        TabbedModeTabModelOrchestrator orchestrator = createOrchestratorForDeferredTaskTest();

        orchestrator.onNativeLibraryReady(mTabContentManager);
        verify(mDeferredStartupHandler).addDeferredTask(any());
        verify(mDeferredStartupHandler).queueDeferredTasksOnIdleHandler();
        assertFalse(mDeferredStartupPostedSupplier.hasObservers());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.DEFER_ARCHIVED_TAB_MODEL_CREATION)
    public void
            testArchivedTabModelDeferredTask_queuesImmediatelyWhenDeferredStartupAlreadyPosted() {
        when(mTabModelSelector.getCurrentTab()).thenReturn(mTab);
        when(mTab.isLoading()).thenReturn(true);
        mDeferredStartupPostedSupplier.set(true);
        TabbedModeTabModelOrchestrator orchestrator = createOrchestratorForDeferredTaskTest();

        orchestrator.onNativeLibraryReady(mTabContentManager);
        verify(mDeferredStartupHandler).addDeferredTask(any());
        verify(mDeferredStartupHandler).queueDeferredTasksOnIdleHandler();
        assertFalse(mDeferredStartupPostedSupplier.hasObservers());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.DEFER_ARCHIVED_TAB_MODEL_CREATION)
    public void
            testArchivedTabModelDeferredTask_unsubscribesWithoutTouchingDeferredStartupOnDestroy() {
        when(mTabModelSelector.getCurrentTab()).thenReturn(mTab);
        when(mTab.isLoading()).thenReturn(true);
        TabbedModeTabModelOrchestrator orchestrator = createOrchestratorForDeferredTaskTest();

        orchestrator.onNativeLibraryReady(mTabContentManager);
        assertTrue(mDeferredStartupPostedSupplier.hasObservers());
        verify(mDeferredStartupHandler, never()).addDeferredTask(any());
        verify(mDeferredStartupHandler, never()).queueDeferredTasksOnIdleHandler();

        // Required by ActiveTabCache#stopTracking when mShadowTabPersistentStore is destroyed.
        when(mTabModel.getCurrentTabSupplier()).thenReturn(ObservableSuppliers.alwaysNull());
        orchestrator.destroy();
        assertFalse(mDeferredStartupPostedSupplier.hasObservers());
        verify(mDeferredStartupHandler, never()).addDeferredTask(any());
        verify(mDeferredStartupHandler, never()).queueDeferredTasksOnIdleHandler();

        mDeferredStartupPostedSupplier.set(true);
        verify(mDeferredStartupHandler, never()).addDeferredTask(any());
        verify(mDeferredStartupHandler, never()).queueDeferredTasksOnIdleHandler();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.DEFER_ARCHIVED_TAB_MODEL_CREATION)
    public void testArchivedTabModelDeferredTask_cancelsQueuedTaskOnDestroy() {
        when(mTabModelSelector.getCurrentTab()).thenReturn(mTab);
        when(mTab.isLoading()).thenReturn(true);
        TabbedModeTabModelOrchestrator orchestrator = createOrchestratorForDeferredTaskTest();

        orchestrator.onNativeLibraryReady(mTabContentManager);
        mDeferredStartupPostedSupplier.set(true);
        verify(mDeferredStartupHandler).addDeferredTask(mRunnableCaptor.capture());
        verify(mDeferredStartupHandler).queueDeferredTasksOnIdleHandler();

        // Required by ActiveTabCache#stopTracking when mShadowTabPersistentStore is destroyed.
        when(mTabModel.getCurrentTabSupplier()).thenReturn(ObservableSuppliers.alwaysNull());
        orchestrator.destroy();

        mRunnableCaptor.getValue().run();
        verify(mArchivedTabModelOrchestrator, never()).registerTabModelOrchestrator(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.DEFER_ARCHIVED_TAB_MODEL_CREATION)
    public void testArchivedTabModelDeferredTask_ignoresCallAfterDestroy() {
        when(mTabModelSelector.getCurrentTab()).thenReturn(mTab);
        when(mTab.isLoading()).thenReturn(true);
        TabbedModeTabModelOrchestrator orchestrator = createOrchestratorForDeferredTaskTest();

        orchestrator.destroy();
        orchestrator.onNativeLibraryReady(mTabContentManager);

        verify(mDeferredStartupHandler, never()).addDeferredTask(any());
        verify(mDeferredStartupHandler, never()).queueDeferredTasksOnIdleHandler();
        assertFalse(mDeferredStartupPostedSupplier.hasObservers());
    }

    private TabbedModeTabModelOrchestrator createOrchestratorForDeferredTaskTest() {
        when(mTabModel.getProfile()).thenReturn(mProfile);
        when(mTabModelSelector.getModel(anyBoolean())).thenReturn(mTabModel);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mTabWindowManager.requestSelector(
                        any(), any(), any(), any(), any(), any(), anyInt(), anyInt()))
                .thenReturn(new Pair<>(0, mTabModelSelector));
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);
        ArchivedTabModelOrchestrator.setInstanceForTesting(mArchivedTabModelOrchestrator);
        DeferredStartupHandler.setInstanceForTests(mDeferredStartupHandler);

        TabbedModeTabModelOrchestrator orchestrator = new TabbedModeTabModelOrchestratorApi31();
        orchestrator.createTabModels(
                mChromeActivity,
                mModalDialogManager,
                mProfileProviderSupplier,
                mTabCreatorManager,
                mNextTabPolicySupplier,
                mMismatchedIndicesHandler,
                0,
                SupportedProfileType.MIXED);
        return orchestrator;
    }
}
