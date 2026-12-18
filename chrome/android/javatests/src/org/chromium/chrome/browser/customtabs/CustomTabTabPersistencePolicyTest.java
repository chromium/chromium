// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import static androidx.test.espresso.matcher.ViewMatchers.assertThat;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.os.Bundle;
import android.util.SparseBooleanArray;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.test.annotation.UiThreadTest;
import androidx.test.filters.MediumTest;
import androidx.test.filters.SmallTest;
import androidx.test.platform.app.InstrumentationRegistry;

import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mockito;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ApplicationStatus.ActivityStateListener;
import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.StreamUtil;
import org.chromium.base.ThreadUtils;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.SequencedTaskRunner;
import org.chromium.base.task.TaskTraits;
import org.chromium.base.test.util.AdvancedMockContext;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.Feature;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.app.tabmodel.AsyncTabParamsManagerSingleton;
import org.chromium.chrome.browser.app.tabmodel.CustomTabsTabModelOrchestrator;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.flags.CustomTabProfileType;
import org.chromium.chrome.browser.init.ActivityProfileProvider;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileTokenProvider;
import org.chromium.chrome.browser.profiles.TestProfile;
import org.chromium.chrome.browser.profiles.TestProfileProvider;
import org.chromium.chrome.browser.profiles.proto.ProfileTokenProtos.ProfileToken;
import org.chromium.chrome.browser.session_crypto.SessionStateCryptor;
import org.chromium.chrome.browser.tab.MockTab;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorImpl;
import org.chromium.chrome.browser.tabmodel.TabPersistenceFileInfo;
import org.chromium.chrome.browser.tabmodel.TabPersistenceFileInfo.TabStateFileInfo;
import org.chromium.chrome.browser.tabmodel.TabPersistencePolicy;
import org.chromium.chrome.browser.tabmodel.TabPersistentStoreImpl;
import org.chromium.chrome.browser.tabmodel.TestTabModelDirectory;
import org.chromium.chrome.browser.tabpersistence.TabMetadataFileManager;
import org.chromium.chrome.browser.tabpersistence.TabMetadataFileManager.TabModelSelectorMetadata;
import org.chromium.chrome.browser.tabpersistence.TabStateDirectory;
import org.chromium.chrome.browser.tabpersistence.TabStateFileManager;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModel;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModel.MockTabModelDelegate;
import org.chromium.url.GURL;

import java.io.File;
import java.io.FileOutputStream;
import java.util.HashSet;
import java.util.Set;
import java.util.concurrent.atomic.AtomicReference;

/** Tests for the Custom Tab persistence logic. */
@RunWith(ChromeJUnit4ClassRunner.class)
public class CustomTabTabPersistencePolicyTest {
    private final TestProfile mProfile = TestProfile.createRegular();
    private final TestProfile mIncognitoProfile = TestProfile.createIncognito(mProfile);
    private final TestProfileProvider mProfileProvider =
            new TestProfileProvider(mProfile, mIncognitoProfile);
    private final SequencedTaskRunner mSequencedTaskRunner =
            PostTask.createSequencedTaskRunner(TaskTraits.USER_VISIBLE);

    private TestTabModelDirectory mMockDirectory;
    private AdvancedMockContext mAppContext;

    @Before
    public void setUp() throws Exception {

        // CustomTabsConnection needs a true context, not the mock context set below.
        ThreadUtils.runOnUiThreadBlocking(() -> CustomTabsConnection.getInstance());

        mAppContext =
                new AdvancedMockContext(
                        InstrumentationRegistry.getInstrumentation()
                                .getTargetContext()
                                .getApplicationContext());
        ContextUtils.initApplicationContextForTests(mAppContext);

        mMockDirectory =
                new TestTabModelDirectory(
                        mAppContext,
                        "CustomTabTabPersistencePolicyTest",
                        TabStateDirectory.CUSTOM_TABS_DIRECTORY);
        TabStateDirectory.setBaseStateDirectoryForTests(mMockDirectory.getBaseDirectory());
    }

