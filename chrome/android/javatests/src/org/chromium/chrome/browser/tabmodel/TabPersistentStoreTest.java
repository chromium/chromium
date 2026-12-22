// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentCaptor.captor;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Context;
import android.os.Looper;
import android.util.Pair;

import androidx.test.filters.SmallTest;
import androidx.test.platform.app.InstrumentationRegistry;

import org.junit.After;
import org.junit.AfterClass;
import org.junit.Before;
import org.junit.BeforeClass;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ApplicationStatus.ActivityStateListener;
import org.chromium.base.ContextUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TriState;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.task.AsyncTask;
import org.chromium.base.test.util.AdvancedMockContext;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.Matchers;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.app.ChromeActivity;
import org.chromium.chrome.browser.app.metrics.LaunchCauseMetrics;
import org.chromium.chrome.browser.app.tabmodel.HeadlessTabModelOrchestrator;
import org.chromium.chrome.browser.app.tabmodel.ShadowTabStoreValidator;
import org.chromium.chrome.browser.app.tabmodel.TabModelOrchestrator;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.init.ActivityProfileProvider;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.profiles.ProfileTokenProvider;
import org.chromium.chrome.browser.session_crypto.SessionStateCryptor;
import org.chromium.chrome.browser.tab.MockTab;
import org.chromium.chrome.browser.tab.MockTabAttributes;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabDestroyStatus;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab.TabState;
import org.chromium.chrome.browser.tab.TabStateAttributes;
import org.chromium.chrome.browser.tab.TabStateAttributesRegistry;
import org.chromium.chrome.browser.tab.TabStateExtractor;
import org.chromium.chrome.browser.tab.TabStateStorageFlagHelper;
import org.chromium.chrome.browser.tab.TabStateStorageService;
import org.chromium.chrome.browser.tab.TabStateStorageServiceFactory;
import org.chromium.chrome.browser.tab.WebContentsState;
import org.chromium.chrome.browser.tab.state.ShoppingPersistedTabData;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabmodel.NextTabPolicy.NextTabPolicySupplier;
import org.chromium.chrome.browser.tabmodel.PersistentStoreMigrationManager.StoreType;
import org.chromium.chrome.browser.tabmodel.TabPersistentStore.TabPersistentStoreObserver;
import org.chromium.chrome.browser.tabmodel.TabPersistentStoreImpl.MigrateTabTask;
import org.chromium.chrome.browser.tabmodel.TabPersistentStoreImpl.TabRestoreDetails;
import org.chromium.chrome.browser.tabmodel.TabPersistentStoreImpl.TabRestoreMethod;
import org.chromium.chrome.browser.tabmodel.TestTabModelDirectory.TabModelMetaDataInfo;
import org.chromium.chrome.browser.tabmodel.TestTabModelDirectory.TabStateInfo;
import org.chromium.chrome.browser.tabpersistence.TabStateDirectory;
import org.chromium.chrome.browser.tabpersistence.TabStateFileManager;
import org.chromium.chrome.browser.tabwindow.TabModelSelectorFactory;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.browser.tabwindow.WindowId;
import org.chromium.chrome.browser.ui.RootUiCoordinator;
import org.chromium.chrome.browser.ui.appmenu.AppMenuPropertiesDelegate;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabCreator;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabCreatorManager;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModel;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModelSelector;
import org.chromium.content_public.browser.test.NativeLibraryTestUtils;
import org.chromium.ui.modaldialog.ModalDialogManager;

import java.io.File;
import java.nio.ByteBuffer;
import java.util.ArrayList;
import java.util.concurrent.Callable;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.TimeoutException;

/** Tests for the TabPersistentStore. */
// TODO(crbug.com/40167624) reintroduce batching - batching was removed because introducing
// parameterized tests caused cross-talk between tests.
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add(ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE)
@EnableFeatures({ChromeFeatureList.ANDROID_TAB_SKIP_SAVE_TABS_TASK_KILLSWITCH})
public class TabPersistentStoreTest {
    private ChromeActivity mChromeActivity;

    private static final int SELECTOR_INDEX = 0;

    private static final int PREV_ROOT_ID = 32;
    private static final int NEW_ROOT_ID = 42;

    private static class TabRestoredDetails {
        public final int index;
        public final int id;
        public final String url;
        public final boolean isStandardActiveIndex;
        public final boolean isIncognitoActiveIndex;
        public final @TriState int isIncognito;

        /** Store information about a Tab that's been restored. */
        TabRestoredDetails(
                int index,
                int id,
                String url,
                boolean isStandardActiveIndex,
                boolean isIncognitoActiveIndex,
                @TriState int isIncognito) {
            this.index = index;
            this.id = id;
            this.url = url;
            this.isStandardActiveIndex = isStandardActiveIndex;
            this.isIncognitoActiveIndex = isIncognitoActiveIndex;
            this.isIncognito = isIncognito;
        }
    }

    /** Used when testing interactions of TabPersistentStore with real {@link TabModelImpl}s. */
    static class TestTabModelSelector extends TabModelSelectorBase implements TabModelDelegate {
        final TabPersistentStoreImpl mTabPersistentStore;
        final MockTabPersistentStoreObserver mTabPersistentStoreObserver;
        // Required to ensure TabContentManager is not null.
        private final TabContentManager mMockTabContentManager;

        public TestTabModelSelector(
                Context context,
                OneshotSupplier<ProfileProvider> profileProviderSupplier,
                TabCreatorManager tabCreatorManager)
                throws Exception {
            super(tabCreatorManager, false);
            mTabPersistentStoreObserver = new MockTabPersistentStoreObserver();
            // Use of a mockito object here is ok as this object is not important to the test. A
            // real object is not available from {@link ChromeActivity} due to the test structure.
            // {@link TabModelImpl} requires a non-null {@link TabContentManager} to initialize.
            mMockTabContentManager = mock(TabContentManager.class);
            mTabPersistentStore =
                    ThreadUtils.runOnUiThreadBlocking(
                            new Callable<>() {
                                @Override
                                public TabPersistentStoreImpl call() {
                                    TabPersistencePolicy persistencePolicy =
                                            createTabPersistencePolicy(0, true, true);
                                    persistencePolicy.setTabContentManager(mMockTabContentManager);
                                    TabPersistentStoreImpl tabPersistentStore =
                                            new TabPersistentStoreImpl(
                                                    TabOrchestratorType.TABBED,
                                                    persistencePolicy,
                                                    ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                                                    TestTabModelSelector.this,
                                                    getTabCreatorManager(),
                                                    TabWindowManagerSingleton.getInstance(),
                                                    sSessionStateCryptor,
                                                    /* isAuthoritative= */ true,
                                                    /* recordLegacyTabCountMetrics= */ true);
                                    tabPersistentStore.addObserver(mTabPersistentStoreObserver);
                                    return tabPersistentStore;
                                }
                            });

            Profile profile = profileProviderSupplier.get().getOriginalProfile();
            TabModelInternal regularTabModel = new MockTabModel(profile, null);
            Profile incognitoProfile = profileProviderSupplier.get().getOffTheRecordProfile(true);
            IncognitoTabModelInternal incognitoTabModel = new MockTabModel(incognitoProfile, null);
            initialize(regularTabModel, incognitoTabModel);
        }

        @Override
        public void requestToShowTab(Tab tab, @TabSelectionType int type) {}

        @Override
        public @Nullable Profile getProfile(boolean offTheRecord) {
            return getModel(offTheRecord).getProfile();
        }
    }

    static class MockTabPersistentStoreObserver implements TabPersistentStoreObserver {
        public final CallbackHelper initializedCallback = new CallbackHelper();
        public final CallbackHelper detailsReadCallback = new CallbackHelper();
        public final CallbackHelper stateLoadedCallback = new CallbackHelper();
        public final CallbackHelper listWrittenCallback = new CallbackHelper();
        public final ArrayList<TabRestoredDetails> details = new ArrayList<>();

        public int mTabCountAtStartup = -1;

