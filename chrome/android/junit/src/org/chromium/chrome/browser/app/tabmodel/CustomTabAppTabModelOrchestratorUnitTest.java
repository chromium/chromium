// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.tabmodel;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.ArgumentMatchers.notNull;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.os.Bundle;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.Promise;
import org.chromium.base.StreamUtil;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ChromeRobolectricTestRunner;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.customtabs.CustomTabActivity;
import org.chromium.chrome.browser.customtabs.CustomTabDelegateFactory;
import org.chromium.chrome.browser.customtabs.CustomTabTabPersistencePolicy;
import org.chromium.chrome.browser.customtabs.CustomTabsConnection;
import org.chromium.chrome.browser.customtabs.apptabs.AppTabsPlaceholder;
import org.chromium.chrome.browser.customtabs.content.CustomTabActivityNavigationController;
import org.chromium.chrome.browser.customtabs.content.CustomTabActivityNavigationController.FinishReason;
import org.chromium.chrome.browser.customtabs.content.CustomTabActivityTabController;
import org.chromium.chrome.browser.customtabs.content.CustomTabActivityTabFactory;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.CustomTabProfileType;
import org.chromium.chrome.browser.init.ActivityProfileProvider;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.price_tracking.PriceTrackingFeatures;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.profiles.ProfileTokenProvider;
import org.chromium.chrome.browser.profiles.proto.ProfileTokenProtos.ProfileToken;
import org.chromium.chrome.browser.session_crypto.SessionStateCryptor;
import org.chromium.chrome.browser.tab.MockTab;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabTestUtils;
import org.chromium.chrome.browser.tab.WebContentsState;
import org.chromium.chrome.browser.tab.WebContentsStateJni;
import org.chromium.chrome.browser.tabmodel.IncognitoTabModelInternal;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabCreatorManager;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelJniBridge;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorImpl;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorObserver;
import org.chromium.chrome.browser.tabmodel.TabPersistenceFileInfo;
import org.chromium.chrome.browser.tabmodel.TabPersistenceFileInfo.TabStateFileInfo;
import org.chromium.chrome.browser.tabmodel.TabRemover;
import org.chromium.chrome.browser.tabpersistence.TabMetadataFileManager;
import org.chromium.chrome.browser.tabpersistence.TabStateDirectory;
import org.chromium.chrome.browser.tabpersistence.TabStateFileManager;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModel;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModelSelector;
import org.chromium.ui.base.ActivityWindowAndroid;

import java.io.BufferedInputStream;
import java.io.DataInputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.util.ArrayList;
import java.util.Base64;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;

/** Unit tests for {@link CustomTabAppTabModelOrchestrator}. */
@RunWith(ChromeRobolectricTestRunner.class)
@DisableFeatures({
    ChromeFeatureList.TAB_STORAGE_SQLITE_PROTOTYPE,
    ChromeFeatureList.ANDROID_TAB_DECLUTTER_DEDUPE_TAB_IDS_KILL_SWITCH
})
public class CustomTabAppTabModelOrchestratorUnitTest {
    private static final String CLIENT_PACKAGE = "com.google.android.googlequicksearchbox";
    private static final String ACCOUNT_A = "account_a@example.com";
    private static final String ACCOUNT_B = "account_b@example.com";
    private static final int TASK_ID = 77;

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Rule public final TemporaryFolder mTempFolder = new TemporaryFolder();

    @Mock private CustomTabTabPersistencePolicy mPolicy1;
    @Mock private CustomTabTabPersistencePolicy mPolicy2;
    @Mock private CustomTabTabPersistencePolicy mPolicyAccountB;
    @Mock private CustomTabActivityNavigationController mNavigationController1;
    @Mock private ActivityWindowAndroid mWindowAndroid;
    @Mock private ProfileProvider mProfileProvider;
    @Mock private CustomTabDelegateFactory mDelegateFactory;
    @Mock private BrowserServicesIntentDataProvider mIntentDataProvider;
    @Mock private TabCreatorManager mTabCreatorManager;
    @Mock private SessionStateCryptor mSessionStateCryptor;
    @Mock private Profile mProfile;

    private TestCustomTabActivity mActivity1;
    private TestCustomTabActivity mActivity2;
    private TestCustomTabActivity mActivityAccountB;
    private ActivityProfileProvider mProfileProviderSupplier;
    private File mBaseStateDir;

    private static class TestCustomTabActivity extends CustomTabActivity {
        private final int mTaskId;
        private final CustomTabTabPersistencePolicy mPolicy;
        private final CustomTabActivityNavigationController mNavController;
        private final CustomTabActivityTabController mTabController =
                mock(CustomTabActivityTabController.class);
        private @Nullable CustomTabAppTabModelOrchestrator mAppTabModelOrchestrator;
        private boolean mIsFinishing;

        TestCustomTabActivity(
                int taskId,
                CustomTabTabPersistencePolicy policy,
                CustomTabActivityNavigationController navController) {
            mTaskId = taskId;
            mPolicy = policy;
            mNavController = navController;
        }

        void setIsFinishingForTesting(boolean isFinishing) {
            mIsFinishing = isFinishing;
        }

        void setAppTabModelOrchestratorForTesting(
                @Nullable CustomTabAppTabModelOrchestrator orchestrator) {
            mAppTabModelOrchestrator = orchestrator;
        }

        @Override
        public void releaseAppTabModelOrchestrator() {
            if (mAppTabModelOrchestrator != null) {
                mAppTabModelOrchestrator.releaseActivity(this);
                mAppTabModelOrchestrator = null;
            }
        }

        @Override
        public boolean isFinishing() {
            return mIsFinishing || super.isFinishing();
        }

        @Override
        public int getTaskId() {
            return mTaskId;
        }

        @Override
        public CustomTabTabPersistencePolicy getCustomTabTabPersistencePolicy() {
            return mPolicy;
        }

        @Override
        public CustomTabActivityNavigationController getCustomTabActivityNavigationController() {
            return mNavController;
        }

        @Override
        public CustomTabActivityTabController getCustomTabActivityTabController() {
            return mTabController;
        }
    }

    @Before
    public void setUp() throws Exception {
        mBaseStateDir = mTempFolder.newFolder("tabs");
        TabStateDirectory.setBaseStateDirectoryForTests(mBaseStateDir);

        mProfileProviderSupplier =
                new ActivityProfileProvider(
                        mock(ActivityLifecycleDispatcher.class), /* profileToken= */ null);
        mProfileProviderSupplier.set(mProfileProvider);

        mActivity1 = new TestCustomTabActivity(TASK_ID, mPolicy1, mNavigationController1);
        mActivity2 =
                new TestCustomTabActivity(
                        TASK_ID, mPolicy2, mock(CustomTabActivityNavigationController.class));
        mActivityAccountB =
                new TestCustomTabActivity(
                        TASK_ID,
                        mPolicyAccountB,
                        mock(CustomTabActivityNavigationController.class));
    }

    @After
    public void tearDown() {
        mProfileProviderSupplier.onDestroy();
    }

    private CustomTabActivityTabFactory createTabFactory(
            Activity activity, CustomTabTabPersistencePolicy policy, String metadataFileName) {
        when(policy.getMetadataFileName()).thenReturn(metadataFileName);
        when(policy.getOrCreateStateDirectory())
                .thenAnswer(
                        inv ->
                                TabStateDirectory.getOrCreateCustomTabAppStateDirectory(
                                        CLIENT_PACKAGE, ACCOUNT_A));
        when(mIntentDataProvider.getCustomTabMode()).thenReturn(CustomTabProfileType.REGULAR);

        CustomTabActivityTabFactory factory =
                new CustomTabActivityTabFactory(
                        activity,
                        policy,
                        mWindowAndroid,
                        mProfileProviderSupplier,
                        mDelegateFactory,
                        mIntentDataProvider,
                        mTabCreatorManager,
                        () -> null,
                        () -> null,
                        mSessionStateCryptor);
        factory.setActivityType(ActivityType.CUSTOM_TAB);
        return factory;
    }

    private static void publishSelectorToActivity(
            TestCustomTabActivity activity, TabModelSelector selector) {
        ((SettableMonotonicObservableSupplier<TabModelSelector>)
                        activity.getTabModelSelectorSupplier())
                .set(selector);
    }

    private static void initializeAndMarkSelectorReady(TabModelSelector selector) {
        TabModelJniBridge mockNormalModel = mock(TabModelJniBridge.class);
        IncognitoTabModelInternal mockIncognitoModel = mock(IncognitoTabModelInternal.class);
        TabModelSelectorImpl selectorImpl = (TabModelSelectorImpl) selector;
        selectorImpl.initializeForTesting(mockNormalModel, mockIncognitoModel);
        selectorImpl.markTabStateInitialized();
    }

    private static WebContentsState.Natives setUpFrozenTabEnvironmentWithoutMetadataStub() {
        PriceTrackingFeatures.setIsSignedInAndSyncEnabledForTesting(
                /* isSignedInAndSyncEnabled= */ false);
        PriceTrackingFeatures.setPriceAnnotationsEnabledForTesting(/* enabled= */ false);
        TabTestUtils.mockTabJni();
        WebContentsState.Natives webContentsStateJni = mock(WebContentsState.Natives.class);
        WebContentsStateJni.setInstanceForTesting(webContentsStateJni);
        return webContentsStateJni;
    }

    private static MockTabModelSelector createSelector(
            Profile regularProfile,
            Profile incognitoProfile,
            List<Tab> regularTabs,
            List<Tab> incognitoTabs) {
        MockTabModelSelector selector =
                new MockTabModelSelector(
                        regularProfile,
                        incognitoProfile,
                        /* tabCount= */ 0,
                        /* incognitoTabCount= */ 0,
                        /* delegate= */ null);
        MockTabModel regularModel = (MockTabModel) selector.getModel(false);
        for (Tab tab : regularTabs) {
            regularModel.addTab(
                    tab,
                    TabList.INVALID_TAB_INDEX,
                    TabLaunchType.FROM_CHROME_UI,
                    TabCreationState.LIVE_IN_FOREGROUND);
        }
        MockTabModel incognitoModel = (MockTabModel) selector.getModel(true);
        for (Tab tab : incognitoTabs) {
            incognitoModel.addTab(
                    tab,
                    TabList.INVALID_TAB_INDEX,
                    TabLaunchType.FROM_CHROME_UI,
                    TabCreationState.LIVE_IN_FOREGROUND);
        }
        selector.markTabStateInitialized();
        return selector;
    }

    private static void writeMetadataFile(File file, int[] tabIds, String[] urls) {
        CustomTabAppTabModelUnitTest.writeMetadataFile(file, tabIds, urls);
    }

    private static void writeMetadataFile(
            File file, int[] tabIds, String[] urls, int[] incognitoTabIds, String[] incognitoUrls) {
        CustomTabAppTabModelUnitTest.writeMetadataFile(
                file, tabIds, urls, incognitoTabIds, incognitoUrls);
    }

    private static CustomTabAppTabModel awaitTabModel(Promise<CustomTabAppTabModel> promise) {
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(promise.isFulfilled());
        return promise.getResult();
    }

