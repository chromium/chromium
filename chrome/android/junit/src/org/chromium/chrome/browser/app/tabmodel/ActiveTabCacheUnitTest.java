// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.tabmodel;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.when;

import android.content.Context;
import android.content.SharedPreferences;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.android.util.concurrent.PausedExecutorService;

import org.chromium.base.ContextUtils;
import org.chromium.base.PathUtils;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.task.PostTask;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.preferences.ProfilePreferenceKeys;
import org.chromium.chrome.browser.profiles.ProfileSharedPreferences;
import org.chromium.chrome.browser.profiles.ProfileTokenProvider;
import org.chromium.chrome.browser.profiles.proto.ProfileTokenProtos.ProfileToken;
import org.chromium.chrome.browser.session_crypto.SessionStateCryptor;
import org.chromium.chrome.browser.tab.StorageLoadedData.LoadedTabState;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabState;
import org.chromium.chrome.browser.tab.TabStateExtractor;
import org.chromium.chrome.browser.tab.WebContentsState;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;

import java.io.File;
import java.nio.ByteBuffer;

/** Unit tests for {@link ActiveTabCache}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
public class ActiveTabCacheUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    private static final String WINDOW_TAG = "window_tag";
    private static final String WINDOW_TAG_2 = "window_tag_2";
    private static final String CACHE_DIR_NAME = ActiveTabCache.CACHE_TAG;
    private static final String SECONDARY_PROFILE_DIR = "Profile 2";
    private static final String SECONDARY_PREFS_NAME = CACHE_DIR_NAME + "_" + SECONDARY_PROFILE_DIR;
    private static final ProfileToken SECONDARY_PROFILE_TOKEN =
            ProfileToken.newBuilder().setRelativePath(SECONDARY_PROFILE_DIR).build();
    private static final String FLATBUFFER_PREFIX = "flatbufferv1_";
    private static final String REGULAR_SUFFIX = "_regular";
    private static final String INCOGNITO_SUFFIX = "_incognito";

    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TabModel mTabModel;

    private final SettableNullableObservableSupplier<Tab> mCurrentTabSupplier =
            ObservableSuppliers.createNullable();

    private final PausedExecutorService mExecutor = new PausedExecutorService();
    private SessionStateCryptor mSessionStateCryptor;
    private ActiveTabCache mActiveTabCache;

    @Before
    public void setUp() {
        PostTask.setPrenativeThreadPoolExecutorForTesting(mExecutor);
        PathUtils.setPrivateDataDirectorySuffix("chrome");
        TabCacheManager.resetForTesting();
        // Clear global state to ensure a clean start.
        ActiveTabCache.clearGlobalState(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN);
        ActiveTabCache.clearGlobalState(SECONDARY_PROFILE_TOKEN);
        TabCacheManager.resetForTesting();
        // Run the clear global state task.
        mExecutor.runAll();
        mSessionStateCryptor = new SessionStateCryptor();
    }

    @After
    public void tearDown() {
        ActiveTabCache.clearGlobalState(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN);
        ActiveTabCache.clearGlobalState(SECONDARY_PROFILE_TOKEN);
        TabCacheManager.resetForTesting();
        mExecutor.runAll();
        TabStateExtractor.resetTabStatesForTesting();
    }

    @Test
    public void testSaveActiveTab_ValidRegular() {
        initActiveTabCache(/* hasSessionStateCryptor= */ false);

        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(1);
        when(tab.isOffTheRecord()).thenReturn(false);

        TabState tabState = createMockTabState();
        TabStateExtractor.setTabStateForTesting(1, tabState);

        mActiveTabCache.saveActiveTab(tab);

        // Assert pref is set synchronously
        String fileName = getFileName(false);
        assertEquals(1, getSharedPreferences().getInt(fileName, Tab.INVALID_TAB_ID));

        // Run the save task
        mExecutor.runAll();

        // Assert file is created
        assertTrue(getCacheFile(false).exists());
    }

    @Test
    public void testSaveActiveTab_ValidIncognito() {
        initActiveTabCache(/* hasSessionStateCryptor= */ true);

        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(2);
        when(tab.isOffTheRecord()).thenReturn(true);

        TabState tabState = createMockTabState();
        TabStateExtractor.setTabStateForTesting(2, tabState);

        mActiveTabCache.saveActiveTab(tab);

        String fileName = getFileName(true);
        assertEquals(2, getSharedPreferences().getInt(fileName, Tab.INVALID_TAB_ID));

        mExecutor.runAll();
        assertTrue(getCacheFile(true).exists());
    }

    @Test
    public void testSaveActiveTab_NullTabState_DeletesStaleRegular() {
        initActiveTabCache(/* hasSessionStateCryptor= */ false);

        // Pre-populate cache with a valid tab first to simulate stale state.
        Tab tab1 = mock(Tab.class);
        when(tab1.getId()).thenReturn(1);
        when(tab1.isOffTheRecord()).thenReturn(false);

        TabState tabState1 = createMockTabState();
        TabStateExtractor.setTabStateForTesting(1, tabState1);

        mActiveTabCache.saveActiveTab(tab1);
        mExecutor.runAll();
        assertTrue(getCacheFile(false).exists());
        String fileName = getFileName(false);
        assertEquals(1, getSharedPreferences().getInt(fileName, Tab.INVALID_TAB_ID));

        // Now save tab with null tabState.
        Tab tab2 = mock(Tab.class);
        when(tab2.getId()).thenReturn(2);
        when(tab2.isOffTheRecord()).thenReturn(false);
        TabStateExtractor.setTabStateForTesting(2, null);

        mActiveTabCache.saveActiveTab(tab2);

        // Assert pref is removed synchronously.
        assertEquals(
                Tab.INVALID_TAB_ID, getSharedPreferences().getInt(fileName, Tab.INVALID_TAB_ID));

        // Run deletion tasks.
        mExecutor.runAll();

        // Assert file is deleted.
        assertFalse(getCacheFile(false).exists());
    }

    @Test
    public void testSaveActiveTab_NullContentsState_DeletesStaleRegular() {
        initActiveTabCache(/* hasSessionStateCryptor= */ false);

        // Pre-populate cache.
        Tab tab1 = mock(Tab.class);
        when(tab1.getId()).thenReturn(1);
        when(tab1.isOffTheRecord()).thenReturn(false);

        TabState tabState1 = createMockTabState();
        TabStateExtractor.setTabStateForTesting(1, tabState1);

        mActiveTabCache.saveActiveTab(tab1);
        mExecutor.runAll();
        assertTrue(getCacheFile(false).exists());
        String fileName = getFileName(false);
        assertEquals(1, getSharedPreferences().getInt(fileName, Tab.INVALID_TAB_ID));

        // Now save tab with tabState having null contentsState.
        Tab tab2 = mock(Tab.class);
        when(tab2.getId()).thenReturn(2);
        when(tab2.isOffTheRecord()).thenReturn(false);

        TabState tabState2 = new TabState();
        tabState2.contentsState = null;
        TabStateExtractor.setTabStateForTesting(2, tabState2);

        mActiveTabCache.saveActiveTab(tab2);

        // Assert pref is removed.
        assertEquals(
                Tab.INVALID_TAB_ID, getSharedPreferences().getInt(fileName, Tab.INVALID_TAB_ID));

        mExecutor.runAll();
        assertFalse(getCacheFile(false).exists());
    }

    @Test
    public void testSaveActiveTab_NullTabState_DeletesStaleIncognito() {
        initActiveTabCache(/* hasSessionStateCryptor= */ true);

        // Pre-populate cache.
        Tab tab1 = mock(Tab.class);
        when(tab1.getId()).thenReturn(1);
        when(tab1.isOffTheRecord()).thenReturn(true);

        TabState tabState1 = createMockTabState();
        TabStateExtractor.setTabStateForTesting(1, tabState1);

        mActiveTabCache.saveActiveTab(tab1);
        mExecutor.runAll();
        assertTrue(getCacheFile(true).exists());
        String fileName = getFileName(true);
        assertEquals(1, getSharedPreferences().getInt(fileName, Tab.INVALID_TAB_ID));

        // Save tab with null tabState.
        Tab tab2 = mock(Tab.class);
        when(tab2.getId()).thenReturn(2);
        when(tab2.isOffTheRecord()).thenReturn(true);
        TabStateExtractor.setTabStateForTesting(2, null);

        mActiveTabCache.saveActiveTab(tab2);

        assertEquals(
                Tab.INVALID_TAB_ID, getSharedPreferences().getInt(fileName, Tab.INVALID_TAB_ID));
        mExecutor.runAll();
        assertFalse(getCacheFile(true).exists());
    }

    @Test
    public void testSaveActiveTab_NullContentsState_DeletesStaleIncognito() {
        initActiveTabCache(/* hasSessionStateCryptor= */ true);

        // Pre-populate cache.
        Tab tab1 = mock(Tab.class);
        when(tab1.getId()).thenReturn(1);
        when(tab1.isOffTheRecord()).thenReturn(true);

        TabState tabState1 = createMockTabState();
        TabStateExtractor.setTabStateForTesting(1, tabState1);

        mActiveTabCache.saveActiveTab(tab1);
        mExecutor.runAll();
        assertTrue(getCacheFile(true).exists());
        String fileName = getFileName(true);
        assertEquals(1, getSharedPreferences().getInt(fileName, Tab.INVALID_TAB_ID));

        // Save tab with null contentsState.
        Tab tab2 = mock(Tab.class);
        when(tab2.getId()).thenReturn(2);
        when(tab2.isOffTheRecord()).thenReturn(true);

        TabState tabState2 = new TabState();
        tabState2.contentsState = null;
        TabStateExtractor.setTabStateForTesting(2, tabState2);

        mActiveTabCache.saveActiveTab(tab2);

        assertEquals(
                Tab.INVALID_TAB_ID, getSharedPreferences().getInt(fileName, Tab.INVALID_TAB_ID));
        mExecutor.runAll();
        assertFalse(getCacheFile(true).exists());
    }

    @Test
    public void testStartTracking_NullCurrentTab_PreservesCachedActiveTab() {
        initActiveTabCache(/* hasSessionStateCryptor= */ false);

        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(1);
        when(tab.isOffTheRecord()).thenReturn(false);
        TabState tabState = createMockTabState();
        TabStateExtractor.setTabStateForTesting(1, tabState);

        mActiveTabCache.saveActiveTab(tab);
        mExecutor.runAll();
        assertTrue(getCacheFile(false).exists());

        when(mTabModel.getCurrentTabSupplier()).thenReturn(mCurrentTabSupplier);
        when(mTabModelSelector.getModel(false)).thenReturn(mTabModel);

        mActiveTabCache.startTracking(/* incognito= */ false);
        mExecutor.runAll();

        assertTrue(getCacheFile(false).exists());
    }

    @Test
    public void testCurrentTabSupplier_SetNull_NonEmptyModel_PreservesCachedActiveTab() {
        initActiveTabCache(/* hasSessionStateCryptor= */ false);

        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(1);
        when(tab.isOffTheRecord()).thenReturn(false);
        TabState tabState = createMockTabState();
        TabStateExtractor.setTabStateForTesting(1, tabState);

        when(mTabModel.getCurrentTabSupplier()).thenReturn(mCurrentTabSupplier);
        when(mTabModelSelector.getModel(false)).thenReturn(mTabModel);
        when(mTabModel.getCount()).thenReturn(1);

        mActiveTabCache.startTracking(/* incognito= */ false);
        mCurrentTabSupplier.set(tab);
        mExecutor.runAll();
        assertTrue(getCacheFile(false).exists());

        // Setting null when model still has tabs should NOT clear the cached active tab file.
        mCurrentTabSupplier.set(null);
        mExecutor.runAll();
        assertTrue(getCacheFile(false).exists());
    }

    @Test
    public void testCurrentTabSupplier_SetNull_EmptyModel_ClearsCachedActiveTab() {
        initActiveTabCache(/* hasSessionStateCryptor= */ false);

        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(1);
        when(tab.isOffTheRecord()).thenReturn(false);
        TabState tabState = createMockTabState();
        TabStateExtractor.setTabStateForTesting(1, tabState);

        when(mTabModel.getCurrentTabSupplier()).thenReturn(mCurrentTabSupplier);
        when(mTabModelSelector.getModel(false)).thenReturn(mTabModel);
        when(mTabModel.getCount()).thenReturn(1);

        mActiveTabCache.startTracking(/* incognito= */ false);
        mCurrentTabSupplier.set(tab);
        mExecutor.runAll();
        assertTrue(getCacheFile(false).exists());

        // Setting null when model is empty should clear the cached active tab file.
        when(mTabModel.getCount()).thenReturn(0);
        mCurrentTabSupplier.set(null);
        mExecutor.runAll();
        assertFalse(getCacheFile(false).exists());
    }

    @Test
    public void testVersionMismatch_MissingVersion_ClearsCacheBeforePreload() {
        ProfileSharedPreferences.getForProfileToken(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN)
                .removeKey(ProfilePreferenceKeys.TAB_PERSISTENCE_ACTIVE_TAB_CACHE_VERSION);
        assertVersionMismatchClearsCache();
    }

    @Test
    public void testVersionMismatch_StaleVersion_ClearsCacheBeforePreload() {
        ProfileSharedPreferences.getForProfileToken(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN)
                .writeInt(
                        ProfilePreferenceKeys.TAB_PERSISTENCE_ACTIVE_TAB_CACHE_VERSION,
                        PersistentStoreMigrationManagerImpl.MANAGER_VERSION - 1);
        assertVersionMismatchClearsCache();
    }

    @Test
    public void testVersionMatch_PreservesCacheAcrossConstructionAndSecondWindow() {
        initActiveTabCache(/* hasSessionStateCryptor= */ false);
        assertEquals(
                PersistentStoreMigrationManagerImpl.MANAGER_VERSION,
                ProfileSharedPreferences.getForProfileToken(
                                ProfileTokenProvider.DEFAULT_PROFILE_TOKEN)
                        .readInt(
                                ProfilePreferenceKeys.TAB_PERSISTENCE_ACTIVE_TAB_CACHE_VERSION, 0));

        Tab tab = createMockRegularTab(7);

        mActiveTabCache.saveActiveTab(tab);
        mExecutor.runAll();
        assertTrue(getCacheFile(false).exists());

        // Constructing a second window should not wipe the first window's entry.
        new ActiveTabCache(
                ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                "window_tag_2",
                mTabModelSelector,
                /* sessionStateCryptor= */ null);
        mExecutor.runAll();
        assertTrue(getCacheFile(false).exists());

        ActiveTabCache reloadedWindow1 =
                new ActiveTabCache(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        WINDOW_TAG,
                        mTabModelSelector,
                        /* sessionStateCryptor= */ null);
        mExecutor.runAll();
        LoadedTabState loaded = reloadedWindow1.getPreLoadedActiveTabOrLoad(/* incognito= */ false);
        assertNotNull(loaded);
        assertEquals(7, loaded.tabId);
    }

    @Test
    public void testMultiProfile_SavesAndRestoresIndependently() {
        ActiveTabCache defaultCache =
                initActiveTabCacheForProfile(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN);
        ActiveTabCache secondaryCache = initActiveTabCacheForProfile(SECONDARY_PROFILE_TOKEN);

        defaultCache.saveActiveTab(createMockRegularTab(11));
        secondaryCache.saveActiveTab(createMockRegularTab(22));
        mExecutor.runAll();

        assertTrue(getCacheFile(/* incognito= */ false).exists());
        assertTrue(getSecondaryCacheFile(WINDOW_TAG, /* incognito= */ false).exists());
        assertEquals(
                11,
                getSharedPreferencesForDir(CACHE_DIR_NAME)
                        .getInt(getFileName(/* incognito= */ false), Tab.INVALID_TAB_ID));
        assertEquals(
                22,
                getSharedPreferencesForDir(SECONDARY_PREFS_NAME)
                        .getInt(getFileName(/* incognito= */ false), Tab.INVALID_TAB_ID));

        ActiveTabCache reloadedDefault =
                initActiveTabCacheForProfile(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN);
        ActiveTabCache reloadedSecondary = initActiveTabCacheForProfile(SECONDARY_PROFILE_TOKEN);

        LoadedTabState defaultLoaded =
                reloadedDefault.getPreLoadedActiveTabOrLoad(/* incognito= */ false);
        LoadedTabState secondaryLoaded =
                reloadedSecondary.getPreLoadedActiveTabOrLoad(/* incognito= */ false);
        assertNotNull(defaultLoaded);
        assertNotNull(secondaryLoaded);
        assertEquals(11, defaultLoaded.tabId);
        assertEquals(22, secondaryLoaded.tabId);
    }

    @Test
    public void testMultiProfile_VersionMismatchIsolatedToProfile() {
        ActiveTabCache defaultCache =
                initActiveTabCacheForProfile(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN);
        ActiveTabCache secondaryCache = initActiveTabCacheForProfile(SECONDARY_PROFILE_TOKEN);
        defaultCache.saveActiveTab(createMockRegularTab(11));
        secondaryCache.saveActiveTab(createMockRegularTab(22));
        mExecutor.runAll();

        // Invalidate only the secondary profile's ActiveTabCache version.
        ProfileSharedPreferences.getForProfileToken(SECONDARY_PROFILE_TOKEN)
                .writeInt(
                        ProfilePreferenceKeys.TAB_PERSISTENCE_ACTIVE_TAB_CACHE_VERSION,
                        PersistentStoreMigrationManagerImpl.MANAGER_VERSION - 1);

        ActiveTabCache reloadedDefault =
                initActiveTabCacheForProfile(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN);
        ActiveTabCache reloadedSecondary = initActiveTabCacheForProfile(SECONDARY_PROFILE_TOKEN);

        assertTrue(getCacheFile(/* incognito= */ false).exists());
        assertFalse(getSecondaryCacheFile(WINDOW_TAG, /* incognito= */ false).exists());
        assertEquals(
                PersistentStoreMigrationManagerImpl.MANAGER_VERSION,
                ProfileSharedPreferences.getForProfileToken(SECONDARY_PROFILE_TOKEN)
                        .readInt(
                                ProfilePreferenceKeys.TAB_PERSISTENCE_ACTIVE_TAB_CACHE_VERSION, 0));

        LoadedTabState defaultLoaded =
                reloadedDefault.getPreLoadedActiveTabOrLoad(/* incognito= */ false);
        assertNotNull(defaultLoaded);
        assertEquals(11, defaultLoaded.tabId);
        assertNull(reloadedSecondary.getPreLoadedActiveTabOrLoad(/* incognito= */ false));
    }

    @Test
    public void testMultiProfile_CleanupAndClearStateIsolated() {
        ActiveTabCache defaultCache =
                initActiveTabCacheForProfile(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN);
        ActiveTabCache secondaryCache = initActiveTabCacheForProfile(SECONDARY_PROFILE_TOKEN);
        ActiveTabCache secondaryWindow2Cache =
                initActiveTabCacheForProfile(SECONDARY_PROFILE_TOKEN, WINDOW_TAG_2);
        defaultCache.saveActiveTab(createMockRegularTab(11));
        secondaryCache.saveActiveTab(createMockRegularTab(22));
        secondaryWindow2Cache.saveActiveTab(createMockRegularTab(23));
        mExecutor.runAll();

        ActiveTabCache.cleanupWindow(SECONDARY_PROFILE_TOKEN, WINDOW_TAG);
        mExecutor.runAll();
        assertTrue(getCacheFile(/* incognito= */ false).exists());
        assertFalse(getSecondaryCacheFile(WINDOW_TAG, /* incognito= */ false).exists());
        assertTrue(getSecondaryCacheFile(WINDOW_TAG_2, /* incognito= */ false).exists());
        LoadedTabState window2Loaded =
                initActiveTabCacheForProfile(SECONDARY_PROFILE_TOKEN, WINDOW_TAG_2)
                        .getPreLoadedActiveTabOrLoad(/* incognito= */ false);
        assertNotNull(window2Loaded);
        assertEquals(23, window2Loaded.tabId);

        secondaryCache.saveActiveTab(createMockRegularTab(33));
        mExecutor.runAll();
        assertTrue(getSecondaryCacheFile(WINDOW_TAG, /* incognito= */ false).exists());

        ActiveTabCache.clearGlobalState(SECONDARY_PROFILE_TOKEN);
        mExecutor.runAll();
        assertTrue(getCacheFile(/* incognito= */ false).exists());
        assertFalse(getSecondaryCacheFile(WINDOW_TAG, /* incognito= */ false).exists());
        assertFalse(getSecondaryCacheFile(WINDOW_TAG_2, /* incognito= */ false).exists());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testMultiProfileDisabled_UsesLegacyDirAndPrefs() {
        ActiveTabCache secondaryCache = initActiveTabCacheForProfile(SECONDARY_PROFILE_TOKEN);
        secondaryCache.saveActiveTab(createMockRegularTab(44));
        mExecutor.runAll();

        assertTrue(getCacheFile(/* incognito= */ false).exists());
        assertFalse(getSecondaryCacheFile(WINDOW_TAG, /* incognito= */ false).exists());
        assertFalse(
                getSharedPreferencesForDir(SECONDARY_PREFS_NAME)
                        .contains(getFileName(/* incognito= */ false)));
        assertEquals(
                PersistentStoreMigrationManagerImpl.MANAGER_VERSION,
                ProfileSharedPreferences.getForProfileToken(
                                ProfileTokenProvider.DEFAULT_PROFILE_TOKEN)
                        .readInt(
                                ProfilePreferenceKeys.TAB_PERSISTENCE_ACTIVE_TAB_CACHE_VERSION, 0));

        ActiveTabCache defaultCache =
                initActiveTabCacheForProfile(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN);
        LoadedTabState loaded = defaultCache.getPreLoadedActiveTabOrLoad(/* incognito= */ false);
        assertNotNull(loaded);
        assertEquals(44, loaded.tabId);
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
                () ->
                        new ActiveTabCache(
                                otrToken,
                                WINDOW_TAG,
                                mTabModelSelector,
                                /* sessionStateCryptor= */ null));
        assertThrows(
                IllegalArgumentException.class,
                () -> ActiveTabCache.cleanupWindow(otrToken, WINDOW_TAG));
        assertThrows(
                IllegalArgumentException.class, () -> ActiveTabCache.clearGlobalState(otrToken));
    }

    private void initActiveTabCache(boolean hasSessionStateCryptor) {
        mActiveTabCache =
                new ActiveTabCache(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        WINDOW_TAG,
                        mTabModelSelector,
                        hasSessionStateCryptor ? mSessionStateCryptor : null);
        // Run the restoration tasks queued in constructor.
        mExecutor.runAll();
    }

    private ActiveTabCache initActiveTabCacheForProfile(ProfileToken profileToken) {
        return initActiveTabCacheForProfile(profileToken, WINDOW_TAG);
    }

    private ActiveTabCache initActiveTabCacheForProfile(
            ProfileToken profileToken, String windowTag) {
        ActiveTabCache cache =
                new ActiveTabCache(
                        profileToken,
                        windowTag,
                        mTabModelSelector,
                        /* sessionStateCryptor= */ null);
        mExecutor.runAll();
        return cache;
    }

    private File getCacheFile(boolean incognito) {
        return new File(
                ContextUtils.getApplicationContext().getDir(CACHE_DIR_NAME, Context.MODE_PRIVATE),
                getFileName(WINDOW_TAG, incognito));
    }

    private File getSecondaryCacheFile(String windowTag, boolean incognito) {
        File cacheDir =
                new File(
                        new File(PathUtils.getDataDirectory(), SECONDARY_PROFILE_DIR),
                        CACHE_DIR_NAME);
        return new File(cacheDir, getFileName(windowTag, incognito));
    }

    private Tab createMockRegularTab(int tabId) {
        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(tabId);
        when(tab.isOffTheRecord()).thenReturn(false);
        TabStateExtractor.setTabStateForTesting(tabId, createMockTabState());
        return tab;
    }

    private SharedPreferences getSharedPreferences() {
        return getSharedPreferencesForDir(CACHE_DIR_NAME);
    }

    private SharedPreferences getSharedPreferencesForDir(String cacheDirName) {
        return ContextUtils.getApplicationContext()
                .getSharedPreferences(cacheDirName, Context.MODE_PRIVATE);
    }

    private String getFileName(boolean incognito) {
        return getFileName(WINDOW_TAG, incognito);
    }

    private String getFileName(String windowTag, boolean incognito) {
        String suffix = incognito ? INCOGNITO_SUFFIX : REGULAR_SUFFIX;
        return FLATBUFFER_PREFIX + windowTag + suffix;
    }

    private TabState createMockTabState() {
        TabState tabState = new TabState();
        tabState.contentsState = mock(WebContentsState.class);
        ByteBuffer buffer = ByteBuffer.allocateDirect(10);
        when(tabState.contentsState.buffer()).thenReturn(buffer);
        return tabState;
    }

    private void assertVersionMismatchClearsCache() {
        TabCache rawCache = TabCacheManager.create(CACHE_DIR_NAME, /* sessionStateCryptor= */ null);
        rawCache.saveTabState(new TabCacheKey(WINDOW_TAG, false), 42, createMockTabState());
        mExecutor.runAll();
        assertTrue(getCacheFile(false).exists());

        ActiveTabCache cache =
                new ActiveTabCache(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        WINDOW_TAG,
                        mTabModelSelector,
                        /* sessionStateCryptor= */ null);
        assertEquals(
                PersistentStoreMigrationManagerImpl.MANAGER_VERSION,
                ProfileSharedPreferences.getForProfileToken(
                                ProfileTokenProvider.DEFAULT_PROFILE_TOKEN)
                        .readInt(
                                ProfilePreferenceKeys.TAB_PERSISTENCE_ACTIVE_TAB_CACHE_VERSION, 0));

        mExecutor.runAll();
        assertFalse(getCacheFile(false).exists());
        assertNull(cache.getPreLoadedActiveTabOrLoad(/* incognito= */ false));
    }
}