        @Override
        public void onInitialized(int tabCountAtStartup) {
            mTabCountAtStartup = tabCountAtStartup;
            initializedCallback.notifyCalled();
        }

        @Override
        public void onDetailsRead(
                int index,
                int id,
                String url,
                boolean isStandardActiveIndex,
                boolean isIncognitoActiveIndex,
                @TriState int isIncognito,
                boolean fromMerge) {
            details.add(
                    new TabRestoredDetails(
                            index,
                            id,
                            url,
                            isStandardActiveIndex,
                            isIncognitoActiveIndex,
                            isIncognito));
            detailsReadCallback.notifyCalled();
        }

        @Override
        public void onStateLoaded() {
            stateLoadedCallback.notifyCalled();
        }

        @Override
        public void onMetadataSavedAsynchronously() {
            listWrittenCallback.notifyCalled();
        }
    }

    private static final TabModelSelectorFactory sMockTabModelSelectorFactory =
            new TabModelSelectorFactory() {
                @Override
                public TabModelSelector buildTabbedSelector(
                        Context context,
                        ModalDialogManager modalDialogManager,
                        OneshotSupplier<ProfileProvider> profileProviderSupplier,
                        TabCreatorManager tabCreatorManager,
                        NextTabPolicySupplier nextTabPolicySupplier,
                        @SupportedProfileType int supportedProfileType) {
                    try {
                        return new TestTabModelSelector(
                                context, profileProviderSupplier, tabCreatorManager);
                    } catch (Exception e) {
                        throw new RuntimeException(e);
                    }
                }

                @Override
                public Pair<TabModelSelector, Destroyable> buildHeadlessSelector(
                        @WindowId int windowId, Profile profile) {
                    return Pair.create(null, null);
                }
            };
    private static TabWindowManager sTabWindowManager;
    private static SessionStateCryptor sSessionStateCryptor;

    /** Class for mocking out the directory containing all of the TabState files. */
    private TestTabModelDirectory mMockDirectory;

    private AdvancedMockContext mAppContext;
    private SharedPreferencesManager mPreferences;

    // This is used to pretend we've started the activity, so we can attach a base context to the
    // activity.
    private final ActivityStateListener mActivityStateListener =
            (activity, state) -> {
                if (state == ActivityState.STARTED) {
                    mChromeActivity.onStart();
                }
            };