    @After
    public void tearDown() {
        if (mMockDirectory != null) {
            mMockDirectory.tearDown();
        }

        for (Activity activity : ApplicationStatus.getRunningActivities()) {
            ThreadUtils.runOnUiThreadBlocking(
                    () ->
                            ApplicationStatus.onStateChangeForTesting(
                                    activity, ActivityState.DESTROYED));
        }
        CustomTabTabPersistencePolicy.resetSavedActivityIdsForTesting();
    }

    /** Test to ensure that an existing metadata files are deleted if no restore is requested. */
    @Test
    @Feature("TabPersistentStore")
    @MediumTest
    public void testExistingMetadataFileDeletedIfNoRestore() throws Exception {
        File baseStateDirectory = TabStateDirectory.getOrCreateBaseStateDirectory();
        assertNotNull(baseStateDirectory);

        CustomTabTabPersistencePolicy policy =
                new CustomTabTabPersistencePolicy(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, 7, false);
        File stateDirectory = policy.getOrCreateStateDirectory();
        assertNotNull(stateDirectory);

        String stateFileName = policy.getMetadataFileName();
        File existingStateFile = new File(stateDirectory, stateFileName);
        assertTrue(existingStateFile.createNewFile());

        assertTrue(existingStateFile.exists());
        policy.performInitialization(mSequencedTaskRunner);
        policy.waitForInitializationToFinish();
        assertFalse(existingStateFile.exists());
    }

    /** Test the logic that gets all the live tab and task IDs. */
    @Test
    @Feature("TabPersistentStore")
    @SmallTest
    @UiThreadTest
    public void testGettingTabAndTaskIds() {
        Set<Integer> tabIds = new HashSet<>();
        Set<Integer> taskIds = new HashSet<>();
        CustomTabTabPersistencePolicy.getAllLiveTabAndTaskIds(tabIds, taskIds);
        assertThat(tabIds, Matchers.emptyIterable());
        assertThat(taskIds, Matchers.emptyIterable());

        tabIds.clear();
        taskIds.clear();

        CustomTabActivity cct1 = buildTestCustomTabActivity(1, new int[] {4, 8, 9}, null);
        ApplicationStatus.onStateChangeForTesting(cct1, ActivityState.CREATED);

        CustomTabActivity cct2 = buildTestCustomTabActivity(5, new int[] {458}, new int[] {9878});
        ApplicationStatus.onStateChangeForTesting(cct2, ActivityState.CREATED);

        // Add a tabbed mode activity to ensure that its IDs are not included in the
        // returned CCT ID sets.
        final TabModelSelectorImpl tabbedSelector =
                buildTestTabModelSelector(new int[] {12121212}, new int[] {1515151515});
        ChromeTabbedActivity tabbedActivity =
                new ChromeTabbedActivity() {
                    @Override
                    public int getTaskId() {
                        return 888;
                    }

                    @Override
                    public TabModelSelector getTabModelSelector() {
                        return tabbedSelector;
                    }
                };
        ApplicationStatus.onStateChangeForTesting(tabbedActivity, ActivityState.CREATED);

        CustomTabTabPersistencePolicy.getAllLiveTabAndTaskIds(tabIds, taskIds);
        assertThat(tabIds, Matchers.containsInAnyOrder(4, 8, 9, 458, 9878));
        assertThat(taskIds, Matchers.containsInAnyOrder(1, 5));

        tabIds.clear();
        Set<String> activityIds = new HashSet<>();
        CustomTabTabPersistencePolicy.getAllLiveTabAndActivityIds(tabIds, activityIds);
        assertThat(tabIds, Matchers.containsInAnyOrder(4, 8, 9, 458, 9878));
        assertThat(
                activityIds,
                Matchers.containsInAnyOrder(
                        "1",
                        "5",
                        cct1.getCustomTabTabPersistencePolicy().getActivityId(),
                        cct2.getCustomTabTabPersistencePolicy().getActivityId()));

        // Simulate cct1 being saved and destroyed in the background under memory pressure;
        // its saved activity ID should still be reported as live until recreated.
        Bundle savedState = new Bundle();
        cct1.getCustomTabTabPersistencePolicy().saveToBundle(savedState);
        String savedCct1ActivityId = cct1.getCustomTabTabPersistencePolicy().getActivityId();
        ApplicationStatus.onStateChangeForTesting(cct1, ActivityState.DESTROYED);

        tabIds.clear();
        activityIds.clear();
        CustomTabTabPersistencePolicy.getAllLiveTabAndActivityIds(tabIds, activityIds);
        assertThat(
                activityIds,
                Matchers.containsInAnyOrder(
                        "5",
                        savedCct1ActivityId,
                        cct2.getCustomTabTabPersistencePolicy().getActivityId()));

        // Recreating cct1 from savedState clears it from sSavedActivityIds.
        new CustomTabTabPersistencePolicy(
                ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                cct1,
                savedState,
                /* intentDataProvider= */ null);
        tabIds.clear();
        activityIds.clear();
        CustomTabTabPersistencePolicy.getAllLiveTabAndActivityIds(tabIds, activityIds);
        assertThat(
                activityIds,
                Matchers.containsInAnyOrder(
                        "5", cct2.getCustomTabTabPersistencePolicy().getActivityId()));
    }