    private static List<Integer> readTabIdsFromMetadataFile(File file) throws Exception {
        List<Integer> ids = new ArrayList<>();
        DataInputStream stream = null;
        try {
            stream = new DataInputStream(new BufferedInputStream(new FileInputStream(file)));
            TabMetadataFileManager.readSavedMetadataFile(
                    stream, (_, id, _, _, _, _) -> ids.add(id), /* tabIds= */ null);
        } finally {
            StreamUtil.closeQuietly(stream);
        }
        return ids;
    }

    private static CustomTabAppTabModelOrchestrator getOrCreateAndBind(
            TestCustomTabActivity activity, String clientPackage, @Nullable String accountId) {
        CustomTabAppTabModelOrchestrator orchestrator =
                CustomTabAppTabModelOrchestrator.getOrCreate(activity, clientPackage, accountId);
        activity.setAppTabModelOrchestratorForTesting(orchestrator);
        return orchestrator;
    }

    private TabModelOrchestrator attachMockRegularModel(
            TestCustomTabActivity activity,
            CustomTabActivityTabFactory factory,
            TabModelJniBridge normalModel,
            List<Tab> tabs,
            boolean markInitialized) {
        when(normalModel.getTabById(anyInt()))
                .thenAnswer(
                        inv -> {
                            int id = inv.getArgument(0);
                            for (Tab tab : tabs) {
                                if (tab.getId() == id) return tab;
                            }
                            return null;
                        });
        TabModelOrchestrator rawOrchestrator = factory.createTabModelOrchestrator();
        factory.createTabModels();
        TabModelOrchestrator spyOrchestrator = spy(rawOrchestrator);
        activity.setTabModelOrchestratorForTesting(spyOrchestrator);

        TabModelSelectorImpl selector =
                (TabModelSelectorImpl) spyOrchestrator.getTabModelSelector();
        IncognitoTabModelInternal incogModel = mock(IncognitoTabModelInternal.class);
        selector.initializeForTesting(normalModel, incogModel);
        if (markInitialized) {
            selector.markTabStateInitialized();
        }
        return spyOrchestrator;
    }

    @Test
    public void testPerActivityOrchestratorsAndSharedAppSingletonForSameAppAndAccount() {
        CustomTabActivityTabFactory factory1 =
                createTabFactory(mActivity1, mPolicy1, "tab_state_active_77_uuid1");
        CustomTabActivityTabFactory factory2 =
                createTabFactory(mActivity2, mPolicy2, "tab_state_active_77_uuid2");

        TabModelOrchestrator activityOrch1 = factory1.createTabModelOrchestrator();
        TabModelOrchestrator activityOrch2 = factory2.createTabModelOrchestrator();
        mActivity1.setTabModelOrchestratorForTesting(activityOrch1);
        mActivity2.setTabModelOrchestratorForTesting(activityOrch2);

        // Each CustomTabActivity owns its own distinct CustomTabsTabModelOrchestrator.
        assertNotSame(activityOrch1, activityOrch2);

        // Both activities share the same singleton CustomTabAppTabModelOrchestrator.
        CustomTabAppTabModelOrchestrator appOrch1 =
                CustomTabAppTabModelOrchestrator.getOrCreate(mActivity1, CLIENT_PACKAGE, ACCOUNT_A);
        CustomTabAppTabModelOrchestrator appOrch2 =
                CustomTabAppTabModelOrchestrator.getOrCreate(mActivity2, CLIENT_PACKAGE, ACCOUNT_A);
        assertSame(appOrch1, appOrch2);
        assertEquals(CLIENT_PACKAGE, appOrch1.getClientPackageName());
        assertEquals(ACCOUNT_A, appOrch1.getAccountId());
        assertEquals(2, appOrch1.getActiveActivityCountForTesting());
        assertTrue(appOrch1.getActivityTabModelSelectors().isEmpty());

        factory1.createTabModels();
        factory2.createTabModels();
        TabModelSelector selector1 = activityOrch1.getTabModelSelector();
        TabModelSelector selector2 = activityOrch2.getTabModelSelector();
        assertNotNull(selector1);
        assertNotNull(selector2);
        assertNotSame(selector1, selector2);
        publishSelectorToActivity(mActivity1, selector1);
        publishSelectorToActivity(mActivity2, selector2);
        // Selectors are only added once isTabStateInitialized() becomes true.
        assertTrue(appOrch1.getActivityTabModelSelectors().isEmpty());

        initializeAndMarkSelectorReady(selector1);
        assertEquals(List.of(selector1), appOrch1.getActivityTabModelSelectors());

        initializeAndMarkSelectorReady(selector2);
        assertEquals(List.of(selector1, selector2), appOrch1.getActivityTabModelSelectors());

        // Destroying the first activity releases its reference without tearing down the shared
        // app orchestrator while the second activity is still alive.
        appOrch1.releaseActivity(mActivity1);
        factory1.destroyTabModelOrchestrator();
        assertFalse(appOrch1.isDestroyedForTesting());
        assertEquals(1, appOrch1.getActiveActivityCountForTesting());
        assertEquals(List.of(selector2), appOrch1.getActivityTabModelSelectors());
        assertSame(
                appOrch1, CustomTabAppTabModelOrchestrator.getInstanceForPackage(CLIENT_PACKAGE));

        // Destroying the last activity destroys and unregisters the app orchestrator.
        appOrch1.releaseActivity(mActivity2);
        factory2.destroyTabModelOrchestrator();
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(appOrch1.isDestroyedForTesting());
        assertEquals(0, appOrch1.getActiveActivityCountForTesting());
        assertTrue(appOrch1.getActivityTabModelSelectors().isEmpty());
        assertNull(CustomTabAppTabModelOrchestrator.getInstanceForPackage(CLIENT_PACKAGE));
    }

    @Test
    public void testGetInstanceForPackageAndAccount() {
        CustomTabAppTabModelOrchestrator orchestrator =
                CustomTabAppTabModelOrchestrator.getOrCreate(mActivity1, CLIENT_PACKAGE, ACCOUNT_A);

        assertSame(
                orchestrator,
                CustomTabAppTabModelOrchestrator.getInstanceForPackage(CLIENT_PACKAGE, ACCOUNT_A));
        assertNull(
                CustomTabAppTabModelOrchestrator.getInstanceForPackage(CLIENT_PACKAGE, ACCOUNT_B));
        assertNull(
                CustomTabAppTabModelOrchestrator.getInstanceForPackage(
                        "com.example.other", ACCOUNT_A));
    }

    @Test
    public void testGetMostRecentLiveActivity() {
        CustomTabAppTabModelOrchestrator orchestrator =
                CustomTabAppTabModelOrchestrator.getOrCreate(mActivity1, CLIENT_PACKAGE, ACCOUNT_A);
        CustomTabAppTabModelOrchestrator.getOrCreate(mActivity2, CLIENT_PACKAGE, ACCOUNT_A);

        // Other accounts and packages have no live activity.
        assertNull(
                CustomTabAppTabModelOrchestrator.getMostRecentLiveActivity(
                        CLIENT_PACKAGE, ACCOUNT_B));
        assertNull(
                CustomTabAppTabModelOrchestrator.getMostRecentLiveActivity(
                        "com.example.other", ACCOUNT_A));

        // The most recently registered activity wins until another one resumes.
        assertSame(
                mActivity2,
                CustomTabAppTabModelOrchestrator.getMostRecentLiveActivity(
                        CLIENT_PACKAGE, ACCOUNT_A));
        orchestrator.onActivityResumed(mActivity1);
        assertSame(
                mActivity1,
                CustomTabAppTabModelOrchestrator.getMostRecentLiveActivity(
                        CLIENT_PACKAGE, ACCOUNT_A));
        orchestrator.onActivityResumed(mActivity2);

        // Finishing activities are skipped.
        mActivity2.setIsFinishingForTesting(true);
        assertSame(
                mActivity1,
                CustomTabAppTabModelOrchestrator.getMostRecentLiveActivity(
                        CLIENT_PACKAGE, ACCOUNT_A));
        mActivity1.setIsFinishingForTesting(true);
        assertNull(
                CustomTabAppTabModelOrchestrator.getMostRecentLiveActivity(
                        CLIENT_PACKAGE, ACCOUNT_A));
    }

    @Test
    public void testMergesRetiredTabStateFilesIntoTabStateAppOnInstantiation() throws Exception {
        File stateDir =
                TabStateDirectory.getOrCreateCustomTabAppStateDirectory(CLIENT_PACKAGE, ACCOUNT_A);

        // Pre-populate tab_state_app with tab 100.
        File appMetadataFile =
                new File(stateDir, CustomTabTabPersistencePolicy.APP_METADATA_FILE_NAME);
        writeMetadataFile(appMetadataFile, new int[] {100}, new String[] {"https://example.com/0"});

        // Create two retired metadata files and one active metadata file.
        File retiredFile1 = new File(stateDir, "tab_state_retired_77_uuidA_1000");
        writeMetadataFile(
                retiredFile1,
                new int[] {101, 102},
                new String[] {"https://example.com/1", "https://example.com/2"});

        File retiredFile2 = new File(stateDir, "tab_state_retired_77_uuidB_2000");
        writeMetadataFile(
                retiredFile2,
                new int[] {103},
                new String[] {"https://example.com/3"},
                new int[] {999},
                new String[] {"https://example.com/incognito"});

        File activeFile = new File(stateDir, "tab_state_active_77_uuidLive");
        writeMetadataFile(activeFile, new int[] {104}, new String[] {"https://example.com/live"});

        // Instantiate CustomTabAppTabModelOrchestrator.
        CustomTabAppTabModelOrchestrator.getOrCreate(mActivity1, CLIENT_PACKAGE, ACCOUNT_A);
        RobolectricUtil.runAllBackgroundAndUi();

        // Retired files should be merged into tab_state_app (excluding incognito tabs) and deleted;
        // active file untouched.
        assertFalse(retiredFile1.exists());
        assertFalse(retiredFile2.exists());
        assertTrue(activeFile.exists());
        assertTrue(appMetadataFile.exists());

        List<Integer> mergedIds = readTabIdsFromMetadataFile(appMetadataFile);
        assertEquals(4, mergedIds.size());
        assertTrue(mergedIds.containsAll(List.of(100, 101, 102, 103)));
        assertFalse(mergedIds.contains(999));
    }

