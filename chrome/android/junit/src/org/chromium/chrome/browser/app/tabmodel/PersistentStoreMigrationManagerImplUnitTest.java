// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.tabmodel;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import static org.chromium.chrome.browser.app.tabmodel.PersistentStoreMigrationManagerImpl.MANAGER_VERSION;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.TAB_PERSISTENCE_CURRENT_AUTHORITATIVE_STORE;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.TAB_PERSISTENCE_SHADOW_WRITTEN_STORE;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.TAB_PERSISTENCE_STORE_MANAGER_VERSION;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.profiles.ProfileTokenProvider;
import org.chromium.chrome.browser.tab.TabStateStorageFlagHelper;
import org.chromium.chrome.browser.tabmodel.PersistentStoreMigrationManager.StoreType;

/** Unit tests for {@link PersistentStoreMigrationManagerImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.TAB_STORAGE_SQLITE_PROTOTYPE)
public class PersistentStoreMigrationManagerImplUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    private static final String WINDOW_TAG_1 = "window_1";
    private static final String WINDOW_TAG_2 = "window_2";

    private static final String CURRENT_AUTHORITATIVE_STORE_KEY_1 =
            TAB_PERSISTENCE_CURRENT_AUTHORITATIVE_STORE.createKey(WINDOW_TAG_1);
    private static final String SHADOW_WRITTEN_STORE_KEY_1 =
            TAB_PERSISTENCE_SHADOW_WRITTEN_STORE.createKey(WINDOW_TAG_1);
    private static final String CURRENT_AUTHORITATIVE_STORE_KEY_2 =
            TAB_PERSISTENCE_CURRENT_AUTHORITATIVE_STORE.createKey(WINDOW_TAG_2);
    private static final String SHADOW_WRITTEN_STORE_KEY_2 =
            TAB_PERSISTENCE_SHADOW_WRITTEN_STORE.createKey(WINDOW_TAG_2);

    private PersistentStoreMigrationManagerImpl mManager;

    @Before
    public void setUp() {
        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_ONLY_SHADOW);
    }

    @After
    public void tearDown() {
        ChromeSharedPreferences.getInstance()
                .removeKeysWithPrefix(TAB_PERSISTENCE_CURRENT_AUTHORITATIVE_STORE);
        ChromeSharedPreferences.getInstance()
                .removeKeysWithPrefix(TAB_PERSISTENCE_SHADOW_WRITTEN_STORE);
        ChromeSharedPreferences.getInstance().removeKey(TAB_PERSISTENCE_STORE_MANAGER_VERSION);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.TAB_STORAGE_SQLITE_PROTOTYPE)
    public void testSteadyState_Legacy() {
        assertEquals(StoreType.LEGACY, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.INVALID, mManager.getShadowStoreType());
        assertFalse(mManager.isShadowStoreCaughtUp());
    }

    @Test
    public void testShadowState_LegacyToTabStateStore() {
        ChromeSharedPreferences.getInstance()
                .writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.LEGACY);
        assertEquals(StoreType.LEGACY, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getShadowStoreType());
        assertFalse(mManager.isShadowStoreCaughtUp());

        mManager.onShadowStoreCreated(StoreType.TAB_STATE_STORE);
        mManager.onShadowStoreCaughtUp();

        assertTrue(mManager.isShadowStoreCaughtUp());
    }

    @Test
    public void testReadyState_LegacyToTabStateStore() {
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_AUTHORITATIVE_READ_SOURCE);

        ChromeSharedPreferences.getInstance()
                .writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.LEGACY);
        assertEquals(StoreType.LEGACY, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getShadowStoreType());
        assertFalse(mManager.isShadowStoreCaughtUp());

        mManager.onShadowStoreCreated(StoreType.TAB_STATE_STORE);
        mManager.onShadowStoreCaughtUp();

        // On restart we will switch the authoritative store.
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getAuthoritativeStoreType());
        assertTrue(mManager.isShadowStoreCaughtUp());
    }

    @Test
    public void testSwitchedState_LegacyToTabStateStore() {
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_AUTHORITATIVE_READ_SOURCE);

        ChromeSharedPreferences.getInstance()
                .writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.LEGACY);
        assertEquals(StoreType.LEGACY, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getShadowStoreType());
        assertFalse(mManager.isShadowStoreCaughtUp());

        mManager.onShadowStoreCreated(StoreType.TAB_STATE_STORE);
        mManager.onShadowStoreCaughtUp();

        // Create a new manager instance to simulate restart.
        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.LEGACY, mManager.getShadowStoreType());
    }

    @Test
    public void testSteadyState_TabStateStore() {
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_AUTHORITATIVE_READ_SOURCE);
        ChromeSharedPreferences.getInstance()
                .writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.TAB_STATE_STORE);

        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.LEGACY, mManager.getShadowStoreType());
    }

    @Test
    public void testShadowState_TabStateStoreToLegacy() {
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_AUTHORITATIVE_READ_SOURCE);
        ChromeSharedPreferences.getInstance()
                .writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.TAB_STATE_STORE);

        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.LEGACY, mManager.getShadowStoreType());

        mManager.onShadowStoreCreated(StoreType.LEGACY);
        assertFalse(mManager.isShadowStoreCaughtUp());

        mManager.onShadowStoreCaughtUp();
        assertTrue(mManager.isShadowStoreCaughtUp());

        // Won't rollback until TabStateStore authoritative reads are disabled.
        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.LEGACY, mManager.getShadowStoreType());
    }

    @Test
    public void testReadyAndSwitchedState_TabStateStoreToLegacy() {
        // Setup TabStateStore as authoritative with Legacy shadow caught up
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_AUTHORITATIVE_READ_SOURCE);
        ChromeSharedPreferences.getInstance()
                .writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.TAB_STATE_STORE);
        ChromeSharedPreferences.getInstance()
                .writeIntSync(SHADOW_WRITTEN_STORE_KEY_1, StoreType.LEGACY);

        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);
        mManager.onShadowStoreCreated(StoreType.LEGACY);
        mManager.onShadowStoreCaughtUp();

        // Restart with authoritative read source DISABLED (revert to Legacy)
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_ONLY_SHADOW);
        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);

        assertEquals(StoreType.LEGACY, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getShadowStoreType());
    }

    @Test
    public void testMigration_Rollback() {
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_AUTHORITATIVE_READ_SOURCE);
        ChromeSharedPreferences.getInstance()
                .writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.TAB_STATE_STORE);
        ChromeSharedPreferences.getInstance()
                .writeIntSync(SHADOW_WRITTEN_STORE_KEY_1, StoreType.LEGACY);

        // Rollback to Legacy.
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_ONLY_SHADOW);
        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);

        assertEquals(StoreType.LEGACY, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getShadowStoreType());

        // Rollback to TabStateStore.
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_AUTHORITATIVE_READ_SOURCE);
        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);

        assertEquals(StoreType.TAB_STATE_STORE, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.LEGACY, mManager.getShadowStoreType());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.TAB_STORAGE_SQLITE_PROTOTYPE)
    public void testMigration_ShadowStoreRazedWhenFeatureDisabled() {
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_AUTHORITATIVE_READ_SOURCE);
        ChromeSharedPreferences.getInstance()
                .writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.TAB_STATE_STORE);
        ChromeSharedPreferences.getInstance()
                .writeIntSync(SHADOW_WRITTEN_STORE_KEY_1, StoreType.LEGACY);

        // Rollback to Legacy with no shadow.
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_ONLY_SHADOW);
        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);

        assertEquals(StoreType.LEGACY, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.INVALID, mManager.getShadowStoreType());

        // Shadow store caught up status should be reset.
        assertEquals(
                StoreType.UNKNOWN,
                ChromeSharedPreferences.getInstance()
                        .readInt(SHADOW_WRITTEN_STORE_KEY_1, StoreType.INVALID));
    }

    @Test
    public void testOnShadowStoreRazed() {
        mManager.onShadowStoreCreated(StoreType.TAB_STATE_STORE);
        mManager.onShadowStoreCaughtUp();
        assertEquals(
                StoreType.TAB_STATE_STORE,
                ChromeSharedPreferences.getInstance()
                        .readInt(SHADOW_WRITTEN_STORE_KEY_1, StoreType.INVALID));

        mManager.onShadowStoreRazed();

        assertEquals(
                StoreType.UNKNOWN,
                ChromeSharedPreferences.getInstance()
                        .readInt(SHADOW_WRITTEN_STORE_KEY_1, StoreType.INVALID));
        assertFalse(mManager.isShadowStoreCaughtUp());
    }

    @Test
    public void testOnAllStoresRazed() {
        ChromeSharedPreferences.getInstance()
                .writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_2, StoreType.TAB_STATE_STORE);
        ChromeSharedPreferences.getInstance()
                .writeIntSync(SHADOW_WRITTEN_STORE_KEY_2, StoreType.LEGACY);

        mManager.onShadowStoreCreated(StoreType.TAB_STATE_STORE);
        mManager.onShadowStoreCaughtUp();

        assertEquals(
                StoreType.TAB_STATE_STORE,
                ChromeSharedPreferences.getInstance()
                        .readInt(SHADOW_WRITTEN_STORE_KEY_1, StoreType.INVALID));
        assertEquals(
                StoreType.LEGACY,
                ChromeSharedPreferences.getInstance()
                        .readInt(SHADOW_WRITTEN_STORE_KEY_2, StoreType.INVALID));
        assertEquals(
                StoreType.TAB_STATE_STORE,
                ChromeSharedPreferences.getInstance()
                        .readInt(CURRENT_AUTHORITATIVE_STORE_KEY_2, StoreType.INVALID));

        mManager.onAllStoresRazed();

        assertEquals(
                StoreType.UNKNOWN,
                ChromeSharedPreferences.getInstance()
                        .readInt(SHADOW_WRITTEN_STORE_KEY_1, StoreType.INVALID));
        assertEquals(
                StoreType.UNKNOWN,
                ChromeSharedPreferences.getInstance()
                        .readInt(SHADOW_WRITTEN_STORE_KEY_2, StoreType.INVALID));
        assertEquals(
                StoreType.UNKNOWN,
                ChromeSharedPreferences.getInstance()
                        .readInt(CURRENT_AUTHORITATIVE_STORE_KEY_2, StoreType.INVALID));
    }

    @Test
    public void testOnWindowCleared() {
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_AUTHORITATIVE_READ_SOURCE);
        ChromeSharedPreferences.getInstance()
                .writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.TAB_STATE_STORE);
        mManager.onShadowStoreCreated(StoreType.LEGACY);
        mManager.onShadowStoreCaughtUp();

        assertEquals(
                StoreType.TAB_STATE_STORE,
                ChromeSharedPreferences.getInstance()
                        .readInt(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.INVALID));
        assertEquals(
                StoreType.LEGACY,
                ChromeSharedPreferences.getInstance()
                        .readInt(SHADOW_WRITTEN_STORE_KEY_1, StoreType.INVALID));

        mManager.onWindowCleared();
        assertEquals(
                StoreType.UNKNOWN,
                ChromeSharedPreferences.getInstance()
                        .readInt(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.INVALID));
        assertEquals(
                StoreType.UNKNOWN,
                ChromeSharedPreferences.getInstance()
                        .readInt(SHADOW_WRITTEN_STORE_KEY_1, StoreType.INVALID));
    }

    @Test
    public void testNoRepeatedSwap() {
        ChromeSharedPreferences.getInstance()
                .writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.TAB_STATE_STORE);

        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.LEGACY, mManager.getShadowStoreType());
        assertFalse(mManager.isShadowStoreCaughtUp());

        mManager.onShadowStoreCreated(StoreType.LEGACY);
        mManager.onShadowStoreCaughtUp();

        // Swap happened.
        assertEquals(StoreType.LEGACY, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getShadowStoreType());
        assertTrue(mManager.isShadowStoreCaughtUp());

        // Simulate another catch up. Store should not be swapped.
        mManager.onShadowStoreCaughtUp();
        assertEquals(StoreType.LEGACY, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getShadowStoreType());
        assertTrue(mManager.isShadowStoreCaughtUp());
    }

    @Test
    public void testShadowState_FullMigration() {
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_FULL_MIGRATION);
        ChromeSharedPreferences.getInstance()
                .writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.TAB_STATE_STORE);

        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.INVALID, mManager.getShadowStoreType());
    }

    @Test
    public void testLegacyShadowAfterFullMigration() {
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_FULL_MIGRATION);
        ChromeSharedPreferences.getInstance()
                .writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.TAB_STATE_STORE);

        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_AUTHORITATIVE_READ_SOURCE);
        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.LEGACY, mManager.getShadowStoreType());
    }

    @Test
    public void testMigration_RollbackFromFullMigration() {
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_FULL_MIGRATION);
        ChromeSharedPreferences.getInstance()
                .writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.TAB_STATE_STORE);

        // Start Rollback. Start shadowing as legacy.
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_ONLY_SHADOW);
        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.LEGACY, mManager.getShadowStoreType());

        mManager.onShadowStoreCreated(StoreType.LEGACY);
        mManager.onShadowStoreCaughtUp();

        // Start Rollback in next session. Legacy should now be authoritative.
        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);
        assertEquals(StoreType.LEGACY, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getShadowStoreType());
    }

    @Test
    public void testMigration_FullRollback() {
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_FULL_MIGRATION);
        ChromeSharedPreferences.getInstance()
                .writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.TAB_STATE_STORE);

        // Start full rollback. LEGACY should shadow to catch up and TAB_STATE_STORE should be
        // authoritative.
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_FULL_ROLLBACK);
        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.LEGACY, mManager.getShadowStoreType());

        mManager.onShadowStoreCreated(StoreType.LEGACY);
        mManager.onShadowStoreCaughtUp();

        // Start Rollback in next session. Legacy should now be authoritative.
        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);
        assertEquals(StoreType.LEGACY, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.INVALID, mManager.getShadowStoreType());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.TAB_STORAGE_SQLITE_PROTOTYPE)
    public void testMigration_ForceFullRollback() {
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_FULL_MIGRATION);
        ChromeSharedPreferences.getInstance()
                .writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.TAB_STATE_STORE);

        // Should fully rollback to Legacy without catchup phase.
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_ONLY_SHADOW);
        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);
        assertEquals(StoreType.LEGACY, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.INVALID, mManager.getShadowStoreType());
    }

    @Test
    public void testShouldRazeShadowStoreForWindow() {
        assertFalse(mManager.shouldRazeStoreForWindow(/* isAuthoritative= */ false));

        mManager.onShadowStoreCreated(StoreType.TAB_STATE_STORE);
        mManager.onShadowStoreCaughtUp();
        assertFalse(mManager.shouldRazeStoreForWindow(/* isAuthoritative= */ false));

        mManager.onShadowStoreRazed();
        assertTrue(mManager.shouldRazeStoreForWindow(/* isAuthoritative= */ false));
    }

    @Test
    public void testShouldRazeShadowStoreForWindow_FullMigration() {
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_FULL_MIGRATION);
        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);
        mManager.onAuthoritativeStoreInitialized(StoreType.TAB_STATE_STORE);

        assertEquals(StoreType.TAB_STATE_STORE, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.INVALID, mManager.getShadowStoreType());

        // Start a rollback. Begin Shadowing.
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_ONLY_SHADOW);
        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);

        assertEquals(StoreType.TAB_STATE_STORE, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.LEGACY, mManager.getShadowStoreType());

        // Verify that the shadow store should be razed.
        assertTrue(mManager.shouldRazeStoreForWindow(/* isAuthoritative= */ false));

        mManager.onShadowStoreCreated(StoreType.LEGACY);
        mManager.onShadowStoreCaughtUp();

        // Complete Rollback.
        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);
        assertEquals(StoreType.LEGACY, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getShadowStoreType());
    }

    @Test
    public void testOnAuthoritativeStoreInitialized() {
        assertFalse(
                ChromeSharedPreferences.getInstance().contains(CURRENT_AUTHORITATIVE_STORE_KEY_1));

        mManager.onAuthoritativeStoreInitialized(StoreType.TAB_STATE_STORE);

        assertEquals(
                StoreType.TAB_STATE_STORE,
                ChromeSharedPreferences.getInstance()
                        .readInt(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.INVALID));
    }

    @Test
    public void testShouldRazeStoreForWindow_Authoritative() {
        assertFalse(mManager.shouldRazeStoreForWindow(/* isAuthoritative= */ true));

        mManager.onAuthoritativeStoreInitialized(StoreType.TAB_STATE_STORE);
        assertFalse(mManager.shouldRazeStoreForWindow(/* isAuthoritative= */ true));

        mManager.onWindowCleared();
        assertTrue(mManager.shouldRazeStoreForWindow(/* isAuthoritative= */ true));
    }

    @Test
    public void testDefaultStore_TabStateStorageEnabled() {
        assertEquals(StoreType.LEGACY, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getShadowStoreType());
        assertFalse(mManager.isShadowStoreCaughtUp());
    }

    @Test
    public void testDefaultStore_AuthoritativeReadsEnabled() {
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_AUTHORITATIVE_READ_SOURCE);
        assertEquals(StoreType.LEGACY, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getShadowStoreType());
        assertFalse(mManager.isShadowStoreCaughtUp());
    }

    @Test
    public void testDefaultStore_FullMigration() {
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_FULL_MIGRATION);
        assertEquals(StoreType.LEGACY, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getShadowStoreType());
        assertFalse(mManager.isShadowStoreCaughtUp());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.TAB_STORAGE_SQLITE_PROTOTYPE)
    public void testDefaultAfterClear_TabStateStorageDisabled() {
        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);
        assertEquals(StoreType.LEGACY, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.INVALID, mManager.getShadowStoreType());

        mManager.onWindowCleared();
        assertEquals(
                StoreType.UNKNOWN,
                ChromeSharedPreferences.getInstance()
                        .readInt(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.INVALID));

        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);
        assertEquals(StoreType.LEGACY, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.INVALID, mManager.getShadowStoreType());
        assertFalse(mManager.isShadowStoreCaughtUp());
    }

    @Test
    public void testDefaultAfterClear_TabStateStorageEnabled() {
        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);
        assertEquals(StoreType.LEGACY, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getShadowStoreType());

        mManager.onWindowCleared();
        assertEquals(
                StoreType.UNKNOWN,
                ChromeSharedPreferences.getInstance()
                        .readInt(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.INVALID));

        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);
        assertEquals(StoreType.LEGACY, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getShadowStoreType());
        assertFalse(mManager.isShadowStoreCaughtUp());
    }

    @Test
    public void testDefaultAfterClear_AuthoritativeReadsEnabled() {
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_AUTHORITATIVE_READ_SOURCE);

        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);
        assertEquals(StoreType.LEGACY, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getShadowStoreType());

        mManager.onWindowCleared();
        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);

        assertEquals(StoreType.TAB_STATE_STORE, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.LEGACY, mManager.getShadowStoreType());
        assertFalse(mManager.isShadowStoreCaughtUp());
    }

    @Test
    public void testDefaultAfterClear_FullMigration() {
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_FULL_MIGRATION);

        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);
        assertEquals(StoreType.LEGACY, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getShadowStoreType());

        mManager.onWindowCleared();
        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);

        assertEquals(StoreType.TAB_STATE_STORE, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.INVALID, mManager.getShadowStoreType());
        assertFalse(mManager.isShadowStoreCaughtUp());
    }

    @Test
    public void testGetAuthoritativeStoreType_UnknownWithLegacyDefault() {
        ChromeSharedPreferences.getInstance()
                .writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.UNKNOWN);
        assertEquals(StoreType.LEGACY, mManager.getAuthoritativeStoreType());
    }

    @Test
    public void testGetAuthoritativeStoreType_UnknownWithTabStateStoreDefault() {
        ChromeSharedPreferences.getInstance()
                .writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.UNKNOWN);
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_AUTHORITATIVE_READ_SOURCE);
        // With flag true, fallback should be TAB_STATE_STORE.
        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getAuthoritativeStoreType());
    }

    @Test
    public void testIsShadowStoreCaughtUp_Unknown() {
        ChromeSharedPreferences.getInstance()
                .writeIntSync(SHADOW_WRITTEN_STORE_KEY_1, StoreType.UNKNOWN);
        assertFalse(mManager.isShadowStoreCaughtUp());
    }

    @Test
    public void testShouldRazeStoreForWindow_UnknownAuthoritative() {
        ChromeSharedPreferences.getInstance()
                .writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.UNKNOWN);
        assertTrue(mManager.shouldRazeStoreForWindow(/* isAuthoritative= */ true));
    }

    @Test
    public void testShouldRazeStoreForWindow_UnknownShadow() {
        ChromeSharedPreferences.getInstance()
                .writeIntSync(SHADOW_WRITTEN_STORE_KEY_1, StoreType.UNKNOWN);
        assertTrue(mManager.shouldRazeStoreForWindow(/* isAuthoritative= */ false));
    }

    @Test
    public void testGetShadowStoreType_UnknownShadow() {
        ChromeSharedPreferences.getInstance()
                .writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.LEGACY);
        ChromeSharedPreferences.getInstance()
                .writeIntSync(SHADOW_WRITTEN_STORE_KEY_1, StoreType.UNKNOWN);
        // Should be treated as not having a valid shadow store caught up.
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getShadowStoreType());
        assertFalse(mManager.isShadowStoreCaughtUp());
    }

    @Test
    public void testMarkAllKeysUnknownForPrefix_DoesNotAffectOtherPrefixes() {
        ChromeSharedPreferences.getInstance()
                .writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.TAB_STATE_STORE);
        mManager.onAllStoresRazed();
        assertEquals(
                StoreType.UNKNOWN,
                ChromeSharedPreferences.getInstance()
                        .readInt(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.INVALID));
    }

    @Test
    public void testVersionUpgradeClearsPrefs() {
        ChromeSharedPreferences.getInstance()
                .writeIntSync(TAB_PERSISTENCE_STORE_MANAGER_VERSION, 0);
        ChromeSharedPreferences.getInstance()
                .writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.TAB_STATE_STORE);
        ChromeSharedPreferences.getInstance()
                .writeIntSync(SHADOW_WRITTEN_STORE_KEY_1, StoreType.LEGACY);

        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);

        assertFalse(
                ChromeSharedPreferences.getInstance().contains(CURRENT_AUTHORITATIVE_STORE_KEY_1));
        assertFalse(ChromeSharedPreferences.getInstance().contains(SHADOW_WRITTEN_STORE_KEY_1));
        assertEquals(
                MANAGER_VERSION,
                ChromeSharedPreferences.getInstance()
                        .readInt(TAB_PERSISTENCE_STORE_MANAGER_VERSION, 0));
    }

    @Test
    public void testVersionNotUpgradedDoesNotClearPrefs() {
        ChromeSharedPreferences.getInstance()
                .writeIntSync(TAB_PERSISTENCE_STORE_MANAGER_VERSION, MANAGER_VERSION);
        ChromeSharedPreferences.getInstance()
                .writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.TAB_STATE_STORE);
        ChromeSharedPreferences.getInstance()
                .writeIntSync(SHADOW_WRITTEN_STORE_KEY_1, StoreType.LEGACY);

        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);

        assertTrue(
                ChromeSharedPreferences.getInstance().contains(CURRENT_AUTHORITATIVE_STORE_KEY_1));
        assertTrue(ChromeSharedPreferences.getInstance().contains(SHADOW_WRITTEN_STORE_KEY_1));
    }

    @Test
    public void testMigration_RollbackFromAuthoritativeAndReenable() {
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_AUTHORITATIVE_READ_SOURCE);
        ChromeSharedPreferences.getInstance()
                .writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.TAB_STATE_STORE);
        ChromeSharedPreferences.getInstance()
                .writeIntSync(SHADOW_WRITTEN_STORE_KEY_1, StoreType.LEGACY);

        // Rollback to PHASE_ONLY_SHADOW. Legacy becomes authoritative and TAB_STATE_STORE catches
        // up as the shadow store without resetting SHADOW_WRITTEN_STORE_KEY_1 to UNKNOWN.
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_ONLY_SHADOW);
        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);
        assertEquals(StoreType.LEGACY, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getShadowStoreType());

        try (HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Tabs.TabStateStore.ShadowStoreCaughtUp", true)) {
            mManager.onShadowStoreCreated(StoreType.TAB_STATE_STORE);
            mManager.onShadowStoreCaughtUp();
        }

        assertEquals(
                StoreType.LEGACY,
                ChromeSharedPreferences.getInstance()
                        .readInt(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.INVALID));
        assertEquals(
                StoreType.TAB_STATE_STORE,
                ChromeSharedPreferences.getInstance()
                        .readInt(SHADOW_WRITTEN_STORE_KEY_1, StoreType.INVALID));

        // Subsequent launch in PHASE_ONLY_SHADOW stays on LEGACY authoritative.
        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);
        assertEquals(StoreType.LEGACY, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getShadowStoreType());

        // Re-enable PHASE_AUTHORITATIVE_READ_SOURCE; catching up swaps TAB_STATE_STORE back in.
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_AUTHORITATIVE_READ_SOURCE);
        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);
        assertEquals(StoreType.LEGACY, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getShadowStoreType());

        mManager.onShadowStoreCreated(StoreType.TAB_STATE_STORE);
        mManager.onShadowStoreCaughtUp();

        assertEquals(
                StoreType.TAB_STATE_STORE,
                ChromeSharedPreferences.getInstance()
                        .readInt(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.INVALID));
        assertEquals(
                StoreType.LEGACY,
                ChromeSharedPreferences.getInstance()
                        .readInt(SHADOW_WRITTEN_STORE_KEY_1, StoreType.INVALID));

        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);
        assertEquals(StoreType.TAB_STATE_STORE, mManager.getAuthoritativeStoreType());
        assertEquals(StoreType.LEGACY, mManager.getShadowStoreType());
    }

    @Test
    public void testOnShadowStoreCaughtUp_EarlyReturnWhenShadowMatchesAuthoritative() {
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_AUTHORITATIVE_READ_SOURCE);
        ChromeSharedPreferences.getInstance()
                .writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.TAB_STATE_STORE);
        ChromeSharedPreferences.getInstance()
                .writeIntSync(SHADOW_WRITTEN_STORE_KEY_1, StoreType.LEGACY);
        mManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);

        try (HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Tabs.TabStateStore.ShadowStoreCaughtUp")
                        .build()) {
            mManager.onShadowStoreCreated(StoreType.TAB_STATE_STORE);
            mManager.onShadowStoreCaughtUp();
        }

        assertEquals(
                StoreType.TAB_STATE_STORE,
                ChromeSharedPreferences.getInstance()
                        .readInt(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.INVALID));
        assertEquals(
                StoreType.LEGACY,
                ChromeSharedPreferences.getInstance()
                        .readInt(SHADOW_WRITTEN_STORE_KEY_1, StoreType.INVALID));
    }

    @Test
    public void testOnTabStateStorageRazed_ShadowPostSwap_RevertsThisWindowToLegacyAndUnknown() {
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_AUTHORITATIVE_READ_SOURCE);
        SharedPreferencesManager prefs = ChromeSharedPreferences.getInstance();
        prefs.writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.LEGACY);
        prefs.writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_2, StoreType.LEGACY);
        prefs.writeIntSync(SHADOW_WRITTEN_STORE_KEY_2, StoreType.TAB_STATE_STORE);

        mManager.onShadowStoreCreated(StoreType.TAB_STATE_STORE);
        mManager.onShadowStoreCaughtUp();
        assertEquals(
                StoreType.TAB_STATE_STORE,
                prefs.readInt(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.INVALID));
        assertEquals(
                StoreType.LEGACY, prefs.readInt(SHADOW_WRITTEN_STORE_KEY_1, StoreType.INVALID));

        mManager.onTabStateStorageRazed(/* isAuthoritative= */ false);

        assertEquals(
                StoreType.LEGACY,
                prefs.readInt(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.INVALID));
        assertEquals(
                StoreType.UNKNOWN, prefs.readInt(SHADOW_WRITTEN_STORE_KEY_1, StoreType.INVALID));
        assertFalse(mManager.isShadowStoreCaughtUp());
        assertTrue(mManager.shouldRazeStoreForWindow(/* isAuthoritative= */ false));

        // Closed shadow window is also reset to (LEGACY, UNKNOWN).
        assertEquals(
                StoreType.LEGACY,
                prefs.readInt(CURRENT_AUTHORITATIVE_STORE_KEY_2, StoreType.INVALID));
        assertEquals(
                StoreType.UNKNOWN, prefs.readInt(SHADOW_WRITTEN_STORE_KEY_2, StoreType.INVALID));

        // Next launch in authoritative phase boots from intact Legacy and re-migrates cleanly.
        PersistentStoreMigrationManagerImpl nextLaunchManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);
        assertEquals(StoreType.LEGACY, nextLaunchManager.getAuthoritativeStoreType());
        assertEquals(StoreType.TAB_STATE_STORE, nextLaunchManager.getShadowStoreType());
        assertFalse(nextLaunchManager.isShadowStoreCaughtUp());

        nextLaunchManager.onShadowStoreCreated(StoreType.TAB_STATE_STORE);
        nextLaunchManager.onShadowStoreCaughtUp();
        assertEquals(
                StoreType.TAB_STATE_STORE,
                prefs.readInt(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.INVALID));
        assertEquals(
                StoreType.LEGACY, prefs.readInt(SHADOW_WRITTEN_STORE_KEY_1, StoreType.INVALID));
    }

    @Test
    public void testOnTabStateStorageRazed_AuthoritativeThisWindow_NeverDemotes() {
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_AUTHORITATIVE_READ_SOURCE);
        SharedPreferencesManager prefs = ChromeSharedPreferences.getInstance();
        prefs.writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.TAB_STATE_STORE);
        prefs.writeIntSync(SHADOW_WRITTEN_STORE_KEY_1, StoreType.LEGACY);

        mManager.onTabStateStorageRazed(/* isAuthoritative= */ true);

        assertEquals(
                StoreType.TAB_STATE_STORE,
                prefs.readInt(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.INVALID));
        assertEquals(
                StoreType.LEGACY, prefs.readInt(SHADOW_WRITTEN_STORE_KEY_1, StoreType.INVALID));
        PersistentStoreMigrationManagerImpl nextLaunchManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_1);
        assertEquals(StoreType.TAB_STATE_STORE, nextLaunchManager.getAuthoritativeStoreType());
    }

    @Test
    public void testOnTabStateStorageRazed_ClosedAuthoritativeWindow_NeverDemotes() {
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_AUTHORITATIVE_READ_SOURCE);
        String windowTag3 = "window_3";
        String windowTag4 = "window_4";
        String currentAuthKey3 = TAB_PERSISTENCE_CURRENT_AUTHORITATIVE_STORE.createKey(windowTag3);
        String shadowKey3 = TAB_PERSISTENCE_SHADOW_WRITTEN_STORE.createKey(windowTag3);
        String currentAuthKey4 = TAB_PERSISTENCE_CURRENT_AUTHORITATIVE_STORE.createKey(windowTag4);
        String shadowKey4 = TAB_PERSISTENCE_SHADOW_WRITTEN_STORE.createKey(windowTag4);

        SharedPreferencesManager prefs = ChromeSharedPreferences.getInstance();
        prefs.writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.LEGACY);
        prefs.writeIntSync(SHADOW_WRITTEN_STORE_KEY_1, StoreType.TAB_STATE_STORE);
        prefs.writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_2, StoreType.TAB_STATE_STORE);
        prefs.writeIntSync(SHADOW_WRITTEN_STORE_KEY_2, StoreType.LEGACY);
        prefs.writeIntSync(currentAuthKey3, StoreType.TAB_STATE_STORE);
        prefs.writeIntSync(shadowKey3, StoreType.UNKNOWN);
        prefs.writeIntSync(currentAuthKey4, StoreType.TAB_STATE_STORE);

        for (boolean isAuthoritative : new boolean[] {false, true}) {
            mManager.onTabStateStorageRazed(isAuthoritative);

            assertEquals(
                    StoreType.TAB_STATE_STORE,
                    prefs.readInt(CURRENT_AUTHORITATIVE_STORE_KEY_2, StoreType.INVALID));
            assertEquals(
                    StoreType.LEGACY, prefs.readInt(SHADOW_WRITTEN_STORE_KEY_2, StoreType.INVALID));
            assertEquals(
                    StoreType.TAB_STATE_STORE, prefs.readInt(currentAuthKey3, StoreType.INVALID));
            assertEquals(StoreType.UNKNOWN, prefs.readInt(shadowKey3, StoreType.INVALID));
            assertEquals(
                    StoreType.TAB_STATE_STORE, prefs.readInt(currentAuthKey4, StoreType.INVALID));
            assertFalse(prefs.contains(shadowKey4));

            for (String windowTag : new String[] {WINDOW_TAG_2, windowTag3, windowTag4}) {
                assertEquals(
                        StoreType.TAB_STATE_STORE,
                        new PersistentStoreMigrationManagerImpl(
                                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, windowTag)
                                .getAuthoritativeStoreType());
            }
        }
    }

    @Test
    public void testOnTabStateStorageRazed_ClosedNonAuthoritativeWindows_ResetsShadowToUnknown() {
        String windowTag3 = "window_3";
        String windowTag4 = "window_4";
        String currentAuthKey3 = TAB_PERSISTENCE_CURRENT_AUTHORITATIVE_STORE.createKey(windowTag3);
        String shadowKey3 = TAB_PERSISTENCE_SHADOW_WRITTEN_STORE.createKey(windowTag3);
        String currentAuthKey4 = TAB_PERSISTENCE_CURRENT_AUTHORITATIVE_STORE.createKey(windowTag4);
        String shadowKey4 = TAB_PERSISTENCE_SHADOW_WRITTEN_STORE.createKey(windowTag4);

        for (boolean isAuthoritative : new boolean[] {false, true}) {
            SharedPreferencesManager prefs = ChromeSharedPreferences.getInstance();
            prefs.writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.TAB_STATE_STORE);
            prefs.writeIntSync(SHADOW_WRITTEN_STORE_KEY_1, StoreType.LEGACY);
            prefs.writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_2, StoreType.LEGACY);
            prefs.writeIntSync(SHADOW_WRITTEN_STORE_KEY_2, StoreType.TAB_STATE_STORE);
            prefs.writeIntSync(currentAuthKey3, StoreType.LEGACY);
            prefs.writeIntSync(shadowKey3, StoreType.LEGACY);
            prefs.removeKeySync(currentAuthKey4);
            prefs.writeIntSync(shadowKey4, StoreType.TAB_STATE_STORE);

            mManager.onTabStateStorageRazed(isAuthoritative);

            assertEquals(
                    StoreType.LEGACY,
                    prefs.readInt(CURRENT_AUTHORITATIVE_STORE_KEY_2, StoreType.INVALID));
            assertEquals(
                    StoreType.UNKNOWN,
                    prefs.readInt(SHADOW_WRITTEN_STORE_KEY_2, StoreType.INVALID));
            assertEquals(StoreType.LEGACY, prefs.readInt(currentAuthKey3, StoreType.INVALID));
            assertEquals(StoreType.UNKNOWN, prefs.readInt(shadowKey3, StoreType.INVALID));
            assertFalse(prefs.contains(currentAuthKey4));
            assertEquals(StoreType.UNKNOWN, prefs.readInt(shadowKey4, StoreType.INVALID));

            for (String windowTag : new String[] {WINDOW_TAG_2, windowTag3, windowTag4}) {
                PersistentStoreMigrationManagerImpl closedManager =
                        new PersistentStoreMigrationManagerImpl(
                                ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, windowTag);
                assertFalse(closedManager.isShadowStoreCaughtUp());
                assertTrue(closedManager.shouldRazeStoreForWindow(/* isAuthoritative= */ false));
                assertEquals(StoreType.LEGACY, closedManager.getAuthoritativeStoreType());
                assertEquals(StoreType.TAB_STATE_STORE, closedManager.getShadowStoreType());
            }
        }
    }

    @Test
    public void testOnTabStateStorageRazed_ClosedRolledBackWindow_ReconcilesWhenNotAuthoritative() {
        SharedPreferencesManager prefs = ChromeSharedPreferences.getInstance();
        prefs.writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.LEGACY);
        prefs.writeIntSync(SHADOW_WRITTEN_STORE_KEY_1, StoreType.TAB_STATE_STORE);
        prefs.writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_2, StoreType.TAB_STATE_STORE);
        prefs.writeIntSync(SHADOW_WRITTEN_STORE_KEY_2, StoreType.LEGACY);

        mManager.onTabStateStorageRazed(/* isAuthoritative= */ false);

        assertEquals(
                StoreType.LEGACY,
                prefs.readInt(CURRENT_AUTHORITATIVE_STORE_KEY_2, StoreType.INVALID));
        assertEquals(
                StoreType.UNKNOWN, prefs.readInt(SHADOW_WRITTEN_STORE_KEY_2, StoreType.INVALID));

        PersistentStoreMigrationManagerImpl closedManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_2);
        assertFalse(closedManager.isShadowStoreCaughtUp());
        assertTrue(closedManager.shouldRazeStoreForWindow(/* isAuthoritative= */ false));

        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_AUTHORITATIVE_READ_SOURCE);
        PersistentStoreMigrationManagerImpl nextLaunchManager =
                new PersistentStoreMigrationManagerImpl(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, WINDOW_TAG_2);
        assertEquals(StoreType.LEGACY, nextLaunchManager.getAuthoritativeStoreType());
        assertEquals(StoreType.TAB_STATE_STORE, nextLaunchManager.getShadowStoreType());
        assertFalse(nextLaunchManager.isShadowStoreCaughtUp());
    }

    @Test
    public void testOnTabStateStorageRazed_IsIdempotentAndDelegatedByDefaultManager() {
        ChromeFeatures.TabStorageSqlitePrototypePhase.setValueForTesting(
                TabStateStorageFlagHelper.PHASE_AUTHORITATIVE_READ_SOURCE);
        SharedPreferencesManager prefs = ChromeSharedPreferences.getInstance();
        String customAuthKey = TAB_PERSISTENCE_CURRENT_AUTHORITATIVE_STORE.createKey("custom_1");
        String customShadowKey = TAB_PERSISTENCE_SHADOW_WRITTEN_STORE.createKey("custom_1");
        prefs.writeIntSync(customAuthKey, StoreType.TAB_STATE_STORE);
        prefs.writeIntSync(customShadowKey, StoreType.LEGACY);
        prefs.writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.LEGACY);
        prefs.writeIntSync(SHADOW_WRITTEN_STORE_KEY_1, StoreType.TAB_STATE_STORE);
        prefs.writeIntSync(CURRENT_AUTHORITATIVE_STORE_KEY_2, StoreType.TAB_STATE_STORE);
        prefs.writeIntSync(SHADOW_WRITTEN_STORE_KEY_2, StoreType.LEGACY);

        DefaultPersistentStoreMigrationManager defaultManager =
                new DefaultPersistentStoreMigrationManager(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, "custom_1");
        defaultManager.onTabStateStorageRazed(/* isAuthoritative= */ true);

        assertEquals(StoreType.TAB_STATE_STORE, prefs.readInt(customAuthKey, StoreType.INVALID));
        assertEquals(StoreType.LEGACY, prefs.readInt(customShadowKey, StoreType.INVALID));
        assertEquals(
                StoreType.LEGACY,
                prefs.readInt(CURRENT_AUTHORITATIVE_STORE_KEY_1, StoreType.INVALID));
        assertEquals(
                StoreType.UNKNOWN, prefs.readInt(SHADOW_WRITTEN_STORE_KEY_1, StoreType.INVALID));
        assertEquals(
                StoreType.TAB_STATE_STORE,
                prefs.readInt(CURRENT_AUTHORITATIVE_STORE_KEY_2, StoreType.INVALID));
        assertEquals(
                StoreType.LEGACY, prefs.readInt(SHADOW_WRITTEN_STORE_KEY_2, StoreType.INVALID));

        defaultManager.onTabStateStorageRazed(/* isAuthoritative= */ false);
        defaultManager.onTabStateStorageRazed(/* isAuthoritative= */ false);

        assertEquals(StoreType.LEGACY, prefs.readInt(customAuthKey, StoreType.INVALID));
        assertEquals(StoreType.UNKNOWN, prefs.readInt(customShadowKey, StoreType.INVALID));
        assertEquals(
                StoreType.TAB_STATE_STORE,
                prefs.readInt(CURRENT_AUTHORITATIVE_STORE_KEY_2, StoreType.INVALID));
        assertEquals(
                StoreType.LEGACY, prefs.readInt(SHADOW_WRITTEN_STORE_KEY_2, StoreType.INVALID));
    }
}