    /** Test the full cleanup task path that determines what files are eligible for deletion. */
    @Test
    @Feature("TabPersistentStore")
    @MediumTest
    public void testCleanupTask() throws Throwable {
        File baseStateDirectory = TabStateDirectory.getOrCreateBaseStateDirectory();
        assertNotNull(baseStateDirectory);

        CustomTabTabPersistencePolicy policy =
                new CustomTabTabPersistencePolicy(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, 2, false);
        File stateDirectory = policy.getOrCreateStateDirectory();
        assertNotNull(stateDirectory);

        final AtomicReference<TabPersistenceFileInfo> tabDataToDelete = new AtomicReference<>();
        final CallbackHelper callbackSignal = new CallbackHelper();
        Callback<TabPersistenceFileInfo> tabDataToDeleteCallback =
                (TabPersistenceFileInfo tabData) -> {
                    tabDataToDelete.set(tabData);
                    callbackSignal.notifyCalled();
                };

        // Test when no files have been created.
        policy.cleanupUnusedFiles(tabDataToDeleteCallback);
        callbackSignal.waitForCallback(0);
        assertThat(tabDataToDelete.get().getMetadataFiles(), Matchers.emptyIterable());

        // Create an unreferenced tab state file and ensure it is marked for deletion.
        File tab999File =
                TabStateFileManager.getTabStateFile(
                        stateDirectory, 999, false, /* isFlatbuffer= */ false);
        assertTrue(tab999File.createNewFile());
        policy.cleanupUnusedFiles(tabDataToDeleteCallback);
        callbackSignal.waitForCallback(1);
        assertThat(
                tabDataToDelete.get().getTabStateFileInfos().get(0).tabId, Matchers.equalTo(999));
        assertThat(
                tabDataToDelete.get().getTabStateFileInfos().get(0).isEncrypted,
                Matchers.equalTo(false));

        // Reference the tab state file and ensure it is no longer marked for deletion.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    CustomTabActivity cct1 = buildTestCustomTabActivity(1, new int[] {999}, null);
                    ApplicationStatus.onStateChangeForTesting(cct1, ActivityState.CREATED);
                });
        policy.cleanupUnusedFiles(tabDataToDeleteCallback);
        callbackSignal.waitForCallback(2);
        assertThat(tabDataToDelete.get().getMetadataFiles(), Matchers.emptyIterable());

        // Create a tab model and associated tabs. Ensure it is not marked for deletion as it is
        // new enough.
        TabModelSelectorMetadata data =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            TabModelSelectorImpl selectorImpl =
                                    buildTestTabModelSelector(new int[] {111, 222, 333}, null);
                            return TabPersistentStoreImpl.extractTabMetadataFromSelector(
                                    selectorImpl,
                                    /* tabsBeingRestored= */ null,
                                    /* normalTabsRestored= */ null,
                                    /* incognitoTabsRestored= */ null,
                                    /* isRecreating= */ false);
                        });
        FileOutputStream fos = null;
        File metadataFile =
                new File(stateDirectory, TabMetadataFileManager.getMetadataFileName("3"));
        try {
            TabMetadataFileManager.saveListToFile(metadataFile, data);
        } finally {
            StreamUtil.closeQuietly(fos);
        }
        File tab111File =
                TabStateFileManager.getTabStateFile(
                        stateDirectory, 111, false, /* isFlatbuffer= */ false);
        assertTrue(tab111File.createNewFile());
        File tab222File =
                TabStateFileManager.getTabStateFile(
                        stateDirectory, 222, false, /* isFlatbuffer= */ false);
        assertTrue(tab222File.createNewFile());
        File tab333File =
                TabStateFileManager.getTabStateFile(
                        stateDirectory, 333, false, /* isFlatbuffer= */ false);
        assertTrue(tab333File.createNewFile());
        policy.cleanupUnusedFiles(tabDataToDeleteCallback);
        callbackSignal.waitForCallback(3);
        assertThat(tabDataToDelete.get().getMetadataFiles(), Matchers.emptyIterable());

        // Set the age of the metadata file to be past the expiration threshold and ensure it along
        // with the associated tab files are marked for deletion.
        assertTrue(metadataFile.setLastModified(1234));
        policy.cleanupUnusedFiles(tabDataToDeleteCallback);
        callbackSignal.waitForCallback(4);
        assertThat(
                tabDataToDelete.get().getTabStateFileInfos(),
                Matchers.containsInAnyOrder(
                        new TabStateFileInfo(111, false),
                        new TabStateFileInfo(222, false),
                        new TabStateFileInfo(333, false)));
        assertThat(
                tabDataToDelete.get().getMetadataFiles(),
                Matchers.containsInAnyOrder(metadataFile.getName()));
        assertTrue(metadataFile.delete());
        assertTrue(tab111File.delete());
        assertTrue(tab222File.delete());
        assertTrue(tab333File.delete());

        // Ensure the canonical per-app metadata file (tab_state_app) and its referenced tab state
        // files are never marked for deletion even when expired.
        TabModelSelectorMetadata appData =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            TabModelSelectorImpl selectorImpl =
                                    buildTestTabModelSelector(new int[] {444}, null);
                            return TabPersistentStoreImpl.extractTabMetadataFromSelector(
                                    selectorImpl,
                                    /* tabsBeingRestored= */ null,
                                    /* normalTabsRestored= */ null,
                                    /* incognitoTabsRestored= */ null,
                                    /* isRecreating= */ false);
                        });
        File appMetadataFile =
                new File(stateDirectory, CustomTabTabPersistencePolicy.APP_METADATA_FILE_NAME);
        assertTrue(TabMetadataFileManager.saveListToFile(appMetadataFile, appData));
        assertTrue(appMetadataFile.setLastModified(1234));
        File tab444File =
                TabStateFileManager.getTabStateFile(
                        stateDirectory, 444, false, /* isFlatbuffer= */ false);
        assertTrue(tab444File.createNewFile());

        policy.cleanupUnusedFiles(tabDataToDeleteCallback);
        callbackSignal.waitForCallback(5);
        assertThat(tabDataToDelete.get().getMetadataFiles(), Matchers.emptyIterable());
        assertThat(tabDataToDelete.get().getTabStateFileInfos(), Matchers.emptyIterable());
    }

    /** Ensure that the metadata file's last modified timestamp is updated on initialization. */
    @Test
    @Feature("TabPersistentStore")
    @MediumTest
    public void testMetadataTimestampRefreshed() throws Exception {
        File baseStateDirectory = TabStateDirectory.getOrCreateBaseStateDirectory();
        assertNotNull(baseStateDirectory);

        CustomTabTabPersistencePolicy policy =
                new CustomTabTabPersistencePolicy(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, 2, true);
        File stateDirectory = policy.getOrCreateStateDirectory();
        assertNotNull(stateDirectory);

        File metadataFile = new File(stateDirectory, policy.getMetadataFileName());
        assertTrue(metadataFile.createNewFile());

        long previousTimestamp =
                System.currentTimeMillis() - CustomTabFileUtils.STATE_EXPIRY_THRESHOLD;
        assertTrue(metadataFile.setLastModified(previousTimestamp));

        policy.performInitialization(mSequencedTaskRunner);
        policy.waitForInitializationToFinish();

        assertTrue(metadataFile.lastModified() > previousTimestamp);
    }

    /** Ensure per-activity UUID metadata filename is preserved across Bundle save/restore. */
    @Test
    @Feature("TabPersistentStore")
    @SmallTest
    @UiThreadTest
    public void testActivityUuidSavedAndRestoredFromBundle() {
        CustomTabActivity cct1 = buildTestCustomTabActivity(7, new int[] {10}, null);
        CustomTabTabPersistencePolicy policy1 =
                new CustomTabTabPersistencePolicy(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        cct1,
                        null,
                        /* intentDataProvider= */ null);

        CustomTabActivity cct2 = buildTestCustomTabActivity(7, new int[] {20}, null);
        CustomTabTabPersistencePolicy policy2 =
                new CustomTabTabPersistencePolicy(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        cct2,
                        null,
                        /* intentDataProvider= */ null);

        // Two CustomTabActivities sharing the same taskId (7) must get distinct metadata files.
        assertTrue(
                policy1.getMetadataFileName()
                        .startsWith(TabMetadataFileManager.SAVED_METADATA_FILE_PREFIX + "7_"));
        assertNotEquals(policy1.getMetadataFileName(), policy2.getMetadataFileName());

        Bundle savedInstanceState = new Bundle();
        policy1.saveToBundle(savedInstanceState);

        CustomTabTabPersistencePolicy restoredPolicy1 =
                new CustomTabTabPersistencePolicy(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        cct1,
                        savedInstanceState,
                        /* intentDataProvider= */ null);
        assertEquals(policy1.getMetadataFileName(), restoredPolicy1.getMetadataFileName());
    }

    /**
     * Ensure Tabbed CCT uses custom_tabs_app/app_<pkg>/acct_<sha256_16(accountId)> and renames
     * tab_state_active_<taskId>_<uuid> to tab_state_retired_<taskId>_<uuid>_<timestamp> on finish.
     */
    @Test
    @Feature("TabPersistentStore")
    @MediumTest
    public void testTabbedCctDirectoryAndRetireMetadataFile() throws Exception {
        CustomTabActivity cct =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> buildTestCustomTabActivity(99, new int[] {10}, null));
        BrowserServicesIntentDataProvider intentDataProvider =
                Mockito.mock(BrowserServicesIntentDataProvider.class);
        Mockito.when(intentDataProvider.isTabbedCctEnabled()).thenReturn(true);
        Mockito.when(intentDataProvider.getClientPackageNameIdentitySharing())
                .thenReturn("com.google.android.googlequicksearchbox");
        Mockito.when(intentDataProvider.getTabbedCctAccountId()).thenReturn("user_account_123");

        CustomTabTabPersistencePolicy policy =
                new CustomTabTabPersistencePolicy(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, cct, null, intentDataProvider);
        policy.setTaskRunner(mSequencedTaskRunner);

        File stateDir = policy.getOrCreateStateDirectory();
        String hashedAccountId = TabStateDirectory.hashAccountId("user_account_123");
        assertEquals(16, hashedAccountId.length());
        String expectedAccountDir = "acct_" + hashedAccountId;
        assertEquals(expectedAccountDir, stateDir.getName());
        assertEquals(
                "app_com.google.android.googlequicksearchbox", stateDir.getParentFile().getName());
        assertEquals(
                TabStateDirectory.CUSTOM_TABS_APP_DIRECTORY,
                stateDir.getParentFile().getParentFile().getName());

        File activeFile = new File(stateDir, policy.getMetadataFileName());
        assertTrue(
                activeFile
                        .getName()
                        .startsWith(
                                CustomTabTabPersistencePolicy.ACTIVE_METADATA_FILE_PREFIX + "99_"));
        assertTrue(activeFile.createNewFile());

        String expectedRetiredPrefix =
                CustomTabTabPersistencePolicy.RETIRED_METADATA_FILE_PREFIX
                        + policy.getActivityId()
                                .substring(
                                        CustomTabTabPersistencePolicy.ACTIVE_METADATA_TAG_PREFIX
                                                .length())
                        + "_";
        policy.retireMetadataStateFileAsync();

        final CallbackHelper helper = new CallbackHelper();
        mSequencedTaskRunner.execute(helper::notifyCalled);
        helper.waitForCallback(0);

        assertFalse(activeFile.exists());
        File[] files = stateDir.listFiles();
        assertNotNull(files);
        assertEquals(1, files.length);
        assertTrue(files[0].getName().startsWith(expectedRetiredPrefix));
        files[0].delete();

        // When account ID is omitted (null), the directory falls back to "acct_default".
        Mockito.when(intentDataProvider.getTabbedCctAccountId()).thenReturn(null);
        CustomTabTabPersistencePolicy defaultAcctPolicy =
                new CustomTabTabPersistencePolicy(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, cct, null, intentDataProvider);
        File defaultStateDir = defaultAcctPolicy.getOrCreateStateDirectory();
        assertEquals("acct_default", defaultStateDir.getName());
        assertEquals(
                "app_com.google.android.googlequicksearchbox",
                defaultStateDir.getParentFile().getName());
    }

    /**
     * Ensure that if an activity is recreated after an app update with a Bundle from the old
     * version (missing KEY_CUSTOM_TAB_ACTIVITY_ID) and a legacy taskId-based metadata file on disk,
     * performInitialization migrates the legacy file to the new UUID metadata filename.
     */
    @Test
    @Feature("TabPersistentStore")
    @MediumTest
    public void testLegacyTaskIdMetadataFileMigratedOnUpgradeRestore() throws Exception {
        CustomTabActivity cct =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> buildTestCustomTabActivity(42, new int[] {10}, null));
        Bundle legacySavedInstanceState = new Bundle();
        CustomTabTabPersistencePolicy policy =
                new CustomTabTabPersistencePolicy(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        cct,
                        legacySavedInstanceState,
                        /* intentDataProvider= */ null);

        File stateDirectory = policy.getOrCreateStateDirectory();
        File legacyMetadataFile =
                new File(stateDirectory, TabMetadataFileManager.getMetadataFileName("42"));
        assertTrue(legacyMetadataFile.createNewFile());

        File newMetadataFile = new File(stateDirectory, policy.getMetadataFileName());
        assertFalse(newMetadataFile.exists());

        policy.performInitialization(mSequencedTaskRunner);
        policy.waitForInitializationToFinish();

        assertFalse(legacyMetadataFile.exists());
        assertTrue(newMetadataFile.exists());
        newMetadataFile.delete();
    }

    private CustomTabActivity buildTestCustomTabActivity(
            final int taskId, int[] normalTabIds, int[] incognitoTabIds) {
        final TabModelSelectorImpl selectorImpl =
                buildTestTabModelSelector(normalTabIds, incognitoTabIds);
        return new CustomTabActivity() {
            @Override
            public int getTaskId() {
                return taskId;
            }

            @Override
            public TabModelSelectorImpl getTabModelSelector() {
                return selectorImpl;
            }

            @Override
            public ProfileToken getProfileToken() {
                return ProfileTokenProvider.DEFAULT_PROFILE_TOKEN;
            }
        };
    }

    private static TabPersistencePolicy buildTestPersistencePolicy() {
        return new TabPersistencePolicy() {
            @Override
            public void setTabContentManager(TabContentManager cache) {}

            @Override
            public void setMergeInProgress(boolean isStarted) {}

            @Override
            public boolean shouldMergeOnStartup() {
                return false;
            }

            @Override
            public boolean isMergeInProgress() {
                return false;
            }

            @Override
            public @Nullable String getMetadataFileNameToBeMerged() {
                return null;
            }

            @Override
            public @NonNull String getMetadataFileName() {
                return TabMetadataFileManager.getMetadataFileName("cct_testing0");
            }

            @Override
            public File getOrCreateStateDirectory() {
                return new File(TabStateDirectory.getOrCreateBaseStateDirectory(), "cct_tests_zor");
            }

            @Override
            public void notifyStateLoaded(int tabCountAtStartup) {}

            @Override
            public void destroy() {}

            @Override
            public void cleanupUnusedFiles(Callback<TabPersistenceFileInfo> filesToDelete) {}

            @Override
            public void cancelCleanupInProgress() {}

            @Override
            public void getAllTabIds(Callback<SparseBooleanArray> tabIdsCallback) {}
        };
    }

    private TabModelSelectorImpl buildTestTabModelSelector(
            int[] normalTabIds, int[] incognitoTabIds) {
        MockTabModelDelegate tabModelDelegate =
                (int id, boolean incognito) -> {
                    Profile profile = incognito ? mIncognitoProfile : mProfile;
                    return new MockTab(id, profile) {
                        @Override
                        public GURL getUrl() {
                            return new GURL("https://www.google.com");
                        }
                    };
                };
        final MockTabModel normalTabModel = new MockTabModel(mProfile, tabModelDelegate);
        if (normalTabIds != null) {
            for (int tabId : normalTabIds) normalTabModel.addTab(tabId);
        }
        final MockTabModel incognitoTabModel =
                new MockTabModel(mIncognitoProfile, tabModelDelegate);
        if (incognitoTabIds != null) {
            for (int tabId : incognitoTabIds) incognitoTabModel.addTab(tabId);
        }

        CustomTabActivity customTabActivity =
                new CustomTabActivity() {
                    // This is intended to pretend we've started the activity, so we can attach a
                    // base context to the activity.
                    @Override
                    @SuppressWarnings("MissingSuperCall")
                    public void onStart() {
                        attachBaseContext(mAppContext);
                    }
                };
        ApplicationStatus.onStateChangeForTesting(customTabActivity, ActivityState.CREATED);
        ActivityStateListener stateListener =
                (activity, state) -> {
                    if (state == ActivityState.STARTED) {
                        customTabActivity.onStart();
                    }
                };
        ApplicationStatus.registerStateListenerForActivity(stateListener, customTabActivity);
        ApplicationStatus.onStateChangeForTesting(customTabActivity, ActivityState.STARTED);

        ActivityProfileProvider profileProviderSupplier =
                new ActivityProfileProvider(
                        customTabActivity.getLifecycleDispatcher(), /* profileToken= */ null);
        profileProviderSupplier.set(mProfileProvider);

        try {
            CustomTabsTabModelOrchestrator orchestrator = new CustomTabsTabModelOrchestrator();
            orchestrator.createTabModels(
                    customTabActivity,
                    profileProviderSupplier,
                    customTabActivity,
                    buildTestPersistencePolicy(),
                    ActivityType.CUSTOM_TAB,
                    CustomTabProfileType.REGULAR,
                    AsyncTabParamsManagerSingleton.getInstance(),
                    new SessionStateCryptor());
            TabModelSelectorImpl selector =
                    (TabModelSelectorImpl) orchestrator.getTabModelSelector();
            selector.initializeForTesting(normalTabModel, incognitoTabModel);
            return selector;
        } finally {
            profileProviderSupplier.onDestroy();
            ApplicationStatus.onStateChangeForTesting(customTabActivity, ActivityState.DESTROYED);
            ApplicationStatus.unregisterActivityStateListener(stateListener);
        }
    }
}
