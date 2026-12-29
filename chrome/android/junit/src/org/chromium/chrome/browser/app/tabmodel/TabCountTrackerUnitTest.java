// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.tabmodel;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertThrows;

import android.content.Context;
import android.content.SharedPreferences;

import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.ProfileTokenProvider;
import org.chromium.chrome.browser.profiles.proto.ProfileTokenProtos.ProfileToken;
import org.chromium.chrome.browser.tabmodel.TabOrchestratorType;

/** Unit tests for {@link TabCountTracker}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
public class TabCountTrackerUnitTest {
    private static final String WINDOW_TAG_1 = "window_1";
    private static final String WINDOW_TAG_2 = "window_2";
    private static final String FILE_NAME = "tab_count_tracker";
    private static final String SECONDARY_PROFILE_DIR = "Profile 1";
    private static final String SECONDARY_FILE_NAME = FILE_NAME + "_" + SECONDARY_PROFILE_DIR;
    private static final ProfileToken SECONDARY_PROFILE_TOKEN =
            ProfileToken.newBuilder().setRelativePath(SECONDARY_PROFILE_DIR).build();
    private static final String VERSION_KEY = "version";
    private static final String TABBED_REGULAR_KEY_1 = "Tabbed_" + WINDOW_TAG_1 + "_regular";
    private static final String TABBED_INCOGNITO_KEY_1 = "Tabbed_" + WINDOW_TAG_1 + "_incognito";
    private static final String TABBED_REGULAR_KEY_2 = "Tabbed_" + WINDOW_TAG_2 + "_regular";

    private TabCountTracker mTracker1;
    private TabCountTracker mTracker2;

    @Before
    public void setUp() {
        TabCountTracker.clearGlobalState(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN);
        TabCountTracker.clearGlobalState(SECONDARY_PROFILE_TOKEN);
        mTracker1 =
                new TabCountTracker(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        WINDOW_TAG_1,
                        TabOrchestratorType.TABBED);
        mTracker2 =
                new TabCountTracker(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        WINDOW_TAG_2,
                        TabOrchestratorType.TABBED);
    }

    @After
    public void tearDown() {
        TabCountTracker.clearGlobalState(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN);
        TabCountTracker.clearGlobalState(SECONDARY_PROFILE_TOKEN);
    }

    @Test
    public void testUpdateAndGetCount() {
        mTracker1.updateTabCount(/* incognito= */ false, 5);
        mTracker1.updateTabCount(/* incognito= */ true, 3);

        assertEquals(5, mTracker1.getRestoredTabCount(false));
        assertEquals(3, mTracker1.getRestoredTabCount(true));
    }

    @Test
    public void testDefaultCountIsZero() {
        assertEquals(0, mTracker1.getRestoredTabCount(false));
        assertEquals(0, mTracker1.getRestoredTabCount(true));
    }

    @Test
    public void testWindowIsolation() {
        mTracker1.updateTabCount(false, 10);
        mTracker2.updateTabCount(false, 20);

        assertEquals(10, mTracker1.getRestoredTabCount(false));
        assertEquals(20, mTracker2.getRestoredTabCount(false));
    }

    @Test
    public void testOrchestratorTypeIsolation() {
        TabCountTracker tabbedTracker =
                new TabCountTracker(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        WINDOW_TAG_1,
                        TabOrchestratorType.TABBED);
        TabCountTracker customTracker =
                new TabCountTracker(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        WINDOW_TAG_1,
                        TabOrchestratorType.CUSTOM);
        TabCountTracker archivedTracker =
                new TabCountTracker(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        WINDOW_TAG_1,
                        TabOrchestratorType.ARCHIVED);
        TabCountTracker headlessTracker =
                new TabCountTracker(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        WINDOW_TAG_1,
                        TabOrchestratorType.HEADLESS);

        tabbedTracker.updateTabCount(/* incognito= */ false, 5);
        tabbedTracker.updateTabCount(/* incognito= */ true, 2);

        customTracker.updateTabCount(/* incognito= */ false, 3);
        customTracker.updateTabCount(/* incognito= */ true, 1);

        archivedTracker.updateTabCount(/* incognito= */ false, 7);
        archivedTracker.updateTabCount(/* incognito= */ true, 0);

        headlessTracker.updateTabCount(/* incognito= */ false, 9);
        headlessTracker.updateTabCount(/* incognito= */ true, 4);

        assertEquals(5, tabbedTracker.getRestoredTabCount(false));
        assertEquals(2, tabbedTracker.getRestoredTabCount(true));

        assertEquals(3, customTracker.getRestoredTabCount(false));
        assertEquals(1, customTracker.getRestoredTabCount(true));

        assertEquals(7, archivedTracker.getRestoredTabCount(false));
        assertEquals(0, archivedTracker.getRestoredTabCount(true));

        assertEquals(9, headlessTracker.getRestoredTabCount(false));
        assertEquals(4, headlessTracker.getRestoredTabCount(true));

        // Clearing individual models on one orchestrator does not affect the others.
        tabbedTracker.clearTabCount(false);
        assertEquals(0, tabbedTracker.getRestoredTabCount(false));
        assertEquals(2, tabbedTracker.getRestoredTabCount(true));

        assertEquals(3, customTracker.getRestoredTabCount(false));
        assertEquals(1, customTracker.getRestoredTabCount(true));
        assertEquals(7, archivedTracker.getRestoredTabCount(false));
        assertEquals(0, archivedTracker.getRestoredTabCount(true));
        assertEquals(9, headlessTracker.getRestoredTabCount(false));
        assertEquals(4, headlessTracker.getRestoredTabCount(true));

        tabbedTracker.clearTabCount(true);
        assertEquals(0, tabbedTracker.getRestoredTabCount(false));
        assertEquals(0, tabbedTracker.getRestoredTabCount(true));

        assertEquals(3, customTracker.getRestoredTabCount(false));
        assertEquals(1, customTracker.getRestoredTabCount(true));
        assertEquals(7, archivedTracker.getRestoredTabCount(false));
        assertEquals(0, archivedTracker.getRestoredTabCount(true));
        assertEquals(9, headlessTracker.getRestoredTabCount(false));
        assertEquals(4, headlessTracker.getRestoredTabCount(true));
    }

    @Test
    public void testClearTabCount() {
        mTracker1.updateTabCount(false, 5);
        mTracker1.updateTabCount(true, 5);

        mTracker1.clearTabCount(false);

        assertEquals(0, mTracker1.getRestoredTabCount(false));
        assertEquals(5, mTracker1.getRestoredTabCount(true));
    }

    @Test
    public void testClearCurrentWindow() {
        mTracker1.updateTabCount(false, 5);
        mTracker1.updateTabCount(true, 5);
        TabCountTracker headlessTracker1 =
                new TabCountTracker(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        WINDOW_TAG_1,
                        TabOrchestratorType.HEADLESS);
        headlessTracker1.updateTabCount(false, 8);
        headlessTracker1.updateTabCount(true, 4);

        mTracker2.updateTabCount(false, 10);
        mTracker2.updateTabCount(true, 6);

        mTracker1.clearCurrentWindow();

        assertEquals(0, mTracker1.getRestoredTabCount(false));
        assertEquals(0, mTracker1.getRestoredTabCount(true));
        assertEquals(0, headlessTracker1.getRestoredTabCount(false));
        assertEquals(0, headlessTracker1.getRestoredTabCount(true));

        assertEquals(10, mTracker2.getRestoredTabCount(false));
        assertEquals(6, mTracker2.getRestoredTabCount(true));
    }

    @Test
    public void testCleanupWindow_Static() {
        mTracker1.updateTabCount(false, 8);
        mTracker2.updateTabCount(false, 12);
        TabCountTracker headlessTracker1 =
                new TabCountTracker(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        WINDOW_TAG_1,
                        TabOrchestratorType.HEADLESS);
        headlessTracker1.updateTabCount(false, 4);
        headlessTracker1.updateTabCount(true, 2);

        TabCountTracker.cleanupWindow(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);

        assertEquals(0, mTracker1.getRestoredTabCount(false));
        assertEquals(0, headlessTracker1.getRestoredTabCount(false));
        assertEquals(0, headlessTracker1.getRestoredTabCount(true));
        assertEquals(12, mTracker2.getRestoredTabCount(false));
    }

    @Test
    public void testClearGlobalState() {
        mTracker1.updateTabCount(false, 1);
        mTracker2.updateTabCount(false, 2);

        TabCountTracker.clearGlobalState(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN);

        assertEquals(0, mTracker1.getRestoredTabCount(false));
        assertEquals(0, mTracker2.getRestoredTabCount(false));
    }

    @Test
    public void testVersionMismatch_MissingVersionKey_ClearsCountsAndStampsVersion() {
        getSharedPreferences()
                .edit()
                .clear()
                .putInt(TABBED_REGULAR_KEY_1, 4)
                .putInt(TABBED_INCOGNITO_KEY_1, 2)
                .apply();

        TabCountTracker tracker =
                new TabCountTracker(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        WINDOW_TAG_1,
                        TabOrchestratorType.TABBED);
        assertEquals(0, getSharedPreferences().getInt(VERSION_KEY, 0));
        assertEquals(4, getSharedPreferences().getInt(TABBED_REGULAR_KEY_1, 0));

        assertEquals(0, tracker.getRestoredTabCount(false));
        assertEquals(0, tracker.getRestoredTabCount(true));
        assertEquals(
                PersistentStoreMigrationManagerImpl.MANAGER_VERSION,
                getSharedPreferences().getInt(VERSION_KEY, 0));
    }

    @Test
    public void testVersionMismatch_StaleVersion_ClearsCountsAndStampsVersion() {
        getSharedPreferences()
                .edit()
                .clear()
                .putInt(VERSION_KEY, PersistentStoreMigrationManagerImpl.MANAGER_VERSION - 1)
                .putInt(TABBED_REGULAR_KEY_1, 5)
                .putInt(TABBED_REGULAR_KEY_2, 3)
                .apply();

        TabCountTracker tracker1 =
                new TabCountTracker(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        WINDOW_TAG_1,
                        TabOrchestratorType.TABBED);
        TabCountTracker tracker2 =
                new TabCountTracker(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        WINDOW_TAG_2,
                        TabOrchestratorType.TABBED);

        assertEquals(0, tracker1.getRestoredTabCount(false));
        assertEquals(0, tracker2.getRestoredTabCount(false));
        assertEquals(
                PersistentStoreMigrationManagerImpl.MANAGER_VERSION,
                getSharedPreferences().getInt(VERSION_KEY, 0));
    }

    @Test
    public void testVersionMismatch_UpdateTabCount_ClearsStaleCountsAndStampsVersion() {
        getSharedPreferences()
                .edit()
                .clear()
                .putInt(VERSION_KEY, PersistentStoreMigrationManagerImpl.MANAGER_VERSION - 1)
                .putInt(TABBED_REGULAR_KEY_1, 5)
                .putInt(TABBED_REGULAR_KEY_2, 3)
                .apply();

        TabCountTracker tracker1 =
                new TabCountTracker(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        WINDOW_TAG_1,
                        TabOrchestratorType.TABBED);
        TabCountTracker tracker2 =
                new TabCountTracker(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        WINDOW_TAG_2,
                        TabOrchestratorType.TABBED);
        assertEquals(
                PersistentStoreMigrationManagerImpl.MANAGER_VERSION - 1,
                getSharedPreferences().getInt(VERSION_KEY, 0));

        tracker1.updateTabCount(false, 2);

        assertEquals(2, tracker1.getRestoredTabCount(false));
        assertEquals(0, tracker2.getRestoredTabCount(false));
        assertEquals(
                PersistentStoreMigrationManagerImpl.MANAGER_VERSION,
                getSharedPreferences().getInt(VERSION_KEY, 0));
    }

    @Test
    public void testVersionMatch_PreservesCountsAcrossConstruction() {
        mTracker1.updateTabCount(false, 4);
        mTracker1.updateTabCount(true, 1);
        mTracker2.updateTabCount(false, 7);

        TabCountTracker.cleanupWindow(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);
        assertEquals(
                PersistentStoreMigrationManagerImpl.MANAGER_VERSION,
                getSharedPreferences().getInt(VERSION_KEY, 0));

        TabCountTracker reloadedTracker1 =
                new TabCountTracker(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        WINDOW_TAG_1,
                        TabOrchestratorType.TABBED);
        TabCountTracker reloadedTracker2 =
                new TabCountTracker(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        WINDOW_TAG_2,
                        TabOrchestratorType.TABBED);
        assertEquals(0, reloadedTracker1.getRestoredTabCount(false));
        assertEquals(7, reloadedTracker2.getRestoredTabCount(false));

        TabCountTracker.clearGlobalState(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN);
        reloadedTracker2.updateTabCount(false, 9);
        assertEquals(
                9,
                new TabCountTracker(
                                ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                                WINDOW_TAG_2,
                                TabOrchestratorType.TABBED)
                        .getRestoredTabCount(false));
    }

    @Test
    public void testMultiProfile_CountsAndCleanupIsolated() {
        TabCountTracker secondaryTracker =
                new TabCountTracker(
                        SECONDARY_PROFILE_TOKEN, WINDOW_TAG_1, TabOrchestratorType.TABBED);

        mTracker1.updateTabCount(/* incognito= */ false, 5);
        secondaryTracker.updateTabCount(/* incognito= */ false, 11);

        assertEquals(5, mTracker1.getRestoredTabCount(/* incognito= */ false));
        assertEquals(11, secondaryTracker.getRestoredTabCount(/* incognito= */ false));
        assertEquals(5, getSharedPreferencesForFile(FILE_NAME).getInt(TABBED_REGULAR_KEY_1, 0));
        assertEquals(
                11,
                getSharedPreferencesForFile(SECONDARY_FILE_NAME).getInt(TABBED_REGULAR_KEY_1, 0));

        TabCountTracker.cleanupWindow(SECONDARY_PROFILE_TOKEN, WINDOW_TAG_1);
        assertEquals(5, mTracker1.getRestoredTabCount(/* incognito= */ false));
        assertEquals(0, secondaryTracker.getRestoredTabCount(/* incognito= */ false));

        secondaryTracker.updateTabCount(/* incognito= */ false, 13);
        TabCountTracker.clearGlobalState(SECONDARY_PROFILE_TOKEN);
        assertEquals(5, mTracker1.getRestoredTabCount(/* incognito= */ false));
        assertEquals(0, secondaryTracker.getRestoredTabCount(/* incognito= */ false));
    }

    @Test
    public void testMultiProfile_VersionMismatchIsolatedToProfile() {
        mTracker1.updateTabCount(/* incognito= */ false, 6);
        TabCountTracker secondaryTracker =
                new TabCountTracker(
                        SECONDARY_PROFILE_TOKEN, WINDOW_TAG_1, TabOrchestratorType.TABBED);
        secondaryTracker.updateTabCount(/* incognito= */ false, 9);

        // Downgrade only the secondary profile's side store version.
        getSharedPreferencesForFile(SECONDARY_FILE_NAME)
                .edit()
                .putInt(VERSION_KEY, PersistentStoreMigrationManagerImpl.MANAGER_VERSION - 1)
                .apply();

        assertEquals(0, secondaryTracker.getRestoredTabCount(/* incognito= */ false));
        assertEquals(6, mTracker1.getRestoredTabCount(/* incognito= */ false));
        assertEquals(
                PersistentStoreMigrationManagerImpl.MANAGER_VERSION,
                getSharedPreferencesForFile(SECONDARY_FILE_NAME).getInt(VERSION_KEY, 0));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testMultiProfileDisabled_FallsBackToLegacySideStore() {
        TabCountTracker secondaryTracker =
                new TabCountTracker(
                        SECONDARY_PROFILE_TOKEN, WINDOW_TAG_1, TabOrchestratorType.TABBED);
        secondaryTracker.updateTabCount(/* incognito= */ false, 8);

        assertEquals(8, mTracker1.getRestoredTabCount(/* incognito= */ false));
        assertEquals(8, getSharedPreferencesForFile(FILE_NAME).getInt(TABBED_REGULAR_KEY_1, 0));
        assertFalse(
                getSharedPreferencesForFile(SECONDARY_FILE_NAME).contains(TABBED_REGULAR_KEY_1));
    }

    @Test
    public void testRejectsInvalidProfileTokens() {
        ProfileToken otrToken =
                ProfileToken.newBuilder()
                        .setRelativePath(SECONDARY_PROFILE_DIR)
                        .setOtrProfileId("Incognito::1")
                        .build();

        assertThrows(
                IllegalArgumentException.class,
                () -> new TabCountTracker(otrToken, WINDOW_TAG_1, TabOrchestratorType.TABBED));
        assertThrows(
                IllegalArgumentException.class,
                () -> TabCountTracker.cleanupWindow(otrToken, WINDOW_TAG_1));
        assertThrows(
                IllegalArgumentException.class, () -> TabCountTracker.clearGlobalState(otrToken));
    }

    private static SharedPreferences getSharedPreferences() {
        return getSharedPreferencesForFile(FILE_NAME);
    }

    private static SharedPreferences getSharedPreferencesForFile(String fileName) {
        return ContextUtils.getApplicationContext()
                .getSharedPreferences(fileName, Context.MODE_PRIVATE);
    }
}