    @BeforeClass
    public static void beforeClassSetUp() {
        // Required for parameterized tests - otherwise we will fail
        // assert sInstance == null in setTabModelSelectorFactoryForTesting
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabWindowManagerSingleton.resetTabModelSelectorFactoryForTesting();
                    TabWindowManagerSingleton.setTabModelSelectorFactoryForTesting(
                            sMockTabModelSelectorFactory);
                    sTabWindowManager = TabWindowManagerSingleton.getInstance();
                });

        sSessionStateCryptor = new SessionStateCryptor();
    }

    @AfterClass
    public static void afterClassTearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                TabWindowManagerSingleton::resetTabModelSelectorFactoryForTesting);
    }

    @Before
    public void setUp() {
        NativeLibraryTestUtils.loadNativeLibraryAndInitBrowserProcess();
        TabPersistentStoreImpl.resetDeferredStartupCompleteForTesting();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mChromeActivity =
                            new ChromeActivity() {
                                @Override
                                protected Pair<? extends TabCreator, ? extends TabCreator>
                                        createTabCreators() {
                                    return null;
                                }

                                @Override
                                protected TabModelOrchestrator createTabModelOrchestrator() {
                                    return null;
                                }

                                @Override
                                protected void createTabModels() {}

                                @Override
                                protected @TabDestroyStatus int destroyTabModels() {
                                    return TabDestroyStatus.NO_SHUTDOWN;
                                }

                                @Override
                                protected LaunchCauseMetrics createLaunchCauseMetrics() {
                                    return null;
                                }

                                @Override
                                public AppMenuPropertiesDelegate createAppMenuPropertiesDelegate() {
                                    return null;
                                }

                                @Override
                                public @ActivityType int getActivityType() {
                                    return ActivityType.TABBED;
                                }

                                // This is intended to pretend we've started the activity, so we can
                                // attach a base context to the activity.
                                @Override
                                @SuppressWarnings("MissingSuperCall")
                                public void onStart() {
                                    if (getBaseContext() == null) {
                                        attachBaseContext(mAppContext);
                                    }
                                }

                                @Override
                                protected OneshotSupplier<ProfileProvider> createProfileProvider() {
                                    throw new IllegalStateException();
                                }

                                @Override
                                protected RootUiCoordinator createRootUiCoordinator() {
                                    return null;
                                }
                            };
                    ApplicationStatus.onStateChangeForTesting(
                            mChromeActivity, ActivityState.CREATED);
                });

        // Using an AdvancedMockContext allows us to use a fresh in-memory
        // SharedPreference.
        mAppContext =
                new AdvancedMockContext(
                        InstrumentationRegistry.getInstrumentation()
                                .getTargetContext()
                                .getApplicationContext());
        ContextUtils.initApplicationContextForTests(mAppContext);
        mPreferences = ChromeSharedPreferences.getInstance();

        mMockDirectory =
                new TestTabModelDirectory(
                        mAppContext, "TabPersistentStoreTest", Integer.toString(SELECTOR_INDEX));
        TabStateDirectory.setBaseStateDirectoryForTests(mMockDirectory.getBaseDirectory());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabModelSelector mockArchived = mock(TabModelSelector.class);
                    when(mockArchived.isTabStateInitialized()).thenReturn(true);
                    TabWindowManagerSingleton.getInstance()
                            .setArchivedTabModelSelector(mockArchived);
                    ApplicationStatus.registerStateListenerForActivity(
                            mActivityStateListener, mChromeActivity);
                });
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabWindowManagerSingleton.getInstance().setArchivedTabModelSelector(null);
                    ApplicationStatus.onStateChangeForTesting(
                            mChromeActivity, ActivityState.DESTROYED);
                    ApplicationStatus.unregisterActivityStateListener(mActivityStateListener);
                });
        if (mMockDirectory != null) {
            mMockDirectory.tearDown();
        }
    }

    private TabPersistentStoreImpl buildTabPersistentStore(
            final TabPersistencePolicy persistencePolicy,
            final TabModelSelector modelSelector,
            final TabCreatorManager creatorManager) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    return new TabPersistentStoreImpl(
                            TabOrchestratorType.TABBED,
                            persistencePolicy,
                            ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                            modelSelector,
                            creatorManager,
                            TabWindowManagerSingleton.getInstance(),
                            sSessionStateCryptor,
                            /* isAuthoritative= */ true,
                            /* recordLegacyTabCountMetrics= */ true);
                });
    }

    private static TabbedModeTabPersistencePolicy createTabPersistencePolicy(
            int selectorIndex, boolean mergeTabs, boolean tabMergingEnabled) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    return new TabbedModeTabPersistencePolicy(
                            ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                            selectorIndex,
                            mergeTabs,
                            tabMergingEnabled,
                            ObservableSuppliers.createNonNull(false));
                });
    }

    @Test
    @SmallTest
    @Feature("TabPersistentStore")
    public void testBasic() throws Exception {
        TabModelMetaDataInfo info = TestTabModelDirectory.TAB_MODEL_METADATA_V4;
        int numExpectedTabs = info.contents.length;

        mMockDirectory.writeTabModelFiles(info, true);

        // Set up the TabPersistentStore.
        MockTabModelSelector mockSelector =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            Profile profile = ProfileManager.getLastUsedRegularProfile();
                            return new MockTabModelSelector(
                                    profile, profile.getPrimaryOtrProfile(true), 0, 0, null);
                        });

        MockTabCreatorManager mockManager = new MockTabCreatorManager(mockSelector);
        MockTabCreator regularCreator = mockManager.getTabCreator(false);
        MockTabPersistentStoreObserver mockObserver = new MockTabPersistentStoreObserver();
        TabPersistencePolicy persistencePolicy = createTabPersistencePolicy(0, false, true);
        final TabPersistentStoreImpl store =
                buildTabPersistentStore(persistencePolicy, mockSelector, mockManager);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    store.addObserver(mockObserver);

                    // Should not prefetch with no prior active tab preference stored.
                    assertNull(store.getPrefetchTabStateActiveTabTaskForTesting());

                    // Make sure the metadata file loads properly and in order.
                    store.loadState(
                            /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);
                });

        mockObserver.initializedCallback.waitForCallback(0, 1);
        assertEquals(numExpectedTabs, mockObserver.mTabCountAtStartup);

        mockObserver.detailsReadCallback.waitForCallback(0, numExpectedTabs);
        assertEquals(numExpectedTabs, mockObserver.details.size());
        for (int i = 0; i < numExpectedTabs; i++) {
            TabRestoredDetails details = mockObserver.details.get(i);
            assertEquals(i, details.index);
            assertEquals(info.contents[i].tabId, details.id);
            assertUrlEqualsIgnoringHttpScheme(info.contents[i].url, details.url);
            assertEquals(details.id == info.selectedTabId, details.isStandardActiveIndex);
            assertEquals(false, details.isIncognitoActiveIndex);
        }

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecordTimes("Tabs.Startup.UniqueUrlCount.Regular", 1, 5)
                        .expectIntRecordTimes("Tabs.Startup.UniqueUrlCount.Regular", 2, 1)
                        .build();

        // Restore the TabStates.  The first Tab added should be the most recently selected tab.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    store.restoreTabs(true);
                });
        regularCreator.callback.waitForCallback(0, 1);
        assertEquals(info.selectedTabId, regularCreator.idOfFirstCreatedTab);

        // Confirm that all the TabStates were read from storage (i.e. non-null).
        mockObserver.stateLoadedCallback.waitForCallback(0, 1);
        for (int i = 0; i < info.contents.length; i++) {
            int tabId = info.contents[i].tabId;
            assertNotNull(regularCreator.created.get(tabId));
        }
        watcher.assertExpected();
    }

    @Test
    @SmallTest
    @Feature("TabPersistentStore")
    public void testFlatBufferMigration() throws Exception {
        Pair<TabPersistentStoreImpl, Tab[]> storeAndRestoredTabs = createStoreAndRestoreTabs();
        TabPersistentStoreImpl store = storeAndRestoredTabs.first;
        Tab[] tabs = storeAndRestoredTabs.second;
        waitForTabStateCleanup(tabs);

        // Some of the tabs should be a candidates for the FlatBuffer migration as they were
        // restored using legacy TabState. Some are already migrated.
        int alreadyMigrated = 3;
        assertEquals(tabs.length - alreadyMigrated, store.getTabsToMigrateForTesting().size());
        TabPersistentStoreImpl.onDeferredStartup();
        setAllTabStatesForTesting(tabs);

        CallbackHelper helper = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Saving 1 Tab will trigger 5 migrations.
                    store.addTabToSaveQueue(tabs[0]);
                    store.saveNextTab();
                    helper.notifyCalled();
                });
        helper.waitForCallback(0);

        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(store.getTabsToMigrateForTesting().size(), Matchers.is(0));
                    Criteria.checkThat(store.getMigrateTabTaskForTesting(), Matchers.nullValue());
                });
        // All tabs should have a FlatBuffer file now.
        int i = 0;
        for (Tab tab : tabs) {
            // The first 3 tabs are already migrated, but may have mismatched tab ids due to the
            // directory setup.
            if (i++ < alreadyMigrated) continue;

            File flatBufferFile =
                    TabStateFileManager.getTabStateFile(
                            mMockDirectory.getDataDirectory(),
                            /* tabId= */ tab.getId(),
                            /* encrypted= */ false,
                            /* isFlatbuffer= */ true);
            assertTrue("FlatBuffer file should exist " + flatBufferFile, flatBufferFile.exists());
        }
    }

    private void waitForTabStateCleanup(Tab[] tabs) {
        // Wait for legacy TabState files to be cleaned up. This cleanup path covers FlatBuffer
        // files as well so if we're not careful we'll have a race condition where a FlatBuffer file
        // is deleted after it's created and before it's verified.
        for (final Tab tab : tabs) {
            CriteriaHelper.pollInstrumentationThread(
                    () -> {
                        File legacyTabStateFile =
                                TabStateFileManager.getTabStateFile(
                                        mMockDirectory.getDataDirectory(),
                                        /* tabId= */ tab.getId(),
                                        /* encrypted= */ tab.isIncognito(),
                                        /* isFlatbuffer= */ false);
                        Criteria.checkThat(legacyTabStateFile.exists(), Matchers.is(false));
                    });
        }
    }

    private Pair<TabPersistentStoreImpl, Tab[]> createStoreAndRestoreTabs() throws Exception {
        TabModelMetaDataInfo info = TestTabModelDirectory.TAB_MODEL_METADATA_V4;
        int numExpectedTabs = info.contents.length;
        mMockDirectory.writeTabModelFiles(info, true);
        MockTabModelSelector mockSelector =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            Profile profile = ProfileManager.getLastUsedRegularProfile();
                            return new MockTabModelSelector(
                                    profile, profile.getPrimaryOtrProfile(true), 0, 0, null);
                        });
        MockTabCreatorManager mockManager = new MockTabCreatorManager(mockSelector);
        MockTabCreator regularCreator = mockManager.getTabCreator(false);
        MockTabPersistentStoreObserver mockObserver = new MockTabPersistentStoreObserver();
        TabPersistencePolicy persistencePolicy = createTabPersistencePolicy(0, false, true);
        final TabPersistentStoreImpl store =
                buildTabPersistentStore(persistencePolicy, mockSelector, mockManager);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    store.addObserver(mockObserver);
                    store.loadState(
                            /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);
                });
        mockObserver.initializedCallback.waitForCallback(0, 1);
        mockObserver.detailsReadCallback.waitForCallback(0, numExpectedTabs);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    store.restoreTabs(true);
                });
        regularCreator.callback.waitForCallback(0, 1);
        mockObserver.stateLoadedCallback.waitForCallback(0, 1);
        assertEquals(numExpectedTabs, mockSelector.getModel(false).getCount());
        Tab[] restoredTabs = new Tab[info.numRegularTabs];
        for (int i = 0; i < info.numRegularTabs; i++) {
            restoredTabs[i] = mockSelector.getModel(false).getTabAt(i);
        }
        return Pair.create(store, restoredTabs);
    }

    @Test
    @SmallTest
    @Feature("TabPersistentStore")
    @DisabledTest(message = "crbug.com/406258165")
    public void testSaveStateNoFlatBufferPrior() throws Exception {
        Pair<TabPersistentStoreImpl, Tab[]> storeAndRestoredTabs = createStoreAndRestoreTabs();
        TabPersistentStoreImpl store = storeAndRestoredTabs.first;
        Tab[] tabs = storeAndRestoredTabs.second;
        waitForTabStateCleanup(tabs);
        setAllTabStatesForTesting(tabs);
        // There should be no TabState files for tabs[0] to start with - legacy or FlatBuffer.
        File legacyFile = getLegacyTabStateFile(tabs[0]);
        File flatBufferFile = getFlatBufferTabStateFile(tabs[0]);
        assertFalse(
                "Legacy TabState File " + legacyFile + " should not exist", legacyFile.exists());
        assertFalse(
                "FlatBuffer TabState File " + flatBufferFile + " should not exist",
                flatBufferFile.exists());

        // Having tabs[0] in the save queue when saveState() is called should just save
        // the legacy TabState, but not migrate because the FlatBuffer file doesn't exist
        // prior to saveState() being called.
        CallbackHelper helper = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    store.getTabsToSaveForTesting().add(tabs[0]);
                    store.saveState();
                    helper.notifyCalled();
                });
        helper.waitForCallback(0);

        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    Criteria.checkThat(
                            legacyFile + " should not exist as it has been deprecated",
                            legacyFile.exists(),
                            Matchers.is(false));
                });
        assertTrue(
                "FlatBuffer TabState File "
                        + flatBufferFile
                        + " should exist, as it is now the default",
                flatBufferFile.exists());
    }

    @Test
    @SmallTest
    @Feature("TabPersistentStore")
    public void testSaveStateFlatBufferParityRootIdChange() throws Exception {
        Pair<TabPersistentStoreImpl, Tab[]> storeAndRestoredTabs = createStoreAndRestoreTabs();
        TabPersistentStoreImpl store = storeAndRestoredTabs.first;
        Tab[] tabs = storeAndRestoredTabs.second;
        waitForTabStateCleanup(tabs);
        setAllTabStatesForTesting(tabs);
        TabPersistentStoreImpl.onDeferredStartup();
        updateRootIdForTabStateSave(tabs[0].getId(), PREV_ROOT_ID);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    store.addTabToSaveQueue(tabs[0]);
                    store.saveNextTab();
                });
        waitForAllSavesAndMigrations(store);

        assertEquals(PREV_ROOT_ID, getRootIdFromFlatBufferTabStateFile(tabs[0]));

        // Next save of tabs[0] should result in a legacy and FlatBuffer files with NEW_ROOT_ID
        updateRootIdForTabStateSave(tabs[0].getId(), NEW_ROOT_ID);

        CallbackHelper helper = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabStateAttributesRegistry.getAttributesFor(
                                    tabs[0], TabPersistentStoreImpl.class)
                            .setStateForTesting(TabStateAttributes.DirtinessState.DIRTY);
                    store.getTabsToSaveForTesting().add(tabs[0]);
                    store.saveState();
                    helper.notifyCalled();
                });

        helper.waitForCallback(0);
        // There should be parity between legacy and FlatBuffer TabState files with respect
        // to the attribute change (in this case root id).
        assertEquals(NEW_ROOT_ID, getRootIdFromFlatBufferTabStateFile(tabs[0]));
    }

    @Test
    @SmallTest
    @Feature("TabPersistentStore")
    public void testInFlightMigration() throws Exception {
        Pair<TabPersistentStoreImpl, Tab[]> storeAndRestoredTabs = createStoreAndRestoreTabs();
        TabPersistentStoreImpl store = storeAndRestoredTabs.first;
        Tab[] tabs = storeAndRestoredTabs.second;
        waitForTabStateCleanup(tabs);
        setAllTabStatesForTesting(tabs);
        TabPersistentStoreImpl.onDeferredStartup();

        CallbackHelper helper = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    store.getTabsToMigrateForTesting().clear();
                    store.setMigrateTabTaskForTesting(store.new MigrateTabTask(tabs[0], 1));
                    assertNotNull(store.getMigrateTabTaskForTesting());
                    assertEquals(0, store.getTabsToMigrateForTesting().size());
                    store.saveState();
                    assertNull(store.getMigrateTabTaskForTesting());
                    assertEquals(1, store.getTabsToMigrateForTesting().size());
                    assertEquals(tabs[0], store.getTabsToMigrateForTesting().getFirst());
                    helper.notifyCalled();
                });
        helper.waitForCallback(0);
    }

    @Test
    @SmallTest
    @Feature("TabPersistentStore")
    public void testUpdateMigratedFiles() throws Exception {
        Pair<TabPersistentStoreImpl, Tab[]> storeAndRestoredTabs = createStoreAndRestoreTabs();
        TabPersistentStoreImpl store = storeAndRestoredTabs.first;
        Tab[] tabs = storeAndRestoredTabs.second;
        waitForTabStateCleanup(tabs);
        setAllTabStatesForTesting(tabs);
        TabPersistentStoreImpl.onDeferredStartup();
        updateRootIdForTabStateSave(tabs[0].getId(), PREV_ROOT_ID);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    store.addTabToSaveQueue(tabs[0]);
                    store.saveNextTab();
                });
        waitForAllSavesAndMigrations(store);

        File flatBufferFile = getFlatBufferTabStateFile(tabs[0]);
        assertTrue(
                "FlatBuffer TabState File " + flatBufferFile + " should exist",
                flatBufferFile.exists());
        assertEquals(PREV_ROOT_ID, getRootIdFromFlatBufferTabStateFile(tabs[0]));

        updateRootIdForTabStateSave(tabs[0].getId(), NEW_ROOT_ID);

        CallbackHelper helper = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    store.getTabsToMigrateForTesting().clear();
                    store.getTabsToMigrateForTesting().add(tabs[0]);
                    assertEquals(1, store.getTabsToMigrateForTesting().size());
                    assertEquals(tabs[0], store.getTabsToMigrateForTesting().getFirst());
                    store.setMigrateTabTaskForTesting(store.new MigrateTabTask(tabs[0], 1));
                    store.updateMigratedFiles();
                    assertEquals(0, store.getTabsToMigrateForTesting().size());
                    assertEquals(NEW_ROOT_ID, getRootIdFromFlatBufferTabStateFile(tabs[0]));
                    helper.notifyCalled();
                });
        helper.waitForCallback(0);
    }

    private static void updateRootIdForTabStateSave(int tabId, int rootId) {
        TabState tabState = new TabState();
        ByteBuffer buffer = ByteBuffer.allocateDirect(4);
        buffer.put(new byte[] {1, 2, 3, 4});
        tabState.contentsState = new WebContentsState(buffer, /* version= */ 1);
        tabState.rootId = rootId;
        TabStateExtractor.setTabStateForTesting(tabId, tabState);
    }

    private static void waitForAllSavesAndMigrations(TabPersistentStoreImpl store) {
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            store.isSavingAndMigratingIdleForTesting(), Matchers.is(true));
                });
    }

    private int getRootIdFromFlatBufferTabStateFile(Tab tab) {
        return TabStateFileManager.restoreTabState(
                        mMockDirectory.getDataDirectory(),
                        tab.getId(),
                        sSessionStateCryptor,
                        /* useFlatBuffer= */ true)
                .rootId;
    }

    private File getLegacyTabStateFile(Tab tab) {
        return TabStateFileManager.getTabStateFile(
                mMockDirectory.getDataDirectory(),
                /* tabId= */ tab.getId(),
                /* encrypted= */ false,
                /* isFlatbuffer= */ false);
    }

    private File getFlatBufferTabStateFile(Tab tab) {
        return TabStateFileManager.getTabStateFile(
                mMockDirectory.getDataDirectory(),
                /* tabId= */ tab.getId(),
                /* encrypted= */ false,
                /* isFlatbuffer= */ true);
    }

    /**
     * TabStateExtractor expects a Tab to be initialized in order to acquire a TabState. In the
     * absence of this, TabStateExtractor#from has an early return which can be set via
     * setTabStateForTesting. This method creates a placeholder TabState for each Tab to activate
     * this early return.
     *
     * @param tabs {@link Tab}s to setTabStateForTesting for
     */
    private static void setAllTabStatesForTesting(Tab[] tabs) throws TimeoutException {
        CallbackHelper helper = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    for (Tab tab : tabs) {
                        TabState tabState = new TabState();
                        ByteBuffer buffer = ByteBuffer.allocateDirect(4);
                        buffer.put(new byte[] {1, 2, 3, 4});
                        tabState.contentsState =
                                new WebContentsState(
                                        buffer, WebContentsState.CONTENTS_STATE_CURRENT_VERSION);
                        TabStateExtractor.setTabStateForTesting(tab.getId(), tabState);
                    }
                    helper.notifyCalled();
                });
        helper.waitForCallback(0);
    }

    @Test
    @SmallTest
    @Feature("TabPersistentStore")
    public void testRemoveMigration_crbug_340580707() throws Exception {
        Pair<TabPersistentStoreImpl, Tab[]> storeAndRestoredTabs = createStoreAndRestoreTabs();
        TabPersistentStoreImpl store = storeAndRestoredTabs.first;
        Tab[] tabs = storeAndRestoredTabs.second;
        CallbackHelper helper = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    store.setMigrateTabTaskForTesting(store.new MigrateTabTask(tabs[0], 1));
                    store.removeTabFromQueues(tabs[0]);
                    helper.notifyCalled();
                });
        helper.waitForCallback(0);
    }

    @Test
    @SmallTest
    @Feature("TabPersistentStore")
    public void testMaintenance() throws Exception {
        Looper.prepare();
        mMockDirectory.writeTabModelFiles(TestTabModelDirectory.GOOGLE_CA_GOOGLE_COM, true, 0);
        mMockDirectory.writeTabModelFiles(TestTabModelDirectory.TEXTAREA_DUCK_DUCK_GO, true, 1);

        // Set up the TabPersistentStore.
        MockTabModelSelector mockSelector =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            Profile profile = ProfileManager.getLastUsedRegularProfile();
                            return new MockTabModelSelector(
                                    profile, profile.getPrimaryOtrProfile(true), 0, 0, null);
                        });

        MockTabCreatorManager mockManager = new MockTabCreatorManager(mockSelector);
        TabPersistencePolicy persistencePolicy = createTabPersistencePolicy(0, false, true);
        final TabPersistentStoreImpl store =
                buildTabPersistentStore(persistencePolicy, mockSelector, mockManager);
        CallbackHelper helper = new CallbackHelper();
        // Tabs 1, 3, 4, 5 are in the Tab metadata files
        // Tab 2 is considered orphaned (a {@link PersistedTabData} entry will be added for it).
        // However, Tab 2 is not in the Tab model so the data is considered orphaned.
        // Incognito Tabs 6 and 7 are in the metadata file
        // TestTabModelDirectory.TEXTAREA_DUCK_DUCK_GO Test includes them to ensure these do not
        // impact maintenance. There are no PersistedTabData entries for incognito Tabs, but we need
        // to ensure that including incognito Tabs in a global collection of Tabs passed to the
        // maintenance function doesn't impact maintenance.
        MockTab[] tabs = new MockTab[6];
        for (int tabId = 1; tabId < tabs.length; tabId++) {
            tabs[tabId] =
                    createTabAndPersistedEntry(tabId, mockSelector.getModel(false).getProfile());
        }

        // Maintenance should remove the entry for Tab 2 which is orphaned.
        store.performPersistedTabDataMaintenance(
                new Runnable() {
                    @Override
                    public void run() {
                        helper.notifyCalled();
                    }
                });
        helper.waitForCallback(0);
        for (int i = 1; i < tabs.length; i++) {
            // Tab 2 is orphaned and shouldn't exist
            // All other persisted Tab entries should be intact.
            checkEntryExists(tabs[i], i != 2);
        }
    }

    private static MockTab createTabAndPersistedEntry(final int tabId, Profile profile)
            throws TimeoutException, ExecutionException {
        CallbackHelper helper = new CallbackHelper();
        MockTab tab =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            MockTab newTab = new MockTab(tabId, profile);
                            SettableNonNullObservableSupplier<Boolean> observableSupplier =
                                    ObservableSuppliers.createNonNull(true);
                            ShoppingPersistedTabData.from(newTab)
                                    .registerIsTabSaveEnabledSupplier(observableSupplier);
                            ShoppingPersistedTabData.from(newTab).save();
                            ShoppingPersistedTabData.from(newTab)
                                    .existsInStorage(
                                            (res) -> {
                                                assertTrue(res);
                                                helper.notifyCalled();
                                            });
                            return newTab;
                        });
        helper.waitForCallback(0);
        return tab;
    }

    private static void checkEntryExists(Tab tab, boolean expectedExists) throws TimeoutException {
        CallbackHelper helper = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ShoppingPersistedTabData.from(tab)
                            .existsInStorage(
                                    (res) -> {
                                        assertEquals(expectedExists, res);
                                        helper.notifyCalled();
                                    });
                });
        helper.waitForCallback(0);
    }

    @Test
    @SmallTest
    @Feature({"TabPersistentStore"})
    public void testInterruptedButStillRestoresAllTabs() throws Exception {
        TabModelMetaDataInfo info = TestTabModelDirectory.TAB_MODEL_METADATA_V4;
        int numExpectedTabs = info.contents.length;

        mMockDirectory.writeTabModelFiles(info, true);

        // Load up one TabPersistentStoreImpl, but don't load up the TabState files.  This prevents
        // the
        // Tabs from being added to the TabModel.
        MockTabModelSelector firstSelector =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            Profile profile = ProfileManager.getLastUsedRegularProfile();
                            return new MockTabModelSelector(
                                    profile, profile.getPrimaryOtrProfile(true), 0, 0, null);
                        });

        MockTabCreatorManager firstManager = new MockTabCreatorManager(firstSelector);
        MockTabPersistentStoreObserver firstObserver = new MockTabPersistentStoreObserver();
        TabPersistencePolicy firstPersistencePolicy = createTabPersistencePolicy(0, false, true);
        final TabPersistentStoreImpl firstStore =
                buildTabPersistentStore(firstPersistencePolicy, firstSelector, firstManager);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    firstStore.addObserver(firstObserver);
                    firstStore.loadState(
                            /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);
                });
        firstObserver.initializedCallback.waitForCallback(0, 1);
        assertEquals(numExpectedTabs, firstObserver.mTabCountAtStartup);
        firstObserver.detailsReadCallback.waitForCallback(0, numExpectedTabs);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    firstStore.saveState();
                });

        // Prepare a second TabPersistentStore.
        MockTabModelSelector secondSelector =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            Profile profile = ProfileManager.getLastUsedRegularProfile();
                            return new MockTabModelSelector(
                                    profile, profile.getPrimaryOtrProfile(true), 0, 0, null);
                        });

        MockTabCreatorManager secondManager = new MockTabCreatorManager(secondSelector);
        MockTabCreator secondCreator = secondManager.getTabCreator(false);
        MockTabPersistentStoreObserver secondObserver = new MockTabPersistentStoreObserver();
        TabPersistencePolicy secondPersistencePolicy = createTabPersistencePolicy(0, false, true);

        final TabPersistentStoreImpl secondStore =
                buildTabPersistentStore(secondPersistencePolicy, secondSelector, secondManager);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    secondStore.addObserver(secondObserver);

                    // The second TabPersistentStore reads the file written by the first
                    // TabPersistentStore.
                    // Make sure that all of the Tabs appear in the new one -- even though the new
                    // file was written before the first TabPersistentStore loaded any TabState
                    // files and added them to the TabModels.
                    secondStore.loadState(
                            /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);
                });
        secondObserver.initializedCallback.waitForCallback(0, 1);
        assertEquals(numExpectedTabs, secondObserver.mTabCountAtStartup);

        secondObserver.detailsReadCallback.waitForCallback(0, numExpectedTabs);
        assertEquals(numExpectedTabs, secondObserver.details.size());
        for (int i = 0; i < numExpectedTabs; i++) {
            TabRestoredDetails details = secondObserver.details.get(i);

            // Find the details for the current Tab ID.
            // TODO(dfalcantara): Revisit this bit when tab ordering is correctly preserved.
            TestTabModelDirectory.TabStateInfo currentInfo = null;
            for (int j = 0; j < numExpectedTabs && currentInfo == null; j++) {
                if (TestTabModelDirectory.TAB_MODEL_METADATA_V4.contents[j].tabId == details.id) {
                    currentInfo = TestTabModelDirectory.TAB_MODEL_METADATA_V4.contents[j];
                }
            }

            // TODO(dfalcantara): This won't be properly set until we have tab ordering preserved.
            // assertEquals(details.id ==
            // TestTabModelDirectory.TAB_MODEL_METADATA_V4_SELECTED_ID,
            //        details.isStandardActiveIndex);

            assertUrlEqualsIgnoringHttpScheme(currentInfo.url, details.url);
            assertEquals(false, details.isIncognitoActiveIndex);
        }

        // Restore all of the TabStates.  Confirm that all the TabStates were read (i.e. non-null).
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    secondStore.restoreTabs(true);
                });

        secondObserver.stateLoadedCallback.waitForCallback(0, 1);
        for (int i = 0; i < numExpectedTabs; i++) {
            int tabId = TestTabModelDirectory.TAB_MODEL_METADATA_V4.contents[i].tabId;
            assertNotNull(secondCreator.created.get(tabId));
        }
    }

    @Test
    @SmallTest
    @Feature({"TabPersistentStore"})
    public void testMissingTabStateButStillRestoresTab() throws Exception {
        TabModelMetaDataInfo info = TestTabModelDirectory.TAB_MODEL_METADATA_V5;
        int numExpectedTabs = info.contents.length;

        // Write out info for all but the third tab (arbitrarily chosen).
        mMockDirectory.writeTabModelFiles(info, false);
        for (int i = 0; i < info.contents.length; i++) {
            if (i != 2) mMockDirectory.writeTabStateFile(info.contents[i]);
        }

        // Initialize the classes.
        MockTabModelSelector mockSelector =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            Profile profile = ProfileManager.getLastUsedRegularProfile();
                            return new MockTabModelSelector(
                                    profile, profile.getPrimaryOtrProfile(true), 0, 0, null);
                        });

        MockTabCreatorManager mockManager = new MockTabCreatorManager(mockSelector);
        MockTabPersistentStoreObserver mockObserver = new MockTabPersistentStoreObserver();
        TabPersistencePolicy persistencePolicy = createTabPersistencePolicy(0, false, true);
        final TabPersistentStoreImpl store =
                buildTabPersistentStore(persistencePolicy, mockSelector, mockManager);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    store.addObserver(mockObserver);

                    // Make sure the metadata file loads properly and in order.
                    store.loadState(
                            /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);
                });
        mockObserver.initializedCallback.waitForCallback(0, 1);
        assertEquals(numExpectedTabs, mockObserver.mTabCountAtStartup);

        mockObserver.detailsReadCallback.waitForCallback(0, numExpectedTabs);
        assertEquals(numExpectedTabs, mockObserver.details.size());
        for (int i = 0; i < numExpectedTabs; i++) {
            TabRestoredDetails details = mockObserver.details.get(i);
            assertEquals(i, details.index);
            assertEquals(info.contents[i].tabId, details.id);
            assertUrlEqualsIgnoringHttpScheme(info.contents[i].url, details.url);
            assertEquals(details.id == info.selectedTabId, details.isStandardActiveIndex);
            assertEquals(false, details.isIncognitoActiveIndex);
        }

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Restore the TabStates, and confirm that the correct number of tabs is created
                    // even with one missing.
                    store.restoreTabs(true);
                });
        mockObserver.stateLoadedCallback.waitForCallback(0, 1);
        assertEquals(numExpectedTabs, mockSelector.getModel(false).getCount());
        assertEquals(0, mockSelector.getModel(true).getCount());
    }

    @Test
    @SmallTest
    @Feature({"TabPersistentStore"})
    public void testRestoresTabWithMissingTabStateWhileIgnoringIncognitoTab() throws Exception {
        TabModelMetaDataInfo info = TestTabModelDirectory.TAB_MODEL_METADATA_V5_WITH_INCOGNITO;
        int numExpectedTabs = info.contents.length;

        // Write out info for all but the third tab (arbitrarily chosen).
        mMockDirectory.writeTabModelFiles(info, false);
        for (int i = 0; i < info.contents.length; i++) {
            if (i != 2) mMockDirectory.writeTabStateFile(info.contents[i]);
        }

        // Initialize the classes.
        MockTabModelSelector mockSelector =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            Profile profile = ProfileManager.getLastUsedRegularProfile();
                            return new MockTabModelSelector(
                                    profile, profile.getPrimaryOtrProfile(true), 0, 0, null);
                        });
        MockTabCreatorManager mockManager = new MockTabCreatorManager(mockSelector);
        MockTabPersistentStoreObserver mockObserver = new MockTabPersistentStoreObserver();
        TabPersistencePolicy persistencePolicy = createTabPersistencePolicy(0, false, true);
        final TabPersistentStoreImpl store =
                buildTabPersistentStore(persistencePolicy, mockSelector, mockManager);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    store.addObserver(mockObserver);

                    // Load the TabModel metadata.
                    store.loadState(
                            /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);
                });
        mockObserver.initializedCallback.waitForCallback(0, 1);
        assertEquals(numExpectedTabs, mockObserver.mTabCountAtStartup);
        mockObserver.detailsReadCallback.waitForCallback(0, numExpectedTabs);
        assertEquals(numExpectedTabs, mockObserver.details.size());

        // TODO(dfalcantara): Expand MockTabModel* to support Incognito Tab decryption.

        // Restore the TabStates, and confirm that the correct number of tabs is created even with
        // one missing.  No Incognito tabs should be created because the TabState is missing.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    store.restoreTabs(true);
                });
        mockObserver.stateLoadedCallback.waitForCallback(0, 1);
        assertEquals(info.numRegularTabs, mockSelector.getModel(false).getCount());
        assertEquals(0, mockSelector.getModel(true).getCount());
    }

    @Test
    @SmallTest
    @Feature({"TabPersistentStore"})
    public void testSerializeDuringRestore() throws Exception {
        TabStateInfo regularTab =
                new TabStateInfo(false, false, 2, 2, "https://google.com", "Google", null);
        TabStateInfo regularTab2 =
                new TabStateInfo(false, false, 2, 3, "https://foo.com", "Foo", null);
        TabStateInfo incognitoTab =
                new TabStateInfo(true, false, 2, 17, "https://incognito.com", "Incognito", null);

        MockTabModelSelector mockSelector =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            Profile profile = ProfileManager.getLastUsedRegularProfile();
                            return new MockTabModelSelector(
                                    profile, profile.getPrimaryOtrProfile(true), 0, 0, null);
                        });
        MockTabCreatorManager mockManager = new MockTabCreatorManager(mockSelector);
        final MockTabPersistentStoreObserver mockObserver = new MockTabPersistentStoreObserver();
        TabPersistencePolicy persistencePolicy = createTabPersistencePolicy(0, false, true);
        final TabPersistentStoreImpl store =
                buildTabPersistentStore(persistencePolicy, mockSelector, mockManager);

        // Without loading state, simulate three tabs pending restore, then save state to write
        // out to disk.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    store.addObserver(mockObserver);

                    store.addTabToRestoreForTesting(
                            new TabRestoreDetails(
                                    regularTab.tabId, 0, TriState.FALSE, regularTab.url, false));
                    store.addTabToRestoreForTesting(
                            new TabRestoreDetails(
                                    incognitoTab.tabId, 0, TriState.TRUE, incognitoTab.url, false));
                    store.addTabToRestoreForTesting(
                            new TabRestoreDetails(
                                    regularTab2.tabId, 1, TriState.FALSE, regularTab2.url, false));

                    store.saveState();
                    store.destroy();
                });

        TabModelMetaDataInfo info =
                new TabModelMetaDataInfo(
                        5, 1, 1, new TabStateInfo[] {incognitoTab, regularTab, regularTab2}, null);

        // Create and restore a real tab model, validating proper state. Incognito cannot be
        // restored since there are no state files for individual tabs on disk (just a tab metadata
        // file).
        TestTabModelSelector testSelector = createAndRestoreRealTabModelImpls(info, false, false);
        MockTabPersistentStoreObserver otherMockObserver = testSelector.mTabPersistentStoreObserver;

        // Assert state on tab details restored from metadata file.
        assertEquals(
                "First restored tab should be regular.",
                TriState.FALSE,
                otherMockObserver.details.get(0).isIncognito);
        assertEquals(
                "Incorrect URL for first restored tab.",
                regularTab.url,
                otherMockObserver.details.get(0).url);

        assertEquals(
                "Second restored tab should be regular.",
                TriState.FALSE,
                otherMockObserver.details.get(1).isIncognito);
        assertEquals(
                "Incorrect URL for second restored tab.",
                regularTab2.url,
                otherMockObserver.details.get(1).url);
    }

    @Test
    @SmallTest
    @Feature({"TabPersistentStore"})
    public void testPrefetchActiveTab() throws Exception {
        final TabModelMetaDataInfo info =
                TestTabModelDirectory.TAB_MODEL_METADATA_V5_ALTERNATE_ORDER;
        mMockDirectory.writeTabModelFiles(info, true);

        // Set to pre-fetch
        mPreferences.writeInt(ChromePreferenceKeys.TABMODEL_ACTIVE_TAB_ID, info.selectedTabId);

        // Initialize the classes.
        MockTabModelSelector mockSelector =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            Profile profile = ProfileManager.getLastUsedRegularProfile();
                            return new MockTabModelSelector(
                                    profile, profile.getPrimaryOtrProfile(true), 0, 0, null);
                        });
        MockTabCreatorManager mockManager = new MockTabCreatorManager(mockSelector);
        MockTabPersistentStoreObserver mockObserver = new MockTabPersistentStoreObserver();
        TabPersistencePolicy persistencePolicy = createTabPersistencePolicy(0, false, true);
        final TabPersistentStoreImpl store =
                buildTabPersistentStore(persistencePolicy, mockSelector, mockManager);
        ThreadUtils.runOnUiThreadBlocking(() -> store.addObserver(mockObserver));

        AsyncTask<@Nullable TabState> prefetchTask =
                store.getPrefetchTabStateActiveTabTaskForTesting();
        assertNotNull(prefetchTask);
        CriteriaHelper.pollInstrumentationThread(
                () -> prefetchTask.getStatus() == AsyncTask.Status.FINISHED);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    store.loadState(
                            /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);
                    store.restoreTabs(true);
                });

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Confirm that the pre-fetched active tab state was used and cleared.
                    assertEquals(AsyncTask.Status.FINISHED, prefetchTask.getStatus());
                    assertFalse(prefetchTask.isCancelled());
                    assertNull(store.getPrefetchTabStateActiveTabTaskForTesting());

                    // Confirm that the correct active tab ID is updated when saving state.
                    mPreferences.writeInt(ChromePreferenceKeys.TABMODEL_ACTIVE_TAB_ID, -1);

                    store.saveState();
                });

        assertEquals(
                info.selectedTabId,
                mPreferences.readInt(ChromePreferenceKeys.TABMODEL_ACTIVE_TAB_ID, -1));
    }

    /**
     * Determines if {@link Tab} was restored from disk or not. Assumes the {@link Tab} was restored
     * from disk if there was not record of how it was created.
     */
    private static boolean restoredFromDisk(Tab tab) throws ExecutionException {
        return ThreadUtils.runOnUiThreadBlocking(
                new Callable<>() {
                    @Override
                    public Boolean call() {
                        if (tab.getUserDataHost().getUserData(MockTabAttributes.class) == null) {
                            return true;
                        }
                        return tab.getUserDataHost()
                                .getUserData(MockTabAttributes.class)
                                .restoredFromDisk;
                    }
                });
    }

    @Test
    @SmallTest
    @Feature({"TabPersistentStore", "MultiWindow"})
    public void testDuplicateTabIdsOnColdStart() throws Exception {
        final TabModelMetaDataInfo info =
                TestTabModelDirectory.TAB_MODEL_METADATA_V5_ALTERNATE_ORDER;

        // Write the same data to tab_state0 and tab_state1.
        mMockDirectory.writeTabModelFiles(info, true, 0);
        mMockDirectory.writeTabModelFiles(info, true, 1);

        // This method will check that the correct number of tabs are created.
        createAndRestoreRealTabModelImpls(info);
    }

    @Test
    @SmallTest
    @Feature({"TabPersistentStore"})
    public void testTabRestoreMethodEnumValues() {
        // These enums are recorded in the metrics and should not be changed.
        assertEquals(0, TabRestoreMethod.TAB_STATE);
        assertEquals(1, TabRestoreMethod.CRITICAL_PERSISTED_TAB_DATA);
        assertEquals(2, TabRestoreMethod.CREATE_NEW_TAB);
        assertEquals(3, TabRestoreMethod.FAILED_TO_RESTORE);
        assertEquals(4, TabRestoreMethod.SKIPPED_NTP);
        assertEquals(5, TabRestoreMethod.SKIPPED_EMPTY_URL);
        assertEquals(6, TabRestoreMethod.REPARENTING);
    }

    private TestTabModelSelector createAndRestoreRealTabModelImpls(TabModelMetaDataInfo info)
            throws Exception {
        return createAndRestoreRealTabModelImpls(info, true, true);
    }

    /**
     * @param info TabModelMetaDataInfo to check restore tab models against.
     * @param restoreIncognito Whether incognito tabs should be restored. In order for restore to
     *     succeed, there must be a readable tab state file on disk.
     * @param expectMatchingIds Whether restored tab id's are expected to match those in {@code
     *     info}. If there is no tab state file for a given entry in the metadata file,
     *     TabPersistentStore currently creates a new tab with the last known URL, in which case the
     *     new tab's id won't match the id in the metadata file.
     * @return A {@link TestTabModelSelector} with the restored tabs.
     */
    private TestTabModelSelector createAndRestoreRealTabModelImpls(
            TabModelMetaDataInfo info, boolean restoreIncognito, boolean expectMatchingIds)
            throws Exception {
        MismatchedIndicesHandler mismatchedIndicesHandler = mock(MismatchedIndicesHandler.class);
        TestTabModelSelector selector =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            // Clear any existing TestTabModelSelector (required when
                            // createAndRestoreRealTabModelImpls is called multiple times in one
                            // test).
                            ApplicationStatus.onStateChangeForTesting(
                                    mChromeActivity, ActivityState.DESTROYED);
                            ApplicationStatus.onStateChangeForTesting(
                                    mChromeActivity, ActivityState.CREATED);
                            ApplicationStatus.onStateChangeForTesting(
                                    mChromeActivity, ActivityState.STARTED);
                            var profileProvider =
                                    new ActivityProfileProvider(
                                            mChromeActivity.getLifecycleDispatcher(),
                                            /* profileToken= */ null);

                            int windowId = 0;
                            TabCreatorManager tabCreatorManager =
                                    new TabCreatorManager() {
                                        private TabCreator mTabCreator;
                                        private TabCreator mIncognitoTabCreator;

                                        @Override
                                        public TabCreator getTabCreator(boolean incognito) {
                                            TabModelSelector testSelector =
                                                    sTabWindowManager.getTabModelSelectorById(
                                                            windowId);
                                            if (incognito) {
                                                if (mIncognitoTabCreator == null) {
                                                    mIncognitoTabCreator =
                                                            new MockTabCreator(
                                                                    incognito, testSelector);
                                                }
                                                return mIncognitoTabCreator;
                                            }
                                            if (mTabCreator == null) {
                                                mTabCreator =
                                                        new MockTabCreator(incognito, testSelector);
                                            }
                                            return mTabCreator;
                                        }
                                    };
                            return (TestTabModelSelector)
                                    sTabWindowManager.requestSelector(
                                                    mChromeActivity,
                                                    mChromeActivity.getModalDialogManager(),
                                                    profileProvider,
                                                    tabCreatorManager,
                                                    null,
                                                    mismatchedIndicesHandler,
                                                    windowId,
                                                    SupportedProfileType.MIXED)
                                            .second;
                        });

        final TabPersistentStoreImpl store = selector.mTabPersistentStore;
        MockTabPersistentStoreObserver mockObserver = selector.mTabPersistentStoreObserver;

        // Load up the TabModel metadata.
        int numExpectedTabs = info.numRegularTabs + (restoreIncognito ? info.numIncognitoTabs : 0);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        store.loadState(
                                /* ignoreIncognitoFiles= */ !restoreIncognito,
                                /* ignoreRegularFiles= */ false));
        mockObserver.initializedCallback.waitForCallback(0, 1);
        assertEquals(numExpectedTabs, mockObserver.mTabCountAtStartup);
        mockObserver.detailsReadCallback.waitForCallback(0, numExpectedTabs);

        assertEquals(numExpectedTabs, mockObserver.details.size());

        // Restore the TabStates, check that things were restored correctly, in the right tab order.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    store.restoreTabs(true);
                });
        mockObserver.stateLoadedCallback.waitForCallback(0, 1);

        int numIncognitoExpected = restoreIncognito ? info.numIncognitoTabs : 0;
        assertEquals(
                "Incorrect number of regular tabs.",
                info.numRegularTabs,
                selector.getModel(false).getCount());
        assertEquals(
                "Incorrect number of incognito tabs.",
                numIncognitoExpected,
                selector.getModel(true).getCount());

        int tabInfoIndex = info.numIncognitoTabs;
        for (int i = 0; i < info.numRegularTabs; i++) {
            Tab tab = selector.getModel(false).getTabAt(i);

            if (expectMatchingIds) {
                if (restoredFromDisk(tab)) {
                    assertEquals(
                            "Incorrect regular tab at position " + i,
                            info.contents[tabInfoIndex].tabId,
                            tab.getId());
                } else {
                    String url =
                            ThreadUtils.runOnUiThreadBlocking(
                                    () -> {
                                        return tab.getUrl().getSpec();
                                    });
                    assertUrlEqualsIgnoringHttpScheme(info.contents[tabInfoIndex].url, url);
                }
            }
            tabInfoIndex++;
        }

        for (int i = 0; i < numIncognitoExpected; i++) {
            Tab tab = selector.getModel(true).getTabAt(i);
            if (expectMatchingIds) {
                if (restoredFromDisk(tab)) {
                    assertEquals(
                            "Incorrect incognito tab at position " + i,
                            info.contents[i].tabId,
                            tab.getId());
                } else {
                    String url =
                            ThreadUtils.runOnUiThreadBlocking(
                                    () -> {
                                        return tab.getUrl().getSpec();
                                    });
                    assertEquals("Unexpected URL on Tab", info.contents[tabInfoIndex].url, url);
                }
            }
        }

        return selector;
    }

    private static void drainTabStateStorageQueue(Profile profile, String windowTag)
            throws TimeoutException {
        CallbackHelper helper = new CallbackHelper();
        boolean enqueued =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            if (!TabStateStorageFlagHelper.isTabStorageEnabled()) return false;
                            TabStateStorageService service =
                                    TabStateStorageServiceFactory.getForProfile(profile);
                            if (service == null) return false;
                            service.countTabsForWindow(
                                    windowTag,
                                    /* isOffTheRecord= */ false,
                                    count -> helper.notifyCalled());
                            return true;
                        });
        if (enqueued) helper.waitForOnly();
    }

    @Test
    @SmallTest
    @Feature({"TabPersistentStore"})
    public void testHeadlessTabModelOrchestratorInitialization() throws Exception {
        Profile profile =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            Profile regularProfile = ProfileManager.getLastUsedRegularProfile();
                            HeadlessTabModelOrchestrator orchestrator =
                                    new HeadlessTabModelOrchestrator(0, regularProfile);
                            orchestrator.destroy();
                            return regularProfile;
                        });
        drainTabStateStorageQueue(profile, /* windowTag= */ "0");
    }

    @Test
    @SmallTest
    @Feature({"TabPersistentStore"})
    public void testFallbackTabCountMetric() throws Exception {
        TabModelMetaDataInfo info = TestTabModelDirectory.TAB_MODEL_METADATA_V5;

        // Write the metadata file tab_state0, but no individual tab states.
        mMockDirectory.writeTabModelFiles(info, /* writeTabStates= */ false);

        MockTabModelSelector mockSelector =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            Profile profile = ProfileManager.getLastUsedRegularProfile();
                            return new MockTabModelSelector(
                                    profile,
                                    profile.getPrimaryOtrProfile(/* createIfNeeded= */ true),
                                    /* tabCount= */ 0,
                                    /* incognitoTabCount= */ 0,
                                    /* delegate= */ null);
                        });
        MockTabCreatorManager mockManager = new MockTabCreatorManager(mockSelector);

        RecordingTabCreator recordingTabCreator = new RecordingTabCreator();
        recordingTabCreator.setDelegate(mockManager.getTabCreator(/* incognito= */ false));

        TabCreatorManager recordingTabCreatorManager =
                new TabCreatorManager() {
                    @Override
                    public TabCreator getTabCreator(boolean incognito) {
                        if (!incognito) {
                            return recordingTabCreator;
                        }
                        return mockManager.getTabCreator(incognito);
                    }
                };

        TabPersistencePolicy persistencePolicy =
                createTabPersistencePolicy(
                        /* selectorIndex= */ 0,
                        /* mergeTabs= */ false,
                        /* tabMergingEnabled= */ true);
        final TabPersistentStoreImpl store =
                buildTabPersistentStore(
                        persistencePolicy, mockSelector, recordingTabCreatorManager);

        TabPersistentStore shadowStore = mock(TabPersistentStore.class);
        when(shadowStore.getStoreType()).thenReturn(StoreType.TAB_STATE_STORE);

        AccumulatingTabCreator shadowTabCreator = new AccumulatingTabCreator();

        PersistentStoreMigrationManager migrationManager =
                mock(PersistentStoreMigrationManager.class);
        when(migrationManager.isShadowStoreCaughtUp()).thenReturn(true);

        ArgumentCaptor<TabPersistentStoreObserver> shadowObserverCaptor = captor();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    new ShadowTabStoreValidator(
                            mockSelector.getModel(false).getProfile(),
                            store,
                            shadowStore,
                            recordingTabCreator,
                            shadowTabCreator,
                            migrationManager,
                            /* windowTag= */ "0",
                            TabOrchestratorType.TABBED);
                });

        verify(shadowStore).addObserver(shadowObserverCaptor.capture());
        TabPersistentStoreObserver shadowObserver = shadowObserverCaptor.getValue();

        MockTabPersistentStoreObserver observer = new MockTabPersistentStoreObserver();
        ThreadUtils.runOnUiThreadBlocking(() -> store.addObserver(observer));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    store.loadState(
                            /* ignoreIncognitoFiles= */ true, /* ignoreRegularFiles= */ false);
                });
        observer.initializedCallback.waitForCallback(
                /* currentCallCount= */ 0, /* numberOfCallsToWaitFor= */ 1);
        assertEquals(7, observer.mTabCountAtStartup);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    store.restoreTabs(/* setActiveTab= */ true);
                });
        observer.stateLoadedCallback.waitForCallback(
                /* currentCallCount= */ 0, /* numberOfCallsToWaitFor= */ 1);

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Tabs.TabStateStore.RegularFallbackTabCount", 7)
                        .build();

        ThreadUtils.runOnUiThreadBlocking(shadowObserver::onStateLoaded);
        watcher.assertExpected();
    }

    /**
     * Getting the http and https schemes to match is now quite difficult as the default is https
     * and updating pickled or flatbuffer files is non-trivial. As such some of the FBS files list
     * https schemes when the tab list metadata files lists http.
     */
    private static void assertUrlEqualsIgnoringHttpScheme(String expected, String actual) {
        String httpPrefix = "http://";
        String httpsPrefix = "https://";
        if (expected.startsWith(httpPrefix)) {
            expected = expected.substring(httpPrefix.length());
        } else if (expected.startsWith(httpsPrefix)) {
            expected = expected.substring(httpsPrefix.length());
        }
        if (actual.startsWith(httpPrefix)) {
            actual = actual.substring(httpPrefix.length());
        } else if (actual.startsWith(httpsPrefix)) {
            actual = actual.substring(httpsPrefix.length());
        }
        assertEquals(expected, actual);
    }
}