    @Test
    public void testRetireMetadataWaitsForInitializationToFinish() throws Exception {
        when(mIntentDataProvider.isTabbedCctEnabled()).thenReturn(true);
        when(mIntentDataProvider.getClientPackageName()).thenReturn(CLIENT_PACKAGE);
        when(mIntentDataProvider.getTabbedCctAccountId()).thenReturn(ACCOUNT_A);

        // Passing an empty savedInstanceState Bundle sets mIsLegacyRestore = true, so
        // performInitialization() will migrate "tab_state77" -> "tab_state_active_77_<uuid>".
        // Until performInitialization() finishes, the active metadata file does not exist yet.
        Bundle legacySavedInstanceState = new Bundle();
        CustomTabTabPersistencePolicy realPolicy =
                new CustomTabTabPersistencePolicy(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mActivity1,
                        legacySavedInstanceState,
                        mIntentDataProvider);
        TestCustomTabActivity activityWithRealPolicy =
                new TestCustomTabActivity(TASK_ID, realPolicy, mNavigationController1);

        File stateDir = realPolicy.getOrCreateStateDirectory();
        File legacyFile =
                new File(
                        stateDir,
                        TabMetadataFileManager.getMetadataFileName(Integer.toString(TASK_ID)));
        writeMetadataFile(legacyFile, new int[] {201}, new String[] {"https://example.com/real"});
        File activeFile = new File(stateDir, realPolicy.getMetadataFileName());
        assertTrue(legacyFile.exists());
        assertFalse(activeFile.exists());

        CustomTabAppTabModelOrchestrator appOrch =
                CustomTabAppTabModelOrchestrator.getOrCreate(
                        activityWithRealPolicy, CLIENT_PACKAGE, ACCOUNT_A);
        realPolicy.setTaskRunner(appOrch.getTaskRunner());

        // Run performInitialization on a separate TaskRunner and immediately call
        // retireMetadataStateFileAsync(); waitForInitializationToFinish() ensures legacyFile is
        // migrated to activeFile before retireMetadataStateFileAsync() renames activeFile.
        realPolicy.performInitialization(
                PostTask.createSequencedTaskRunner(TaskTraits.USER_BLOCKING_MAY_BLOCK));
        realPolicy.retireMetadataStateFileAsync();
        CustomTabAppTabModelOrchestrator.getOrCreate(
                activityWithRealPolicy, CLIENT_PACKAGE, ACCOUNT_A);
        RobolectricUtil.runAllBackgroundAndUi();

        assertFalse(legacyFile.exists());
        assertFalse(activeFile.exists());

        File appMetadataFile =
                new File(stateDir, CustomTabTabPersistencePolicy.APP_METADATA_FILE_NAME);
        assertTrue(appMetadataFile.exists());
        assertEquals(List.of(201), readTabIdsFromMetadataFile(appMetadataFile));
    }

    @Test
    public void testAccountSwitchTearsDownExistingOrchestratorAndClosesLiveTabsAndCcts() {
        CustomTabActivityTabFactory factoryA =
                createTabFactory(mActivity1, mPolicy1, "tab_state_active_77_uuid1");
        TabModelOrchestrator activityOrchA = factoryA.createTabModelOrchestrator();
        mActivity1.setTabModelOrchestratorForTesting(activityOrchA);
        factoryA.createTabModels();

        CustomTabAppTabModelOrchestrator appOrchA =
                CustomTabAppTabModelOrchestrator.getOrCreate(mActivity1, CLIENT_PACKAGE, ACCOUNT_A);
        // Also register an uninitialized activity for Account A.
        CustomTabAppTabModelOrchestrator.getOrCreate(mActivity2, CLIENT_PACKAGE, ACCOUNT_A);

        // Attach a mock TabModelJniBridge with 1 live tab to Activity 1's TabModelSelector to
        // verify live tabs for account A are closed on account switch.
        TabModelSelectorImpl selectorA = (TabModelSelectorImpl) activityOrchA.getTabModelSelector();
        TabModelJniBridge mockNormalModel = mock(TabModelJniBridge.class);
        IncognitoTabModelInternal mockIncognitoModel = mock(IncognitoTabModelInternal.class);
        TabRemover mockTabRemover = mock(TabRemover.class);
        when(mockNormalModel.getCount()).thenReturn(1);
        when(mockNormalModel.getTabRemover()).thenReturn(mockTabRemover);
        when(mockNormalModel.iterator()).thenAnswer(inv -> Collections.emptyIterator());
        when(mockIncognitoModel.isIncognito()).thenReturn(true);
        when(mockIncognitoModel.iterator()).thenAnswer(inv -> Collections.emptyIterator());
        selectorA.initializeForTesting(mockNormalModel, mockIncognitoModel);
        selectorA.markTabStateInitialized();
        publishSelectorToActivity(mActivity1, selectorA);

        // Now launch a Custom Tab for the same app under Account B.
        CustomTabAppTabModelOrchestrator appOrchB =
                CustomTabAppTabModelOrchestrator.getOrCreate(
                        mActivityAccountB, CLIENT_PACKAGE, ACCOUNT_B);
        RobolectricUtil.runAllBackgroundAndUi();

        assertNotSame(appOrchA, appOrchB);
        assertTrue(appOrchA.isDestroyedForTesting());
        assertEquals(ACCOUNT_B, appOrchB.getAccountId());
        assertSame(
                appOrchB, CustomTabAppTabModelOrchestrator.getInstanceForPackage(CLIENT_PACKAGE));

        // Verify Account A's active metadata was saved and retired for initialized activities only,
        // its CCTs were finished, and its live tabs were closed.
        File stateDir =
                TabStateDirectory.getOrCreateCustomTabAppStateDirectory(CLIENT_PACKAGE, ACCOUNT_A);
        assertTrue(new File(stateDir, "tab_state_active_77_uuid1").exists());
        verify(mPolicy1).retireMetadataStateFileAsync();
        verify(mPolicy2, never()).retireMetadataStateFileAsync();
        verify(mNavigationController1).finish(FinishReason.OTHER);
        verify(mActivity2.getCustomTabActivityNavigationController()).finish(FinishReason.OTHER);
        verify(mockTabRemover).closeTabs(any(TabClosureParams.class), anyBoolean());
        assertEquals(0, appOrchA.getActiveActivityCountForTesting());
        assertTrue(appOrchA.getActivityTabModelSelectors().isEmpty());
        factoryA.destroyTabModelOrchestrator();
    }

    @Test
    public void testAccountSwitchDeletesMetadataWhenOnlyPlaceholderTabsExist() {
        CustomTabActivityTabFactory factoryA =
                createTabFactory(mActivity1, mPolicy1, "tab_state_active_78_uuid1");
        TabModelOrchestrator activityOrchA = factoryA.createTabModelOrchestrator();
        mActivity1.setTabModelOrchestratorForTesting(activityOrchA);
        factoryA.createTabModels();

        CustomTabAppTabModelOrchestrator.getOrCreate(mActivity1, CLIENT_PACKAGE, ACCOUNT_A);

        TabModelSelectorImpl selectorA = (TabModelSelectorImpl) activityOrchA.getTabModelSelector();
        TabModelJniBridge mockNormalModel = mock(TabModelJniBridge.class);
        IncognitoTabModelInternal mockIncognitoModel = mock(IncognitoTabModelInternal.class);
        when(mockNormalModel.getCount()).thenReturn(1);
        selectorA.initializeForTesting(mockNormalModel, mockIncognitoModel);
        selectorA.markTabStateInitialized();
        publishSelectorToActivity(mActivity1, selectorA);

        // Simulate closePlaceholderTabs() removing the only tab in the model.
        doAnswer(
                        inv -> {
                            when(mockNormalModel.getCount()).thenReturn(0);
                            return null;
                        })
                .when(mActivity1.getCustomTabActivityTabController())
                .closePlaceholderTabs();

        CustomTabAppTabModelOrchestrator.getOrCreate(mActivityAccountB, CLIENT_PACKAGE, ACCOUNT_B);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mActivity1.getCustomTabActivityTabController()).closePlaceholderTabs();
        verify(mPolicy1).deleteMetadataStateFileAsync();
        verify(mPolicy1, never()).retireMetadataStateFileAsync();
        verify(mNavigationController1).finish(FinishReason.OTHER);
        factoryA.destroyTabModelOrchestrator();
    }

    @Test
    public void testAccountSwitchDoesNotOverwriteActiveMetadataWhenTabStateUninitialized()
            throws Exception {
        when(mIntentDataProvider.isTabbedCctEnabled()).thenReturn(true);
        when(mIntentDataProvider.getClientPackageName()).thenReturn(CLIENT_PACKAGE);
        when(mIntentDataProvider.getTabbedCctAccountId()).thenReturn(ACCOUNT_A);
        when(mIntentDataProvider.getCustomTabMode()).thenReturn(CustomTabProfileType.REGULAR);

        // Simulate a recreating activity whose savedInstanceState preserves its active metadata
        // filename, with persisted tab 301 on disk, before loadState()/markTabStateInitialized().
        CustomTabTabPersistencePolicy initialPolicy =
                new CustomTabTabPersistencePolicy(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mActivity1,
                        null,
                        mIntentDataProvider);
        Bundle savedInstanceState = new Bundle();
        initialPolicy.saveToBundle(savedInstanceState);

        CustomTabTabPersistencePolicy recreatingPolicy =
                new CustomTabTabPersistencePolicy(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mActivity1,
                        savedInstanceState,
                        mIntentDataProvider);
        TestCustomTabActivity recreatingActivity =
                new TestCustomTabActivity(TASK_ID, recreatingPolicy, mNavigationController1);

        File stateDir = recreatingPolicy.getOrCreateStateDirectory();
        File activeFile = new File(stateDir, recreatingPolicy.getMetadataFileName());
        writeMetadataFile(activeFile, new int[] {301}, new String[] {"https://example.com/saved"});

        CustomTabActivityTabFactory factoryA =
                new CustomTabActivityTabFactory(
                        recreatingActivity,
                        recreatingPolicy,
                        mWindowAndroid,
                        mProfileProviderSupplier,
                        mDelegateFactory,
                        mIntentDataProvider,
                        mTabCreatorManager,
                        () -> null,
                        () -> null,
                        mSessionStateCryptor);
        factoryA.setActivityType(ActivityType.CUSTOM_TAB);

        TabModelOrchestrator activityOrchA = factoryA.createTabModelOrchestrator();
        recreatingActivity.setTabModelOrchestratorForTesting(activityOrchA);
        CustomTabAppTabModelOrchestrator appOrchA =
                CustomTabAppTabModelOrchestrator.getOrCreate(
                        recreatingActivity, CLIENT_PACKAGE, ACCOUNT_A);
        recreatingPolicy.setTaskRunner(appOrchA.getTaskRunner());
        factoryA.createTabModels();
        assertFalse(activityOrchA.getTabModelSelector().isTabStateInitialized());

        // Trigger account switch before tab state is initialized; saveState() must not overwrite
        // activeFile with 0 tabs before retireMetadataStateFileAsync() retires it.
        CustomTabAppTabModelOrchestrator.getOrCreate(mActivityAccountB, CLIENT_PACKAGE, ACCOUNT_B);
        RobolectricUtil.runAllBackgroundAndUi();
        assertFalse(activeFile.exists());

        // Switching back to Account A merges the retired metadata file into tab_state_app with
        // tab 301 intact.
        CustomTabAppTabModelOrchestrator.getOrCreate(recreatingActivity, CLIENT_PACKAGE, ACCOUNT_A);
        RobolectricUtil.runAllBackgroundAndUi();

        File appMetadataFile =
                new File(stateDir, CustomTabTabPersistencePolicy.APP_METADATA_FILE_NAME);
        assertTrue(appMetadataFile.exists());
        assertEquals(List.of(301), readTabIdsFromMetadataFile(appMetadataFile));
        factoryA.destroyTabModelOrchestrator();
    }

    @Test
    public void testAccountSwitchCancelsStaleHiddenTabSpeculation() {
        CustomTabsConnection connection = mock(CustomTabsConnection.class);
        CustomTabsConnection.setInstanceForTesting(connection);

        CustomTabAppTabModelOrchestrator.getOrCreate(mActivity1, CLIENT_PACKAGE, ACCOUNT_A);
        CustomTabAppTabModelOrchestrator.getOrCreate(mActivity2, CLIENT_PACKAGE, ACCOUNT_A);
        verify(connection, never()).cancelSpeculationIfAccountMismatch(any(), any());

        CustomTabAppTabModelOrchestrator.getOrCreate(mActivityAccountB, CLIENT_PACKAGE, ACCOUNT_B);

        verify(connection).cancelSpeculationIfAccountMismatch(CLIENT_PACKAGE, ACCOUNT_B);
    }

    @Test
    public void testMergeAbortsOnReadOrWriteFailureWithoutDroppingRetiredFiles() throws Exception {
        File stateDir =
                TabStateDirectory.getOrCreateCustomTabAppStateDirectory(CLIENT_PACKAGE, ACCOUNT_A);
        File appMetadataFile =
                new File(stateDir, CustomTabTabPersistencePolicy.APP_METADATA_FILE_NAME);
        File retiredFile = new File(stateDir, "tab_state_retired_77_uuidErr_1000");
        writeMetadataFile(retiredFile, new int[] {501}, new String[] {"https://example.com/501"});

        // 1. Corrupt appMetadataFile so reading it fails; merging should abort without deleting
        // retiredFile.
        try (FileOutputStream out = new FileOutputStream(appMetadataFile)) {
            out.write(new byte[] {1, 2});
        }
        CustomTabAppTabModelOrchestrator orch1 =
                CustomTabAppTabModelOrchestrator.getOrCreate(mActivity1, CLIENT_PACKAGE, ACCOUNT_A);
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(retiredFile.exists());
        orch1.destroy();

        // 2. Remove corrupt appMetadataFile, then block AtomicFile.startWrite() by placing a
        // non-empty directory at "tab_state_app.new"; writing fails and retiredFile is preserved.
        assertTrue(appMetadataFile.delete());
        File writeBlockerDir = new File(stateDir, appMetadataFile.getName() + ".new");
        assertTrue(writeBlockerDir.mkdir());
        File writeBlockerChild = new File(writeBlockerDir, "blocker");
        assertTrue(writeBlockerChild.createNewFile());

        CustomTabAppTabModelOrchestrator orch2 =
                CustomTabAppTabModelOrchestrator.getOrCreate(mActivity1, CLIENT_PACKAGE, ACCOUNT_A);
        RobolectricUtil.runAllBackgroundAndUi();
        assertFalse(appMetadataFile.exists());
        assertTrue(retiredFile.exists());
        orch2.destroy();

        // 3. Remove the write blocker; merging now succeeds and cleans up retiredFile.
        assertTrue(writeBlockerChild.delete());
        assertTrue(writeBlockerDir.delete());
        CustomTabAppTabModelOrchestrator.getOrCreate(mActivity1, CLIENT_PACKAGE, ACCOUNT_A);
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(appMetadataFile.exists());
        assertFalse(retiredFile.exists());
        assertEquals(List.of(501), readTabIdsFromMetadataFile(appMetadataFile));
    }

    @Test
    public void testCleanupTaskIgnoresAppMetadataFileAndItsTabs() throws Exception {
        when(mIntentDataProvider.isTabbedCctEnabled()).thenReturn(true);
        when(mIntentDataProvider.getClientPackageName()).thenReturn(CLIENT_PACKAGE);
        when(mIntentDataProvider.getTabbedCctAccountId()).thenReturn(ACCOUNT_A);

        CustomTabTabPersistencePolicy realPolicy =
                new CustomTabTabPersistencePolicy(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mActivity1,
                        null,
                        mIntentDataProvider);
        File stateDir = realPolicy.getOrCreateStateDirectory();

        // Create an expired tab_state_app referencing tab 601.
        File appMetadataFile =
                new File(stateDir, CustomTabTabPersistencePolicy.APP_METADATA_FILE_NAME);
        writeMetadataFile(appMetadataFile, new int[] {601}, new String[] {"https://example.com/1"});
        assertTrue(appMetadataFile.setLastModified(1234));
        File tab601File =
                TabStateFileManager.getTabStateFile(
                        stateDir, 601, false, /* isFlatbuffer= */ false);
        assertTrue(tab601File.createNewFile());

        // Create an expired retired metadata file referencing both 601 (shared with tab_state_app)
        // and 602 (only in the expired retired file), plus an unreferenced tab 603.
        File expiredRetiredFile = new File(stateDir, "tab_state_retired_77_old_1000");
        writeMetadataFile(
                expiredRetiredFile,
                new int[] {601, 602},
                new String[] {"https://example.com/1", "https://example.com/2"});
        assertTrue(expiredRetiredFile.setLastModified(1234));
        File tab602File =
                TabStateFileManager.getTabStateFile(
                        stateDir, 602, false, /* isFlatbuffer= */ false);
        assertTrue(tab602File.createNewFile());
        File tab603File =
                TabStateFileManager.getTabStateFile(
                        stateDir, 603, false, /* isFlatbuffer= */ false);
        assertTrue(tab603File.createNewFile());

        AtomicReference<TabPersistenceFileInfo> cleanupResult = new AtomicReference<>();
        realPolicy.cleanupUnusedFiles(cleanupResult::set);
        RobolectricUtil.runAllBackgroundAndUi();

        assertNotNull(cleanupResult.get());
        assertEquals(List.of(expiredRetiredFile.getName()), cleanupResult.get().getMetadataFiles());
        assertFalse(cleanupResult.get().getMetadataFiles().contains(appMetadataFile.getName()));
        assertTrue(
                cleanupResult
                        .get()
                        .getTabStateFileInfos()
                        .containsAll(
                                List.of(
                                        new TabStateFileInfo(602, false),
                                        new TabStateFileInfo(603, false))));
        assertFalse(
                cleanupResult
                        .get()
                        .getTabStateFileInfos()
                        .contains(new TabStateFileInfo(601, false)));
    }

    @Test
    public void testCreateTabModelSerializesBehindPendingMergeAndReturnsUncachedSnapshots() {
        CustomTabAppTabModelUnitTest.setUpFrozenTabMocks();

        Profile regularProfile = mock(Profile.class);
        when(regularProfile.isOffTheRecord()).thenReturn(false);
        Profile incognitoProfile = mock(Profile.class);
        when(incognitoProfile.isOffTheRecord()).thenReturn(true);

        // Pre-populate tab_state_app with tab 700 (t=3000L) and an unmerged retired file with
        // tab 705 (t=4000L).
        File stateDir =
                TabStateDirectory.getOrCreateCustomTabAppStateDirectory(CLIENT_PACKAGE, ACCOUNT_A);
        CustomTabAppTabModelUnitTest.writeTabStateFile(
                stateDir, 700, "Saved 700", "https://saved700.example.com/", 3000L);
        CustomTabAppTabModelUnitTest.writeTabStateFile(
                stateDir, 705, "Retired 705", "https://retired705.example.com/", 4000L);
        writeMetadataFile(
                new File(stateDir, CustomTabTabPersistencePolicy.APP_METADATA_FILE_NAME),
                new int[] {700},
                new String[] {"https://saved700.example.com/"},
                new int[] {799},
                new String[] {"https://incog799.example.com/"});
        writeMetadataFile(
                new File(stateDir, "tab_state_retired_77_uuid1_1000"),
                new int[] {705},
                new String[] {"https://retired705.example.com/"});

        CustomTabAppTabModelOrchestrator appOrch =
                CustomTabAppTabModelOrchestrator.getOrCreate(mActivity1, CLIENT_PACKAGE, ACCOUNT_A);

        MockTab liveTab1 =
                CustomTabAppTabModelUnitTest.createLiveTab(
                        701, regularProfile, "https://live1.example.com/", 1000L);
        MockTab incogTab =
                CustomTabAppTabModelUnitTest.createLiveTab(
                        702, incognitoProfile, "https://incog.example.com/", 9000L);
        TabModelSelector selector1 =
                createSelector(
                        regularProfile, incognitoProfile, List.of(liveTab1), List.of(incogTab));
        publishSelectorToActivity(mActivity1, selector1);

        // Queue two createTabModel() calls while the startup merge is still pending. Both serialize
        // behind the merge on the sequenced task runner and produce distinct, uncached snapshots.
        Promise<CustomTabAppTabModel> promise1 = appOrch.createTabModel();
        Promise<CustomTabAppTabModel> promise2 = appOrch.createTabModel();
        assertTrue(promise1.isPending());
        assertTrue(promise2.isPending());

        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(promise1.isFulfilled());
        assertTrue(promise2.isFulfilled());

        CustomTabAppTabModel model1 = promise1.getResult();
        CustomTabAppTabModel model2 = promise2.getResult();
        assertNotSame(model1, model2);

        model2.destroy();
        assertTrue(model2.isDestroyed());
        assertFalse(model1.isDestroyed());

        // Sorted ascending by tab ID: tab 700, liveTab1 (701), retired tab 705.
        assertEquals(3, model1.getCount());
        Tab ownedTab700 = model1.getTabAt(0);
        Tab ownedTab705 = model1.getTabAt(2);
        assertEquals(700, ownedTab700.getId());
        assertSame(liveTab1, model1.getTabAt(1));
        assertEquals(705, ownedTab705.getId());
        assertNull(model1.getTabById(702));
        assertNull(model1.getTabById(799));

        model1.destroy();
        assertTrue(ownedTab705.isDestroyed());
        assertTrue(ownedTab700.isDestroyed());
        assertFalse(liveTab1.isDestroyed());

        appOrch.releaseActivity(mActivity1);
        RobolectricUtil.runAllBackgroundAndUi();
    }

    @Test
    public void testCreateTabModelTracksSelectorInitializationAndRelease() {
        CustomTabAppTabModelUnitTest.setUpFrozenTabMocks();

        Profile regularProfile = mock(Profile.class);
        when(regularProfile.isOffTheRecord()).thenReturn(false);
        Profile incognitoProfile = mock(Profile.class);
        when(incognitoProfile.isOffTheRecord()).thenReturn(true);

        File stateDir =
                TabStateDirectory.getOrCreateCustomTabAppStateDirectory(CLIENT_PACKAGE, ACCOUNT_A);
        CustomTabAppTabModelUnitTest.writeTabStateFile(
                stateDir, 700, "Saved 700", "https://saved700.example.com/", 3000L);
        writeMetadataFile(
                new File(stateDir, CustomTabTabPersistencePolicy.APP_METADATA_FILE_NAME),
                new int[] {700},
                new String[] {"https://saved700.example.com/"});

        CustomTabAppTabModelOrchestrator appOrch =
                CustomTabAppTabModelOrchestrator.getOrCreate(mActivity1, CLIENT_PACKAGE, ACCOUNT_A);
        CustomTabAppTabModelOrchestrator.getOrCreate(mActivity2, CLIENT_PACKAGE, ACCOUNT_A);
        RobolectricUtil.runAllBackgroundAndUi();

        MockTab liveTab1 =
                CustomTabAppTabModelUnitTest.createLiveTab(
                        701, regularProfile, "https://live1.example.com/", 1000L);
        TabModelSelector selector1 =
                createSelector(
                        regularProfile,
                        incognitoProfile,
                        List.of(liveTab1),
                        Collections.emptyList());

        TabModel uninitializedModel = mock(TabModel.class);
        when(uninitializedModel.getProfile()).thenReturn(null);
        TabModelSelector selector2 = mock(TabModelSelector.class);
        List<TabModelSelectorObserver> selector2Observers = new ArrayList<>();
        doAnswer(
                        inv -> {
                            selector2Observers.add(inv.getArgument(0));
                            return null;
                        })
                .when(selector2)
                .addObserver(any());
        doAnswer(
                        inv -> {
                            selector2Observers.remove(inv.getArgument(0));
                            return null;
                        })
                .when(selector2)
                .removeObserver(any());
        when(selector2.isTabStateInitialized()).thenReturn(false);
        when(selector2.getModel(false)).thenReturn(uninitializedModel);
        when(selector2.getCurrentModel()).thenReturn(uninitializedModel);
        when(selector2.getCurrentTabModelSupplier())
                .thenReturn(ObservableSuppliers.createMonotonic(uninitializedModel));

        publishSelectorToActivity(mActivity1, selector1);
        publishSelectorToActivity(mActivity2, selector2);
        assertEquals(List.of(selector1), appOrch.getActivityTabModelSelectors());
        int observersBeforeInit = selector2Observers.size();

        // Only initialized selector1 is included initially. Passing liveTab1's ID highlights it.
        CustomTabAppTabModel model1 =
                awaitTabModel(appOrch.createTabModel(() -> false, liveTab1.getId()));
        assertEquals(2, model1.getCount());
        assertEquals(700, model1.getTabAt(0).getId());
        assertSame(liveTab1, model1.getTabAt(1));
        assertSame(liveTab1, model1.getCurrentTabSupplier().get());
        assertEquals(1, model1.index());
        model1.destroy();

        // Mark selector2 initialized (regular tab 703 at t=5000L).
        MockTab liveTab2 =
                CustomTabAppTabModelUnitTest.createLiveTab(
                        703, regularProfile, "https://live2.example.com/", 5000L);
        TabModelSelector initializedSelector2 =
                createSelector(
                        regularProfile,
                        incognitoProfile,
                        List.of(liveTab2),
                        Collections.emptyList());
        TabModel regularModel2 = initializedSelector2.getModel(false);
        when(selector2.isTabStateInitialized()).thenReturn(true);
        when(selector2.getModel(false)).thenReturn(regularModel2);
        when(selector2.getCurrentModel()).thenReturn(regularModel2);
        for (TabModelSelectorObserver observer : new ArrayList<>(selector2Observers)) {
            observer.onTabStateInitialized();
        }

        assertEquals(observersBeforeInit - 1, selector2Observers.size());
        assertEquals(List.of(selector1, selector2), appOrch.getActivityTabModelSelectors());

        CustomTabAppTabModel model2 = awaitTabModel(appOrch.createTabModel());
        assertEquals(3, model2.getCount());
        assertEquals(700, model2.getTabAt(0).getId());
        assertSame(liveTab1, model2.getTabAt(1));
        assertSame(liveTab2, model2.getTabAt(2));
        assertNull(model2.getCurrentTabSupplier().get());
        model2.destroy();

        // Releasing mActivity1 schedules a merge; createTabModel() serializes behind it and
        // excludes selector1.
        appOrch.releaseActivity(mActivity1);
        CustomTabAppTabModel model3 = awaitTabModel(appOrch.createTabModel());
        assertEquals(2, model3.getCount());
        Tab ownedTab3 = model3.getTabAt(0);
        assertEquals(700, ownedTab3.getId());
        assertSame(liveTab2, model3.getTabAt(1));

        // Releasing the last activity destroys the orchestrator while caller retains model3 until
        // model3.destroy().
        appOrch.releaseActivity(mActivity2);
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(appOrch.isDestroyedForTesting());
        assertFalse(model3.isDestroyed());
        model3.destroy();
        assertTrue(ownedTab3.isDestroyed());
        assertFalse(liveTab2.isDestroyed());
    }

    @Test
    public void testCreateTabModelValidatesMatchingNonNullRegularProfiles() {
        CustomTabAppTabModelOrchestrator appOrch =
                CustomTabAppTabModelOrchestrator.getOrCreate(mActivity1, CLIENT_PACKAGE, ACCOUNT_A);
        CustomTabAppTabModelOrchestrator.getOrCreate(mActivity2, CLIENT_PACKAGE, ACCOUNT_A);
        RobolectricUtil.runAllBackgroundAndUi();

        // 1. Empty mActivityTabModelSelectors -> throws IllegalStateException.
        assertThrows(IllegalStateException.class, appOrch::createTabModel);

        // 2. Selector whose regular TabModel has a null Profile -> throws IllegalStateException.
        TabModel model1 = mock(TabModel.class);
        when(model1.getProfile()).thenReturn(null);
        TabModelSelector selector1 = mock(TabModelSelector.class);
        when(selector1.isTabStateInitialized()).thenReturn(true);
        when(selector1.getModel(false)).thenReturn(model1);
        when(selector1.getCurrentModel()).thenReturn(model1);
        when(selector1.getCurrentTabModelSupplier())
                .thenReturn(ObservableSuppliers.createMonotonic(model1));
        publishSelectorToActivity(mActivity1, selector1);
        assertThrows(IllegalStateException.class, appOrch::createTabModel);

        // 3. Selector whose regular TabModel has an OTR Profile -> throws IllegalStateException.
        Profile otrProfile = mock(Profile.class);
        when(otrProfile.isOffTheRecord()).thenReturn(true);
        when(model1.getProfile()).thenReturn(otrProfile);
        assertThrows(IllegalStateException.class, appOrch::createTabModel);

        // 4. Selector whose regular TabModel has a shutting-down Profile -> throws
        // IllegalStateException.
        Profile shuttingDownProfile = mock(Profile.class);
        when(shuttingDownProfile.shutdownStarted()).thenReturn(true);
        when(model1.getProfile()).thenReturn(shuttingDownProfile);
        assertThrows(IllegalStateException.class, appOrch::createTabModel);

        // 5. Two selectors with different regular Profile instances -> throws
        // IllegalStateException.
        Profile profileA = mock(Profile.class);
        Profile profileB = mock(Profile.class);
        when(model1.getProfile()).thenReturn(profileA);

        TabModel model2 = mock(TabModel.class);
        when(model2.getProfile()).thenReturn(profileB);
        TabModelSelector selector2 = mock(TabModelSelector.class);
        when(selector2.isTabStateInitialized()).thenReturn(true);
        when(selector2.getModel(false)).thenReturn(model2);
        when(selector2.getCurrentModel()).thenReturn(model2);
        when(selector2.getCurrentTabModelSupplier())
                .thenReturn(ObservableSuppliers.createMonotonic(model2));
        publishSelectorToActivity(mActivity2, selector2);
        assertThrows(IllegalStateException.class, appOrch::createTabModel);

        appOrch.releaseActivity(mActivity1);
        appOrch.releaseActivity(mActivity2);
        RobolectricUtil.runAllBackgroundAndUi();
    }

    @Test
    public void testCreateTabModelAfterDestroyReturnsDestroyedEmpty() {
        CustomTabAppTabModelOrchestrator appOrch =
                CustomTabAppTabModelOrchestrator.getOrCreate(mActivity1, CLIENT_PACKAGE, ACCOUNT_A);
        // Destroy while the startup background metadata merge is still pending.
        appOrch.destroy();

        Promise<CustomTabAppTabModel> beforeDrain = appOrch.createTabModel();
        assertTrue(beforeDrain.isFulfilled());
        assertTrue(beforeDrain.getResult().isDestroyed());
        assertFalse(beforeDrain.getResult().isTabStateInitialized());
        assertEquals(0, beforeDrain.getResult().getCount());

        RobolectricUtil.runAllBackgroundAndUi();

        Promise<CustomTabAppTabModel> afterDrain = appOrch.createTabModel();
        assertTrue(afterDrain.isFulfilled());
        assertTrue(afterDrain.getResult().isDestroyed());
        assertEquals(0, afterDrain.getResult().getCount());

        // Destroying while a createTabModel() read is in-flight also fulfills with a destroyed
        // empty model.
        Profile regularProfile = mock(Profile.class);
        Profile incognitoProfile = mock(Profile.class);
        when(incognitoProfile.isOffTheRecord()).thenReturn(true);
        TabModelSelector selector =
                createSelector(
                        regularProfile,
                        incognitoProfile,
                        Collections.emptyList(),
                        Collections.emptyList());
        TestCustomTabActivity activity3 =
                new TestCustomTabActivity(
                        TASK_ID, mPolicy1, mock(CustomTabActivityNavigationController.class));
        CustomTabAppTabModelOrchestrator appOrch2 =
                CustomTabAppTabModelOrchestrator.getOrCreate(activity3, CLIENT_PACKAGE, ACCOUNT_A);
        publishSelectorToActivity(activity3, selector);

        Promise<CustomTabAppTabModel> inFlight = appOrch2.createTabModel();
        assertTrue(inFlight.isPending());
        appOrch2.destroy();

        CustomTabAppTabModel result = awaitTabModel(inFlight);
        assertTrue(result.isDestroyed());
        assertFalse(result.isTabStateInitialized());
        assertEquals(0, result.getCount());
    }

    @Test
    public void testReleaseActivityBeforeTabStateInitializedRemovesObserver() {
        CustomTabAppTabModelOrchestrator appOrch =
                CustomTabAppTabModelOrchestrator.getOrCreate(mActivity1, CLIENT_PACKAGE, ACCOUNT_A);
        CustomTabAppTabModelOrchestrator.getOrCreate(mActivity2, CLIENT_PACKAGE, ACCOUNT_A);
        RobolectricUtil.runAllBackgroundAndUi();

        TabModel model1 = mock(TabModel.class);
        TabModelSelector selector1 = mock(TabModelSelector.class);
        when(selector1.isTabStateInitialized()).thenReturn(true);
        when(selector1.getCurrentModel()).thenReturn(model1);
        when(selector1.getCurrentTabModelSupplier())
                .thenReturn(ObservableSuppliers.createMonotonic(model1));
        publishSelectorToActivity(mActivity1, selector1);

        TabModel model2 = mock(TabModel.class);
        TabModelSelector selector2 = mock(TabModelSelector.class);
        List<TabModelSelectorObserver> selector2Observers = new ArrayList<>();
        List<TabModelSelectorObserver> removedObservers = new ArrayList<>();
        doAnswer(
                        inv -> {
                            selector2Observers.add(inv.getArgument(0));
                            return null;
                        })
                .when(selector2)
                .addObserver(any());
        doAnswer(
                        inv -> {
                            TabModelSelectorObserver observer = inv.getArgument(0);
                            selector2Observers.remove(observer);
                            removedObservers.add(observer);
                            return null;
                        })
                .when(selector2)
                .removeObserver(any());
        when(selector2.isTabStateInitialized()).thenReturn(false);
        when(selector2.getCurrentModel()).thenReturn(model2);
        when(selector2.getCurrentTabModelSupplier())
                .thenReturn(ObservableSuppliers.createMonotonic(model2));
        publishSelectorToActivity(mActivity2, selector2);

        int observersBeforeRelease = selector2Observers.size();
        assertEquals(List.of(selector1), appOrch.getActivityTabModelSelectors());

        // Releasing mActivity2 removes the orchestrator's init observer, and even a late
        // onTabStateInitialized() callback cannot re-register selector2.
        appOrch.releaseActivity(mActivity2);
        assertEquals(observersBeforeRelease - 1, selector2Observers.size());
        assertEquals(1, removedObservers.size());

        removedObservers.get(0).onTabStateInitialized();
        assertEquals(List.of(selector1), appOrch.getActivityTabModelSelectors());

        appOrch.releaseActivity(mActivity1);
        RobolectricUtil.runAllBackgroundAndUi();
    }

    @Test
    public void testCreateTabModelRetriesWhenReleaseActivityRunsInFlight() {
        CustomTabAppTabModelUnitTest.setUpFrozenTabMocks();
        when(mIntentDataProvider.isTabbedCctEnabled()).thenReturn(true);
        when(mIntentDataProvider.getClientPackageName()).thenReturn(CLIENT_PACKAGE);
        when(mIntentDataProvider.getTabbedCctAccountId()).thenReturn(ACCOUNT_A);

        Profile regularProfile = mock(Profile.class);
        when(regularProfile.isOffTheRecord()).thenReturn(false);
        Profile incognitoProfile = mock(Profile.class);
        when(incognitoProfile.isOffTheRecord()).thenReturn(true);

        CustomTabTabPersistencePolicy realPolicy2 =
                new CustomTabTabPersistencePolicy(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mActivity2,
                        null,
                        mIntentDataProvider);
        TestCustomTabActivity activity2 =
                new TestCustomTabActivity(
                        TASK_ID, realPolicy2, mock(CustomTabActivityNavigationController.class));

        CustomTabAppTabModelOrchestrator appOrch =
                CustomTabAppTabModelOrchestrator.getOrCreate(mActivity1, CLIENT_PACKAGE, ACCOUNT_A);
        CustomTabAppTabModelOrchestrator.getOrCreate(activity2, CLIENT_PACKAGE, ACCOUNT_A);
        realPolicy2.setTaskRunner(appOrch.getTaskRunner());
        RobolectricUtil.runAllBackgroundAndUi();

        MockTab liveTab1 =
                CustomTabAppTabModelUnitTest.createLiveTab(
                        701, regularProfile, "https://live1.example.com/", 1000L);
        MockTab liveTab2 =
                CustomTabAppTabModelUnitTest.createLiveTab(
                        702, regularProfile, "https://retired702.example.com/", 4000L);
        publishSelectorToActivity(
                mActivity1,
                createSelector(
                        regularProfile,
                        incognitoProfile,
                        List.of(liveTab1),
                        Collections.emptyList()));
        publishSelectorToActivity(
                activity2,
                createSelector(
                        regularProfile,
                        incognitoProfile,
                        List.of(liveTab2),
                        Collections.emptyList()));

        // Persist activity2's active metadata and TabState on disk as saveState() would.
        File stateDir = realPolicy2.getOrCreateStateDirectory();
        CustomTabAppTabModelUnitTest.writeTabStateFile(
                stateDir, 702, "Retired 702", "https://retired702.example.com/", 4000L);
        writeMetadataFile(
                new File(stateDir, realPolicy2.getMetadataFileName()),
                new int[] {702},
                new String[] {"https://retired702.example.com/"});

        // Start createTabModel() with tab 702 as the active tab and let its initial background
        // read complete (before activity2 retires) while the UI post-back is still queued.
        Promise<CustomTabAppTabModel> promise =
                appOrch.createTabModel(() -> false, liveTab2.getId());
        assertTrue(promise.isPending());
        RobolectricUtil.runOneBackgroundTask();
        assertTrue(promise.isPending());

        // Simulate activity2 calling retainTabsOnFinish() before the UI post-back runs.
        realPolicy2.retireMetadataStateFileAsync();
        appOrch.releaseActivity(activity2);

        // The UI post-back detects the generation change and re-reads after the queued retire +
        // merge complete so tab 702 is not missed. activeTabId is forwarded across the retry, so
        // the retired (now frozen) tab 702 is still exposed as the current tab.
        CustomTabAppTabModel model = awaitTabModel(promise);
        assertEquals(2, model.getCount());
        assertSame(liveTab1, model.getTabAt(0));
        Tab retiredTab702 = model.getTabAt(1);
        assertEquals(702, retiredTab702.getId());
        assertEquals("Retired 702", retiredTab702.getTitle());
        assertTrue(retiredTab702.isFrozen());
        assertSame(retiredTab702, model.getCurrentTabSupplier().get());
        assertEquals(1, model.index());

        model.destroy();
        appOrch.releaseActivity(mActivity1);
        RobolectricUtil.runAllBackgroundAndUi();
    }

    @Test
    public void testCreateTabModelSkipsAllocationWhenCanceled() {
        WebContentsState.Natives webContentsStateJni =
                setUpFrozenTabEnvironmentWithoutMetadataStub();

        Profile regularProfile = mock(Profile.class);
        when(regularProfile.isOffTheRecord()).thenReturn(false);
        Profile incognitoProfile = mock(Profile.class);
        when(incognitoProfile.isOffTheRecord()).thenReturn(true);

        File stateDir =
                TabStateDirectory.getOrCreateCustomTabAppStateDirectory(CLIENT_PACKAGE, ACCOUNT_A);
        CustomTabAppTabModelUnitTest.writeTabStateFile(
                stateDir, 800, "Saved 800", "https://saved800.example.com/", 3000L);
        writeMetadataFile(
                new File(stateDir, CustomTabTabPersistencePolicy.APP_METADATA_FILE_NAME),
                new int[] {800},
                new String[] {"https://saved800.example.com/"});

        CustomTabAppTabModelOrchestrator appOrch =
                CustomTabAppTabModelOrchestrator.getOrCreate(mActivity1, CLIENT_PACKAGE, ACCOUNT_A);
        RobolectricUtil.runAllBackgroundAndUi();

        // Already canceled before starting: immediately returns a destroyed empty model without
        // needing an initialized selector or instantiating frozen tabs.
        Promise<CustomTabAppTabModel> preCanceled =
                appOrch.createTabModel(() -> true, Tab.INVALID_TAB_ID);
        assertTrue(preCanceled.isFulfilled());
        assertTrue(preCanceled.getResult().isDestroyed());
        assertEquals(0, preCanceled.getResult().getCount());

        publishSelectorToActivity(
                mActivity1,
                createSelector(
                        regularProfile,
                        incognitoProfile,
                        Collections.emptyList(),
                        Collections.emptyList()));

        // Canceled while the background read is in flight: skips frozen Tab instantiation on UI
        // post-back and fulfills with a destroyed empty model.
        AtomicBoolean canceled = new AtomicBoolean(false);
        Promise<CustomTabAppTabModel> inFlight =
                appOrch.createTabModel(canceled::get, Tab.INVALID_TAB_ID);
        assertTrue(inFlight.isPending());
        RobolectricUtil.runOneBackgroundTask();
        assertTrue(inFlight.isPending());

        canceled.set(true);
        CustomTabAppTabModel result = awaitTabModel(inFlight);
        assertTrue(result.isDestroyed());
        assertEquals(0, result.getCount());
        verify(webContentsStateJni, never()).getMetadata(any(), anyInt());

        appOrch.releaseActivity(mActivity1);
        RobolectricUtil.runAllBackgroundAndUi();
    }

    @Test
    public void testCreateTabModelSkipsAllocationWhenProfileShutdownStartsInFlight() {
        WebContentsState.Natives webContentsStateJni =
                setUpFrozenTabEnvironmentWithoutMetadataStub();

        Profile regularProfile = mock(Profile.class);
        when(regularProfile.isOffTheRecord()).thenReturn(false);
        when(regularProfile.shutdownStarted()).thenReturn(false);
        Profile incognitoProfile = mock(Profile.class);
        when(incognitoProfile.isOffTheRecord()).thenReturn(true);

        File stateDir =
                TabStateDirectory.getOrCreateCustomTabAppStateDirectory(CLIENT_PACKAGE, ACCOUNT_A);
        CustomTabAppTabModelUnitTest.writeTabStateFile(
                stateDir, 801, "Saved 801", "https://saved801.example.com/", 3000L);
        writeMetadataFile(
                new File(stateDir, CustomTabTabPersistencePolicy.APP_METADATA_FILE_NAME),
                new int[] {801},
                new String[] {"https://saved801.example.com/"});

        CustomTabAppTabModelOrchestrator appOrch =
                CustomTabAppTabModelOrchestrator.getOrCreate(mActivity1, CLIENT_PACKAGE, ACCOUNT_A);
        publishSelectorToActivity(
                mActivity1,
                createSelector(
                        regularProfile,
                        incognitoProfile,
                        Collections.emptyList(),
                        Collections.emptyList()));
        RobolectricUtil.runAllBackgroundAndUi();

        Promise<CustomTabAppTabModel> inFlight = appOrch.createTabModel();
        assertTrue(inFlight.isPending());
        RobolectricUtil.runOneBackgroundTask();
        assertTrue(inFlight.isPending());

        // Profile shutdown starts before the UI post-back runs.
        when(regularProfile.shutdownStarted()).thenReturn(true);
        CustomTabAppTabModel result = awaitTabModel(inFlight);
        assertTrue(result.isDestroyed());
        assertEquals(0, result.getCount());
        verify(webContentsStateJni, never()).getMetadata(any(), anyInt());

        appOrch.releaseActivity(mActivity1);
        RobolectricUtil.runAllBackgroundAndUi();
    }

    @Test
    public void testSwitchToTab_InCurrentActivity_SelectsTabInForeground() {
        CustomTabActivityTabFactory factory1 =
                createTabFactory(mActivity1, mPolicy1, "tab_state_active_77_uuid1");
        TabModelJniBridge normalModel1 = mock(TabModelJniBridge.class);
        MockTab tab10 = new MockTab(10, mProfile);
        TabModelOrchestrator activityOrch1 =
                attachMockRegularModel(
                        mActivity1,
                        factory1,
                        normalModel1,
                        List.of(tab10),
                        /* markInitialized= */ true);

        CustomTabAppTabModelOrchestrator appOrch =
                getOrCreateAndBind(mActivity1, CLIENT_PACKAGE, ACCOUNT_A);
        publishSelectorToActivity(mActivity1, activityOrch1.getTabModelSelector());
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(appOrch.switchToTab(mActivity1, 10));
        verify(mActivity1.getCustomTabActivityTabController()).selectTab(tab10);
        verify(mNavigationController1, never()).finish(anyInt());

        appOrch.releaseActivity(mActivity1);
        factory1.destroyTabModelOrchestrator();
        RobolectricUtil.runAllBackgroundAndUi();
    }

    @Test
    public void testSwitchToTab_InOtherActivitySingleTab_MovesTabAndClosesOtherActivity() {
        CustomTabActivityTabFactory factory1 =
                createTabFactory(mActivity1, mPolicy1, "tab_state_active_77_uuid1");
        CustomTabActivityTabFactory factory2 =
                createTabFactory(mActivity2, mPolicy2, "tab_state_active_77_uuid2");
        TabModelJniBridge normalModel1 = mock(TabModelJniBridge.class);
        MockTab tab10 = new MockTab(10, mProfile);
        TabModelOrchestrator activityOrch1 =
                attachMockRegularModel(
                        mActivity1,
                        factory1,
                        normalModel1,
                        List.of(tab10),
                        /* markInitialized= */ true);

        TabModelJniBridge normalModel2 = mock(TabModelJniBridge.class);
        MockTab tab20 = new MockTab(20, mProfile);
        List<Tab> tabs2 = List.of(tab20);
        when(normalModel2.iterator()).thenAnswer(inv -> tabs2.iterator());
        TabModelOrchestrator activityOrch2 =
                attachMockRegularModel(
                        mActivity2, factory2, normalModel2, tabs2, /* markInitialized= */ true);

        CustomTabAppTabModelOrchestrator appOrch =
                getOrCreateAndBind(mActivity1, CLIENT_PACKAGE, ACCOUNT_A);
        getOrCreateAndBind(mActivity2, CLIENT_PACKAGE, ACCOUNT_A);
        publishSelectorToActivity(mActivity1, activityOrch1.getTabModelSelector());
        publishSelectorToActivity(mActivity2, activityOrch2.getTabModelSelector());
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(appOrch.switchToTab(mActivity1, 20));

        // Finish with REPARENTING before detaching so onAllTabsClosed() cannot overwrite it.
        InOrder finishBeforeDetach =
                inOrder(
                        mActivity2.getCustomTabActivityNavigationController(),
                        mActivity2.getCustomTabActivityTabController());
        finishBeforeDetach
                .verify(mActivity2.getCustomTabActivityNavigationController())
                .finish(FinishReason.REPARENTING);
        finishBeforeDetach
                .verify(mActivity2.getCustomTabActivityTabController())
                .detachTabsForMove(List.of(tab20));

        // Tear down the source store before adopting so background saves cannot race with target.
        InOrder destroyBeforeAdopt =
                inOrder(activityOrch2, mActivity1.getCustomTabActivityTabController());
        destroyBeforeAdopt.verify(activityOrch2).destroyTabPersistentStore();
        destroyBeforeAdopt
                .verify(mActivity1.getCustomTabActivityTabController())
                .adoptReparentedTabs(List.of(tab20), tab20);

        verify(activityOrch2).clearCurrentWindow();
        verify(mPolicy2).deleteMetadataStateFileAsync();
        verify(mPolicy2, never()).retireMetadataStateFileAsync();
        assertEquals(1, appOrch.getActiveActivityCountForTesting());

        appOrch.releaseActivity(mActivity1);
        factory1.destroyTabModelOrchestrator();
        factory2.destroyTabModelOrchestrator();
        RobolectricUtil.runAllBackgroundAndUi();
    }

    @Test
    public void testSwitchToTab_InOtherActivityMultipleTabs_MovesEntireTabModelAndClosesOther() {
        CustomTabActivityTabFactory factory1 =
                createTabFactory(mActivity1, mPolicy1, "tab_state_active_77_uuid1");
        CustomTabActivityTabFactory factory2 =
                createTabFactory(mActivity2, mPolicy2, "tab_state_active_77_uuid2");
        TabModelJniBridge normalModel1 = mock(TabModelJniBridge.class);
        MockTab tab10 = new MockTab(10, mProfile);
        TabModelOrchestrator activityOrch1 =
                attachMockRegularModel(
                        mActivity1,
                        factory1,
                        normalModel1,
                        List.of(tab10),
                        /* markInitialized= */ true);

        TabModelJniBridge normalModel2 = mock(TabModelJniBridge.class);
        MockTab openerTab20 = new MockTab(20, mProfile);
        MockTab selectedTab21 = new MockTab(21, mProfile);
        MockTab closingTab22 = new MockTab(22, mProfile);
        MockTab placeholderTab23 = new MockTab(23, mProfile);
        closingTab22.setClosing(true);
        AppTabsPlaceholder.mark(placeholderTab23);
        List<Tab> tabs2 = List.of(openerTab20, selectedTab21, closingTab22, placeholderTab23);
        when(normalModel2.iterator()).thenAnswer(inv -> tabs2.iterator());
        TabModelOrchestrator activityOrch2 =
                attachMockRegularModel(
                        mActivity2, factory2, normalModel2, tabs2, /* markInitialized= */ true);

        CustomTabAppTabModelOrchestrator appOrch =
                getOrCreateAndBind(mActivity1, CLIENT_PACKAGE, ACCOUNT_A);
        getOrCreateAndBind(mActivity2, CLIENT_PACKAGE, ACCOUNT_A);
        publishSelectorToActivity(mActivity1, activityOrch1.getTabModelSelector());
        publishSelectorToActivity(mActivity2, activityOrch2.getTabModelSelector());
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(appOrch.switchToTab(mActivity1, 21));

        List<Tab> expectedMovedTabs = List.of(openerTab20, selectedTab21);
        InOrder finishBeforeDetach =
                inOrder(
                        mActivity2.getCustomTabActivityNavigationController(),
                        mActivity2.getCustomTabActivityTabController());
        finishBeforeDetach
                .verify(mActivity2.getCustomTabActivityNavigationController())
                .finish(FinishReason.REPARENTING);
        finishBeforeDetach
                .verify(mActivity2.getCustomTabActivityTabController())
                .detachTabsForMove(expectedMovedTabs);

        InOrder destroyBeforeAdopt =
                inOrder(activityOrch2, mActivity1.getCustomTabActivityTabController());
        destroyBeforeAdopt.verify(activityOrch2).destroyTabPersistentStore();
        destroyBeforeAdopt
                .verify(mActivity1.getCustomTabActivityTabController())
                .adoptReparentedTabs(expectedMovedTabs, selectedTab21);

        verify(activityOrch2).clearCurrentWindow();
        verify(activityOrch2, never()).saveState();
        verify(mPolicy2).deleteMetadataStateFileAsync();
        verify(mPolicy2, never()).retireMetadataStateFileAsync();
        assertEquals(1, appOrch.getActiveActivityCountForTesting());

        appOrch.releaseActivity(mActivity1);
        factory1.destroyTabModelOrchestrator();
        factory2.destroyTabModelOrchestrator();
        RobolectricUtil.runAllBackgroundAndUi();
    }

    @Test
    public void testSwitchToTab_ReturnsFalseWhenTornDownOrTargetInvalid() {
        CustomTabAppTabModelOrchestrator appOrch =
                getOrCreateAndBind(mActivity1, CLIENT_PACKAGE, ACCOUNT_A);
        RobolectricUtil.runAllBackgroundAndUi();

        // Target activity whose TabModels are not initialized yet returns false.
        assertFalse(appOrch.switchToTab(mActivity1, 10));

        CustomTabActivityTabFactory factory1 =
                createTabFactory(mActivity1, mPolicy1, "tab_state_active_77_uuid1");
        TabModelJniBridge normalModel1 = mock(TabModelJniBridge.class);
        MockTab tab10 = new MockTab(10, mProfile);
        MockTab closingTab11 = new MockTab(11, mProfile);
        MockTab destroyedTab12 = new MockTab(12, mProfile);
        MockTab placeholderTab13 = new MockTab(13, mProfile);
        closingTab11.setClosing(true);
        destroyedTab12.destroy();
        AppTabsPlaceholder.mark(placeholderTab13);
        TabModelOrchestrator activityOrch1 =
                attachMockRegularModel(
                        mActivity1,
                        factory1,
                        normalModel1,
                        List.of(tab10, closingTab11, destroyedTab12, placeholderTab13),
                        /* markInitialized= */ false);
        TabModelSelectorImpl selector1 = (TabModelSelectorImpl) activityOrch1.getTabModelSelector();
        publishSelectorToActivity(mActivity1, selector1);

        // Target activity whose TabModelSelector has not finished restoring state returns false.
        assertFalse(appOrch.switchToTab(mActivity1, 10));
        selector1.markTabStateInitialized();

        // Unregistered target activity returns false.
        assertFalse(appOrch.switchToTab(mActivity2, 10));

        // Finishing target activity returns false.
        mActivity1.setIsFinishingForTesting(true);
        assertFalse(appOrch.switchToTab(mActivity1, 10));
        mActivity1.setIsFinishingForTesting(false);

        // INVALID_TAB_ID returns false.
        assertFalse(appOrch.switchToTab(mActivity1, Tab.INVALID_TAB_ID));

        // Closing, destroyed, or placeholder tabs in target activity return false.
        assertFalse(appOrch.switchToTab(mActivity1, 11));
        assertFalse(appOrch.switchToTab(mActivity1, 12));
        assertFalse(appOrch.switchToTab(mActivity1, 13));

        // Non-existent tab ID returns false.
        assertFalse(appOrch.switchToTab(mActivity1, 999));

        // Torn-down orchestrator returns false.
        appOrch.destroy();
        assertFalse(appOrch.switchToTab(mActivity1, 10));

        factory1.destroyTabModelOrchestrator();
        RobolectricUtil.runAllBackgroundAndUi();
    }

    @Test
    public void testSwitchToTab_SkipsUninitializedFinishingAndClosingSourceTabs() {
        CustomTabActivityTabFactory factory1 =
                createTabFactory(mActivity1, mPolicy1, "tab_state_active_77_uuid1");
        CustomTabActivityTabFactory factory2 =
                createTabFactory(mActivity2, mPolicy2, "tab_state_active_77_uuid2");
        TabModelJniBridge normalModel1 = mock(TabModelJniBridge.class);
        MockTab tab10 = new MockTab(10, mProfile);
        TabModelOrchestrator activityOrch1 =
                attachMockRegularModel(
                        mActivity1,
                        factory1,
                        normalModel1,
                        List.of(tab10),
                        /* markInitialized= */ true);

        TabModelJniBridge normalModel2 = mock(TabModelJniBridge.class);
        MockTab tab20 = new MockTab(20, mProfile);
        MockTab closingTab21 = new MockTab(21, mProfile);
        MockTab destroyedTab22 = new MockTab(22, mProfile);
        MockTab placeholderTab23 = new MockTab(23, mProfile);
        closingTab21.setClosing(true);
        destroyedTab22.destroy();
        AppTabsPlaceholder.mark(placeholderTab23);
        TabModelOrchestrator activityOrch2 =
                attachMockRegularModel(
                        mActivity2,
                        factory2,
                        normalModel2,
                        List.of(tab20, closingTab21, destroyedTab22, placeholderTab23),
                        /* markInitialized= */ false);
        TabModelSelectorImpl selector2 = (TabModelSelectorImpl) activityOrch2.getTabModelSelector();

        CustomTabAppTabModelOrchestrator appOrch =
                getOrCreateAndBind(mActivity1, CLIENT_PACKAGE, ACCOUNT_A);
        getOrCreateAndBind(mActivity2, CLIENT_PACKAGE, ACCOUNT_A);
        publishSelectorToActivity(mActivity1, activityOrch1.getTabModelSelector());
        publishSelectorToActivity(mActivity2, selector2);
        RobolectricUtil.runAllBackgroundAndUi();

        // Source activity whose TabModelSelector has not finished restoring state is skipped.
        assertFalse(appOrch.switchToTab(mActivity1, 20));
        verify(mActivity1.getCustomTabActivityTabController(), never())
                .adoptReparentedTabs(any(), any());

        // Once tab state is initialized, closing, destroyed, and placeholder source tabs are
        // skipped.
        selector2.markTabStateInitialized();
        assertFalse(appOrch.switchToTab(mActivity1, 21));
        assertFalse(appOrch.switchToTab(mActivity1, 22));
        assertFalse(appOrch.switchToTab(mActivity1, 23));
        verify(mActivity1.getCustomTabActivityTabController(), never())
                .adoptReparentedTabs(any(), any());

        // A finishing source activity is also skipped.
        mActivity2.setIsFinishingForTesting(true);
        assertFalse(appOrch.switchToTab(mActivity1, 20));
        verify(mActivity1.getCustomTabActivityTabController(), never())
                .adoptReparentedTabs(any(), any());

        appOrch.releaseActivity(mActivity1);
        appOrch.releaseActivity(mActivity2);
        factory1.destroyTabModelOrchestrator();
        factory2.destroyTabModelOrchestrator();
        RobolectricUtil.runAllBackgroundAndUi();
    }

    @Test
    public void testSwitchToTab_FrozenTabInAppMetadata_RestoresAndRemovesFromAppMetadata()
            throws Exception {
        CustomTabAppTabModelUnitTest.setUpFrozenTabMocks();
        Profile regularProfile = mock(Profile.class);
        when(regularProfile.isOffTheRecord()).thenReturn(false);

        File stateDir =
                TabStateDirectory.getOrCreateCustomTabAppStateDirectory(CLIENT_PACKAGE, ACCOUNT_A);
        CustomTabAppTabModelUnitTest.writeTabStateFile(
                stateDir, 800, "Saved 800", "https://saved800.example.com/", 3000L);
        File appMetadataFile =
                new File(stateDir, CustomTabTabPersistencePolicy.APP_METADATA_FILE_NAME);
        writeMetadataFile(
                appMetadataFile,
                new int[] {800, 801},
                new String[] {"https://saved800.example.com/", "https://saved801.example.com/"});

        CustomTabActivityTabFactory factory1 =
                createTabFactory(mActivity1, mPolicy1, "tab_state_active_77_uuid1");
        TabModelJniBridge normalModel1 = mock(TabModelJniBridge.class);
        MockTab liveTab10 = new MockTab(10, regularProfile);
        List<Tab> tabs1 = List.of(liveTab10);
        when(normalModel1.getProfile()).thenReturn(regularProfile);
        when(normalModel1.iterator()).thenAnswer(inv -> tabs1.iterator());
        TabModelOrchestrator activityOrch1 =
                attachMockRegularModel(
                        mActivity1, factory1, normalModel1, tabs1, /* markInitialized= */ true);

        Tab restored800 = mock(Tab.class);
        Tab restored801 = mock(Tab.class);
        when(mActivity1
                        .getCustomTabActivityTabController()
                        .restoreFrozenAppTab(
                                eq(800),
                                notNull(),
                                eq("https://saved800.example.com/"),
                                eq(CLIENT_PACKAGE)))
                .thenReturn(restored800);
        when(mActivity1
                        .getCustomTabActivityTabController()
                        .restoreFrozenAppTab(
                                eq(801),
                                isNull(),
                                eq("https://saved801.example.com/"),
                                eq(CLIENT_PACKAGE)))
                .thenReturn(restored801);

        CustomTabAppTabModelOrchestrator appOrch =
                getOrCreateAndBind(mActivity1, CLIENT_PACKAGE, ACCOUNT_A);
        publishSelectorToActivity(mActivity1, activityOrch1.getTabModelSelector());
        RobolectricUtil.runAllBackgroundAndUi();

        // Before createTabModel() populates cached persisted tabs, switchToTab() returns false.
        assertFalse(appOrch.switchToTab(mActivity1, 800));

        // Switching to a live tab clears cached persisted tabs so buffers are not retained.
        CustomTabAppTabModel beforeLiveSwitch = awaitTabModel(appOrch.createTabModel());
        beforeLiveSwitch.destroy();
        assertTrue(appOrch.switchToTab(mActivity1, 10));
        assertFalse(appOrch.switchToTab(mActivity1, 800));

        // Load persisted tabs via createTabModel() and destroy the snapshot model before switching.
        CustomTabAppTabModel initialModel = awaitTabModel(appOrch.createTabModel());
        assertNotNull(initialModel.getTabById(800));
        assertNotNull(initialModel.getTabById(801));
        initialModel.destroy();

        // Restore first frozen tab 800 synchronously -> removed from tab_state_app, leaving 801.
        assertTrue(appOrch.switchToTab(mActivity1, 800));

        // createTabModel() serializes behind the removal task on the sequenced task runner.
        CustomTabAppTabModel modelAfterFirstRestore = awaitTabModel(appOrch.createTabModel());
        assertNull(modelAfterFirstRestore.getTabById(800));
        assertNotNull(modelAfterFirstRestore.getTabById(801));
        modelAfterFirstRestore.destroy();

        assertTrue(appMetadataFile.exists());
        assertEquals(List.of(801), readTabIdsFromMetadataFile(appMetadataFile));

        // Restore last frozen tab 801 (metadata-only fallback) -> tab_state_app deleted once empty.
        assertTrue(appOrch.switchToTab(mActivity1, 801));
        RobolectricUtil.runAllBackgroundAndUi();
        assertFalse(appMetadataFile.exists());

        // Already-restored tab 801 is evicted from the cache and not resurrected if no longer live.
        assertFalse(appOrch.switchToTab(mActivity1, 801));

        // Non-existent tab ID returns false.
        assertFalse(appOrch.switchToTab(mActivity1, 999));

        appOrch.releaseActivity(mActivity1);
        factory1.destroyTabModelOrchestrator();
        RobolectricUtil.runAllBackgroundAndUi();
    }

    @Test
    public void testSwitchToTab_FrozenTabRestoreFails_ReturnsFalseAndKeepsAppMetadata()
            throws Exception {
        setUpFrozenTabEnvironmentWithoutMetadataStub();
        Profile regularProfile = mock(Profile.class);
        when(regularProfile.isOffTheRecord()).thenReturn(false);

        File stateDir =
                TabStateDirectory.getOrCreateCustomTabAppStateDirectory(CLIENT_PACKAGE, ACCOUNT_A);
        File appMetadataFile =
                new File(stateDir, CustomTabTabPersistencePolicy.APP_METADATA_FILE_NAME);
        writeMetadataFile(
                appMetadataFile, new int[] {804}, new String[] {"https://saved804.example.com/"});

        CustomTabActivityTabFactory factory1 =
                createTabFactory(mActivity1, mPolicy1, "tab_state_active_77_uuid1");
        TabModelJniBridge normalModel1 = mock(TabModelJniBridge.class);
        when(normalModel1.getProfile()).thenReturn(regularProfile);
        when(normalModel1.iterator()).thenAnswer(inv -> Collections.emptyIterator());
        TabModelOrchestrator activityOrch1 =
                attachMockRegularModel(
                        mActivity1,
                        factory1,
                        normalModel1,
                        Collections.emptyList(),
                        /* markInitialized= */ true);

        when(mActivity1
                        .getCustomTabActivityTabController()
                        .restoreFrozenAppTab(
                                eq(804),
                                isNull(),
                                eq("https://saved804.example.com/"),
                                eq(CLIENT_PACKAGE)))
                .thenReturn(null);

        CustomTabAppTabModelOrchestrator appOrch =
                getOrCreateAndBind(mActivity1, CLIENT_PACKAGE, ACCOUNT_A);
        publishSelectorToActivity(mActivity1, activityOrch1.getTabModelSelector());
        RobolectricUtil.runAllBackgroundAndUi();

        CustomTabAppTabModel model = awaitTabModel(appOrch.createTabModel());
        model.destroy();

        assertFalse(appOrch.switchToTab(mActivity1, 804));
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(List.of(804), readTabIdsFromMetadataFile(appMetadataFile));

        appOrch.releaseActivity(mActivity1);
        factory1.destroyTabModelOrchestrator();
        RobolectricUtil.runAllBackgroundAndUi();
    }

    @Test
    public void testSwitchToTab_SkipsPersistedTabAlreadyLiveInTabModel() {
        setUpFrozenTabEnvironmentWithoutMetadataStub();
        Profile regularProfile = mock(Profile.class);
        when(regularProfile.isOffTheRecord()).thenReturn(false);

        File stateDir =
                TabStateDirectory.getOrCreateCustomTabAppStateDirectory(CLIENT_PACKAGE, ACCOUNT_A);
        File appMetadataFile =
                new File(stateDir, CustomTabTabPersistencePolicy.APP_METADATA_FILE_NAME);
        writeMetadataFile(
                appMetadataFile, new int[] {10}, new String[] {"https://stale10.example.com/"});

        CustomTabActivityTabFactory factory1 =
                createTabFactory(mActivity1, mPolicy1, "tab_state_active_77_uuid1");
        TabModelJniBridge normalModel1 = mock(TabModelJniBridge.class);
        MockTab liveTab10 = new MockTab(10, regularProfile);
        List<Tab> tabs1 = new ArrayList<>(List.of(liveTab10));
        when(normalModel1.getProfile()).thenReturn(regularProfile);
        when(normalModel1.iterator()).thenAnswer(inv -> tabs1.iterator());
        TabModelOrchestrator activityOrch1 =
                attachMockRegularModel(
                        mActivity1, factory1, normalModel1, tabs1, /* markInitialized= */ true);

        CustomTabAppTabModelOrchestrator appOrch =
                getOrCreateAndBind(mActivity1, CLIENT_PACKAGE, ACCOUNT_A);
        publishSelectorToActivity(mActivity1, activityOrch1.getTabModelSelector());
        RobolectricUtil.runAllBackgroundAndUi();

        CustomTabAppTabModel model = awaitTabModel(appOrch.createTabModel());
        model.destroy();

        // Simulate tab 10 closing after createTabModel() ran: because tab 10 was already live, its
        // stale tab_state_app entry must not have been cached in mPersistedTabs.
        tabs1.remove(liveTab10);
        assertFalse(appOrch.switchToTab(mActivity1, 10));
        verify(mActivity1.getCustomTabActivityTabController(), never())
                .restoreFrozenAppTab(anyInt(), any(), any(), any());

        appOrch.releaseActivity(mActivity1);
        factory1.destroyTabModelOrchestrator();
        RobolectricUtil.runAllBackgroundAndUi();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testCreateTabModels_propagatesSecondaryProfileToken() {
        String encodedToken =
                Base64.getUrlEncoder()
                        .withoutPadding()
                        .encodeToString(
                                ProfileToken.newBuilder()
                                        .setRelativePath("Profile 2")
                                        .build()
                                        .toByteArray());
        ActivityProfileProvider secondaryProvider =
                new ActivityProfileProvider(mock(ActivityLifecycleDispatcher.class), encodedToken);
        when(mPolicy1.getMetadataFileName()).thenReturn("tab_state_active_77_uuid1");
        when(mIntentDataProvider.getCustomTabMode()).thenReturn(CustomTabProfileType.REGULAR);
        CustomTabActivityTabFactory factory =
                new CustomTabActivityTabFactory(
                        mActivity1,
                        mPolicy1,
                        mWindowAndroid,
                        secondaryProvider,
                        mDelegateFactory,
                        mIntentDataProvider,
                        mTabCreatorManager,
                        SupplierUtils.ofNull(),
                        SupplierUtils.ofNull(),
                        mSessionStateCryptor);
        factory.setActivityType(ActivityType.CUSTOM_TAB);
        TabModelOrchestrator orchestrator = factory.createTabModelOrchestrator();
        try {
            secondaryProvider.set(mProfileProvider);
            factory.createTabModels();
            assertEquals(
                    "Profile 2",
                    orchestrator.getOriginalProfileTokenForTesting().getRelativePath());
            factory.destroyTabModelOrchestrator();
        } finally {
            secondaryProvider.onDestroy();
        }
    }
}
