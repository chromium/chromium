// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.tabmodel;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.when;

import android.content.Context;
import android.os.Bundle;

import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.android.util.concurrent.PausedExecutorService;

import org.chromium.base.ContextUtils;
import org.chromium.base.PathUtils;
import org.chromium.base.task.PostTask;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.ProfileTokenProvider;
import org.chromium.chrome.browser.profiles.proto.ProfileTokenProtos.ProfileToken;
import org.chromium.chrome.browser.session_crypto.SessionStateCryptor;
import org.chromium.chrome.browser.tab.StorageLoadedData.LoadedTabState;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabState;
import org.chromium.chrome.browser.tab.TabStateExtractor;
import org.chromium.chrome.browser.tab.WebContentsState;

import java.io.File;
import java.nio.ByteBuffer;
import java.util.Set;

/** Unit tests for {@link TabCache}, {@link TabCacheManager}, and {@link TabCacheKey}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
public class TabCacheUnitTest {
    private static final String CACHE_DIR_NAME = ActiveTabCache.CACHE_TAG;
    private static final String SECONDARY_PROFILE_DIR = "Profile 2";
    private static final ProfileToken SECONDARY_PROFILE_TOKEN =
            ProfileToken.newBuilder().setRelativePath(SECONDARY_PROFILE_DIR).build();
    private static final String CUSTOM_DIR_A = "custom_dir_a";
    private static final String CUSTOM_DIR_B = "custom_dir_b";

    private final PausedExecutorService mExecutor = new PausedExecutorService();
    private SessionStateCryptor mSessionStateCryptor;
    private TabCache mTabCache;

    @Before
    public void setUp() {
        PostTask.setPrenativeThreadPoolExecutorForTesting(mExecutor);
        PathUtils.setPrivateDataDirectorySuffix("chrome");
        TabCacheManager.resetForTesting();
        clearAllTestScopes();
        TabCacheManager.resetForTesting();
        mExecutor.runAll();
        mSessionStateCryptor = new SessionStateCryptor();
    }

    @After
    public void tearDown() {
        clearAllTestScopes();
        TabCacheManager.resetForTesting();
        mExecutor.runAll();
        TabStateExtractor.resetTabStatesForTesting();
    }

    @Test
    public void testTabCacheKeyFileNames() {
        TabCacheKey keyRegular = new TabCacheKey("0", /* isIncognito= */ false);
        assertEquals("flatbufferv1_0_regular", keyRegular.getFileName());

        TabCacheKey keyIncognito = new TabCacheKey("0", /* isIncognito= */ true);
        assertEquals("flatbufferv1_0_incognito", keyIncognito.getFileName());
    }

    @Test
    public void testTabCacheManagerCreate() {
        TabCache cache = TabCacheManager.create(CUSTOM_DIR_A, mSessionStateCryptor);
        assertNotNull(cache);
        assertEquals(CUSTOM_DIR_A, cache.getTag());
    }

    @Test
    public void testSaveTab_ValidRegular() {
        initTabCache(/* hasSessionStateCryptor= */ false);

        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(10);
        when(tab.isOffTheRecord()).thenReturn(false);

        TabState tabState = createMockTabState();
        TabStateExtractor.setTabStateForTesting(10, tabState);

        TabCacheKey key = new TabCacheKey("0", /* isIncognito= */ false);
        mTabCache.saveTab(key, tab);

        mExecutor.runAll();
        assertTrue(getCacheFile(key.getFileName()).exists());
    }

    @Test
    public void testSaveTab_ValidIncognito() {
        initTabCache(/* hasSessionStateCryptor= */ true);

        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(20);
        when(tab.isOffTheRecord()).thenReturn(true);

        TabState tabState = createMockTabState();
        TabStateExtractor.setTabStateForTesting(20, tabState);

        TabCacheKey key = new TabCacheKey("0", /* isIncognito= */ true);
        mTabCache.saveTab(key, tab);

        mExecutor.runAll();
        assertTrue(getCacheFile(key.getFileName()).exists());
    }

    @Test
    public void testSaveTab_NullStateDeletesFile() {
        initTabCache(/* hasSessionStateCryptor= */ false);

        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(10);
        when(tab.isOffTheRecord()).thenReturn(false);

        TabState tabState = createMockTabState();
        TabStateExtractor.setTabStateForTesting(10, tabState);

        TabCacheKey key = new TabCacheKey("0", /* isIncognito= */ false);
        mTabCache.saveTab(key, tab);
        mExecutor.runAll();
        assertTrue(getCacheFile(key.getFileName()).exists());

        TabStateExtractor.resetTabStatesForTesting();
        mTabCache.saveTab(key, tab);
        mExecutor.runAll();
        assertFalse(getCacheFile(key.getFileName()).exists());
    }

    @Test
    public void testPreloadAndGetPreLoadedTabOrLoad() {
        initTabCache(/* hasSessionStateCryptor= */ false);

        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(10);
        when(tab.isOffTheRecord()).thenReturn(false);

        TabState tabState = createMockTabState();
        TabStateExtractor.setTabStateForTesting(10, tabState);

        TabCacheKey key = new TabCacheKey("0", /* isIncognito= */ false);
        mTabCache.saveTab(key, tab);
        mExecutor.runAll();

        mTabCache.preloadTab(key);
        mExecutor.runAll();

        LoadedTabState loaded = mTabCache.getPreLoadedTabOrLoad(key);
        assertNotNull(loaded);
        assertEquals(10, loaded.tabId);
    }

    @Test
    public void testGetPreLoadedTabOrLoad_RunsInlineWhenPreloadNotStarted() {
        initTabCache(/* hasSessionStateCryptor= */ false);

        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(10);
        when(tab.isOffTheRecord()).thenReturn(false);

        TabState tabState = createMockTabState();
        TabStateExtractor.setTabStateForTesting(10, tabState);

        TabCacheKey key = new TabCacheKey("0", /* isIncognito= */ false);
        mTabCache.saveTab(key, tab);
        mExecutor.runAll();

        // Queue preload without running the executor.
        mTabCache.preloadTab(key);

        LoadedTabState loaded = mTabCache.getPreLoadedTabOrLoad(key);
        assertNotNull(loaded);
        assertEquals(10, loaded.tabId);

        // Draining the queued FutureTask afterwards should be a safe no-op.
        mExecutor.runAll();
    }

    @Test
    public void testGetAllTabIds() {
        initTabCache(/* hasSessionStateCryptor= */ false);
        assertTrue(mTabCache.getAllTabIds().isEmpty());

        Tab tab1 = mock(Tab.class);
        when(tab1.getId()).thenReturn(10);
        when(tab1.isOffTheRecord()).thenReturn(false);
        TabStateExtractor.setTabStateForTesting(10, createMockTabState());

        Tab tab2 = mock(Tab.class);
        when(tab2.getId()).thenReturn(20);
        when(tab2.isOffTheRecord()).thenReturn(false);
        TabStateExtractor.setTabStateForTesting(20, createMockTabState());

        TabCacheKey key1 = new TabCacheKey("0", /* isIncognito= */ false);
        TabCacheKey key2 = new TabCacheKey("1", /* isIncognito= */ false);

        mTabCache.saveTab(key1, tab1);
        mTabCache.saveTab(key2, tab2);
        mExecutor.runAll();

        Set<Integer> tabIds = mTabCache.getAllTabIds();
        assertEquals(2, tabIds.size());
        assertTrue(tabIds.contains(10));
        assertTrue(tabIds.contains(20));

        mTabCache.clear(key1);
        mExecutor.runAll();

        tabIds = mTabCache.getAllTabIds();
        assertEquals(1, tabIds.size());
        assertTrue(tabIds.contains(20));
    }

    @Test
    public void testClearKey() {
        initTabCache(/* hasSessionStateCryptor= */ false);

        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(10);
        when(tab.isOffTheRecord()).thenReturn(false);

        TabState tabState = createMockTabState();
        TabStateExtractor.setTabStateForTesting(10, tabState);

        TabCacheKey key = new TabCacheKey("0", /* isIncognito= */ false);
        mTabCache.saveTab(key, tab);
        mExecutor.runAll();
        assertTrue(getCacheFile(key.getFileName()).exists());

        mTabCache.clear(key);
        mExecutor.runAll();
        assertFalse(getCacheFile(key.getFileName()).exists());
    }

    @Test
    public void testCleanup() {
        TabCacheKey customKey = new TabCacheKey("cleanup_test", /* isIncognito= */ false);
        TabState tabState = createMockTabState();

        initTabCache(/* hasSessionStateCryptor= */ false);
        mTabCache.saveTabState(customKey, 42, tabState);
        mExecutor.runAll();
        assertTrue(getCacheFile(customKey.getFileName()).exists());

        TabCache.cleanup(CACHE_DIR_NAME, customKey);
        mExecutor.runAll();
        assertFalse(getCacheFile(customKey.getFileName()).exists());
    }

    @Test
    public void testClearGlobalState() {
        TabCacheKey customKey = new TabCacheKey("clear_global_test", /* isIncognito= */ false);
        TabState tabState = createMockTabState();

        initTabCache(/* hasSessionStateCryptor= */ false);
        mTabCache.saveTabState(customKey, 42, tabState);
        mExecutor.runAll();
        assertTrue(getCacheFile(customKey.getFileName()).exists());

        TabCache.clearGlobalState(CACHE_DIR_NAME);
        mExecutor.runAll();
        assertFalse(getCacheFile(customKey.getFileName()).exists());
    }

    @Test
    public void testCustomDirectoryConstructionAndIsolation() {
        TabCache cacheA = TabCacheManager.create(CUSTOM_DIR_A, /* sessionStateCryptor= */ null);
        TabCache cacheB = TabCacheManager.create(CUSTOM_DIR_B, /* sessionStateCryptor= */ null);

        Tab tab1 = mock(Tab.class);
        when(tab1.getId()).thenReturn(10);
        when(tab1.isOffTheRecord()).thenReturn(false);

        Tab tab2 = mock(Tab.class);
        when(tab2.getId()).thenReturn(20);
        when(tab2.isOffTheRecord()).thenReturn(false);

        TabState tabState1 = createMockTabState();
        TabState tabState2 = createMockTabState();
        TabStateExtractor.setTabStateForTesting(10, tabState1);
        TabStateExtractor.setTabStateForTesting(20, tabState2);

        TabCacheKey key = new TabCacheKey("shared_key", /* isIncognito= */ false);
        cacheA.saveTab(key, tab1);
        cacheB.saveTab(key, tab2);

        mExecutor.runAll();

        File fileA =
                new File(
                        ContextUtils.getApplicationContext()
                                .getDir(CUSTOM_DIR_A, Context.MODE_PRIVATE),
                        key.getFileName());
        File fileB =
                new File(
                        ContextUtils.getApplicationContext()
                                .getDir(CUSTOM_DIR_B, Context.MODE_PRIVATE),
                        key.getFileName());

        assertTrue(fileA.exists());
        assertTrue(fileB.exists());

        LoadedTabState loadedA = cacheA.getPreLoadedTabOrLoad(key);
        LoadedTabState loadedB = cacheB.getPreLoadedTabOrLoad(key);

        assertNotNull(loadedA);
        assertEquals(10, loadedA.tabId);
        assertNotNull(loadedB);
        assertEquals(20, loadedB.tabId);
    }

    @Test
    public void testClearAllWipesOnlyTargetDirectory() {
        TabCache cacheA = TabCacheManager.create(CUSTOM_DIR_A, /* sessionStateCryptor= */ null);
        TabCache cacheB = TabCacheManager.create(CUSTOM_DIR_B, /* sessionStateCryptor= */ null);

        Tab tab1 = mock(Tab.class);
        when(tab1.getId()).thenReturn(10);
        when(tab1.isOffTheRecord()).thenReturn(false);

        Tab tab2 = mock(Tab.class);
        when(tab2.getId()).thenReturn(20);
        when(tab2.isOffTheRecord()).thenReturn(false);

        TabState tabState1 = createMockTabState();
        TabState tabState2 = createMockTabState();
        TabStateExtractor.setTabStateForTesting(10, tabState1);
        TabStateExtractor.setTabStateForTesting(20, tabState2);

        TabCacheKey key = new TabCacheKey("target_key", /* isIncognito= */ false);
        cacheA.saveTab(key, tab1);
        cacheB.saveTab(key, tab2);

        mExecutor.runAll();

        cacheA.clearAll();
        mExecutor.runAll();

        File fileA =
                new File(
                        ContextUtils.getApplicationContext()
                                .getDir(CUSTOM_DIR_A, Context.MODE_PRIVATE),
                        key.getFileName());
        File fileB =
                new File(
                        ContextUtils.getApplicationContext()
                                .getDir(CUSTOM_DIR_B, Context.MODE_PRIVATE),
                        key.getFileName());

        assertFalse(fileA.exists());
        assertTrue(fileB.exists());

        assertNull(cacheA.getPreLoadedTabOrLoad(key));
        LoadedTabState loadedB = cacheB.getPreLoadedTabOrLoad(key);
        assertNotNull(loadedB);
        assertEquals(20, loadedB.tabId);
    }

    @Test
    public void testStaticCleanupWithCustomDirectory() {
        TabCache cacheA = TabCacheManager.create(CUSTOM_DIR_A, /* sessionStateCryptor= */ null);
        TabCacheKey customKey = new TabCacheKey("cleanup_custom_test", /* isIncognito= */ false);
        TabState tabState = createMockTabState();

        cacheA.saveTabState(customKey, 88, tabState);
        mExecutor.runAll();

        File fileA =
                new File(
                        ContextUtils.getApplicationContext()
                                .getDir(CUSTOM_DIR_A, Context.MODE_PRIVATE),
                        customKey.getFileName());
        assertTrue(fileA.exists());

        TabCache.cleanup(CUSTOM_DIR_A, customKey);
        mExecutor.runAll();
        assertFalse(fileA.exists());
    }

    @Test
    public void testSameTagSharesSameDirScope() {
        TabCache cache1 = TabCacheManager.create(CUSTOM_DIR_A, /* sessionStateCryptor= */ null);
        TabCache cache2 = TabCacheManager.create(CUSTOM_DIR_A, /* sessionStateCryptor= */ null);
        assertEquals(cache1.getDirScope(), cache2.getDirScope());

        TabCache cacheOther = TabCacheManager.create(CUSTOM_DIR_B, /* sessionStateCryptor= */ null);
        assertNotEquals(cache1.getDirScope(), cacheOther.getDirScope());
    }

    @Test
    public void testResetForTesting() {
        TabCache cacheA = TabCacheManager.create(CUSTOM_DIR_A, /* sessionStateCryptor= */ null);
        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(10);
        when(tab.isOffTheRecord()).thenReturn(false);
        TabState tabState = createMockTabState();
        TabStateExtractor.setTabStateForTesting(10, tabState);
        TabCacheKey key = new TabCacheKey("reset_key", /* isIncognito= */ false);
        cacheA.saveTab(key, tab);
        mExecutor.runAll();

        File fileA =
                new File(
                        ContextUtils.getApplicationContext()
                                .getDir(CUSTOM_DIR_A, Context.MODE_PRIVATE),
                        key.getFileName());
        assertTrue(fileA.exists());

        TabCacheManager.resetForTesting();
        mExecutor.runAll();

        assertFalse(fileA.exists());
    }

    @Test
    public void testSaveTab_IncognitoInitializesGcmKeyBeforeBackgroundTasksDrain() {
        initTabCache(/* hasSessionStateCryptor= */ true);

        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(21);
        when(tab.isOffTheRecord()).thenReturn(true);
        TabStateExtractor.setTabStateForTesting(21, createMockTabState());

        TabCacheKey key = new TabCacheKey("0", /* isIncognito= */ true);
        mTabCache.saveTab(key, tab);

        // Save bundle before draining background tasks (simulating onSaveInstanceState()).
        Bundle savedBundle = new Bundle();
        mSessionStateCryptor.saveToBundle(savedBundle);
        SessionStateCryptor restoredSessionStateCryptor = new SessionStateCryptor();
        assertTrue(restoredSessionStateCryptor.restoreFromBundle(savedBundle));

        mExecutor.runAll();
        assertTrue(getCacheFile(key.getFileName()).exists());

        TabCache restoredCache =
                TabCacheManager.create(CACHE_DIR_NAME, restoredSessionStateCryptor);
        LoadedTabState loaded = restoredCache.getPreLoadedTabOrLoad(key);
        assertNotNull(loaded);
        assertEquals(21, loaded.tabId);
    }

    @Test
    public void testCreateForProfile_DefaultProfileSharesLegacyScope() {
        TabCache legacyCache =
                TabCacheManager.create(CACHE_DIR_NAME, /* sessionStateCryptor= */ null);
        TabCache defaultProfileCache =
                TabCacheManager.createForProfile(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        CACHE_DIR_NAME,
                        /* sessionStateCryptor= */ null);

        assertEquals(CACHE_DIR_NAME, defaultProfileCache.getTag());
        assertSame(legacyCache.getDirScope(), defaultProfileCache.getDirScope());
    }

    @Test
    public void testMultiProfile_IsolatesStoragePerProfile() {
        TabCache defaultCache =
                TabCacheManager.createForProfile(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        CACHE_DIR_NAME,
                        /* sessionStateCryptor= */ null);
        TabCache secondaryCache =
                TabCacheManager.createForProfile(
                        SECONDARY_PROFILE_TOKEN, CACHE_DIR_NAME, /* sessionStateCryptor= */ null);

        assertEquals(CACHE_DIR_NAME, defaultCache.getTag());
        assertEquals(CACHE_DIR_NAME, secondaryCache.getTag());
        assertNotEquals(defaultCache.getDirScope(), secondaryCache.getDirScope());
        assertEquals(getLegacyCacheDir(), defaultCache.getDirScope().getCacheDirectory());
        assertEquals(getSecondaryCacheDir(), secondaryCache.getDirScope().getCacheDirectory());

        Tab tab1 = createMockRegularTab(10);
        Tab tab2 = createMockRegularTab(20);
        TabCacheKey key = new TabCacheKey("shared_key", /* isIncognito= */ false);

        defaultCache.saveTab(key, tab1);
        secondaryCache.saveTab(key, tab2);
        mExecutor.runAll();

        assertTrue(getLegacyCacheFile(key.getFileName()).exists());
        assertTrue(getSecondaryCacheFile(key.getFileName()).exists());
        assertEquals(Set.of(10), defaultCache.getAllTabIds());
        assertEquals(Set.of(20), secondaryCache.getAllTabIds());

        LoadedTabState defaultLoaded = defaultCache.getPreLoadedTabOrLoad(key);
        LoadedTabState secondaryLoaded = secondaryCache.getPreLoadedTabOrLoad(key);
        assertNotNull(defaultLoaded);
        assertNotNull(secondaryLoaded);
        assertEquals(10, defaultLoaded.tabId);
        assertEquals(20, secondaryLoaded.tabId);
    }

    @Test
    public void testCleanupForProfile_DeletesOnlyTargetProfileAndKey() {
        TabCache defaultCache =
                TabCacheManager.createForProfile(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        CACHE_DIR_NAME,
                        /* sessionStateCryptor= */ null);
        TabCache secondaryCache =
                TabCacheManager.createForProfile(
                        SECONDARY_PROFILE_TOKEN, CACHE_DIR_NAME, /* sessionStateCryptor= */ null);

        TabCacheKey key1 = new TabCacheKey("key_1", /* isIncognito= */ false);
        TabCacheKey key2 = new TabCacheKey("key_2", /* isIncognito= */ false);
        defaultCache.saveTab(key1, createMockRegularTab(10));
        secondaryCache.saveTab(key1, createMockRegularTab(20));
        secondaryCache.saveTab(key2, createMockRegularTab(21));
        mExecutor.runAll();

        TabCache.cleanupForProfile(SECONDARY_PROFILE_TOKEN, CACHE_DIR_NAME, key1);
        mExecutor.runAll();

        assertTrue(getLegacyCacheFile(key1.getFileName()).exists());
        assertFalse(getSecondaryCacheFile(key1.getFileName()).exists());
        assertTrue(getSecondaryCacheFile(key2.getFileName()).exists());
        assertEquals(Set.of(10), defaultCache.getAllTabIds());
        assertEquals(Set.of(21), secondaryCache.getAllTabIds());
        LoadedTabState survivingLoaded = secondaryCache.getPreLoadedTabOrLoad(key2);
        assertNotNull(survivingLoaded);
        assertEquals(21, survivingLoaded.tabId);
    }

    @Test
    public void testClearGlobalStateForProfile_ClearsOnlyTargetProfile() {
        TabCache defaultCache =
                TabCacheManager.createForProfile(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        CACHE_DIR_NAME,
                        /* sessionStateCryptor= */ null);
        TabCache secondaryCache =
                TabCacheManager.createForProfile(
                        SECONDARY_PROFILE_TOKEN, CACHE_DIR_NAME, /* sessionStateCryptor= */ null);

        TabCacheKey key1 = new TabCacheKey("key_1", /* isIncognito= */ false);
        TabCacheKey key2 = new TabCacheKey("key_2", /* isIncognito= */ false);
        defaultCache.saveTab(key1, createMockRegularTab(10));
        secondaryCache.saveTab(key1, createMockRegularTab(20));
        secondaryCache.saveTab(key2, createMockRegularTab(21));
        mExecutor.runAll();

        TabCache.clearGlobalStateForProfile(SECONDARY_PROFILE_TOKEN, CACHE_DIR_NAME);
        mExecutor.runAll();

        assertTrue(getLegacyCacheFile(key1.getFileName()).exists());
        assertFalse(getSecondaryCacheFile(key1.getFileName()).exists());
        assertFalse(getSecondaryCacheFile(key2.getFileName()).exists());
        assertEquals(Set.of(10), defaultCache.getAllTabIds());
        assertTrue(secondaryCache.getAllTabIds().isEmpty());
    }

    @Test
    public void testGetPreLoadedTabOrLoad_ReadMissDoesNotCreateSecondaryDirectory() {
        TabCache secondaryCache =
                TabCacheManager.createForProfile(
                        SECONDARY_PROFILE_TOKEN, CACHE_DIR_NAME, /* sessionStateCryptor= */ null);
        TabCacheKey key = new TabCacheKey("missing_key", /* isIncognito= */ false);

        assertNull(secondaryCache.getPreLoadedTabOrLoad(key));
        assertFalse(getSecondaryCacheDir().exists());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testMultiProfileDisabled_CollapsesSecondaryProfileToLegacyScope() {
        TabCache defaultCache =
                TabCacheManager.createForProfile(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        CACHE_DIR_NAME,
                        /* sessionStateCryptor= */ null);
        TabCache secondaryCache =
                TabCacheManager.createForProfile(
                        SECONDARY_PROFILE_TOKEN, CACHE_DIR_NAME, /* sessionStateCryptor= */ null);

        assertEquals(CACHE_DIR_NAME, secondaryCache.getTag());
        assertSame(defaultCache.getDirScope(), secondaryCache.getDirScope());

        Tab tab = createMockRegularTab(33);
        TabCacheKey key = new TabCacheKey("collapsed_key", /* isIncognito= */ false);
        secondaryCache.saveTab(key, tab);
        mExecutor.runAll();

        assertTrue(getLegacyCacheFile(key.getFileName()).exists());
        assertFalse(getSecondaryCacheFile(key.getFileName()).exists());
        LoadedTabState loaded = defaultCache.getPreLoadedTabOrLoad(key);
        assertNotNull(loaded);
        assertEquals(33, loaded.tabId);
    }

    @Test
    public void testRejectsInvalidProfileTokensAndTags() {
        ProfileToken otrToken =
                ProfileToken.newBuilder()
                        .setRelativePath(SECONDARY_PROFILE_DIR)
                        .setOtrProfileId("Incognito::1")
                        .build();
        ProfileToken emptyPathToken = ProfileToken.newBuilder().setRelativePath("").build();
        ProfileToken traversalToken = ProfileToken.newBuilder().setRelativePath("..").build();
        ProfileToken slashToken = ProfileToken.newBuilder().setRelativePath("a/b").build();
        TabCacheKey key = new TabCacheKey("0", /* isIncognito= */ false);

        assertThrows(
                IllegalArgumentException.class,
                () -> TabCacheManager.createForProfile(otrToken, CACHE_DIR_NAME, null));
        assertThrows(
                IllegalArgumentException.class,
                () -> TabCacheManager.createForProfile(emptyPathToken, CACHE_DIR_NAME, null));
        assertThrows(
                IllegalArgumentException.class,
                () -> TabCacheManager.createForProfile(traversalToken, CACHE_DIR_NAME, null));
        assertThrows(
                IllegalArgumentException.class,
                () -> TabCacheManager.createForProfile(slashToken, CACHE_DIR_NAME, null));
        assertThrows(
                IllegalArgumentException.class,
                () ->
                        TabCacheManager.createForProfile(
                                ProfileTokenProvider.DEFAULT_PROFILE_TOKEN, "", null));
        assertThrows(
                IllegalArgumentException.class,
                () -> TabCache.cleanupForProfile(otrToken, CACHE_DIR_NAME, key));
        assertThrows(
                IllegalArgumentException.class,
                () -> TabCache.clearGlobalStateForProfile(traversalToken, CACHE_DIR_NAME));
    }

    private void initTabCache(boolean hasSessionStateCryptor) {
        mTabCache =
                TabCacheManager.create(
                        CACHE_DIR_NAME, hasSessionStateCryptor ? mSessionStateCryptor : null);
    }

    private void clearAllTestScopes() {
        TabCache.clearGlobalState(CACHE_DIR_NAME);
        TabCache.clearGlobalStateForProfile(SECONDARY_PROFILE_TOKEN, CACHE_DIR_NAME);
        TabCache.clearGlobalState(CUSTOM_DIR_A);
        TabCache.clearGlobalState(CUSTOM_DIR_B);
    }

    private Tab createMockRegularTab(int tabId) {
        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(tabId);
        when(tab.isOffTheRecord()).thenReturn(false);
        TabStateExtractor.setTabStateForTesting(tabId, createMockTabState());
        return tab;
    }

    private TabState createMockTabState() {
        TabState tabState = new TabState();
        tabState.contentsState = mock(WebContentsState.class);
        ByteBuffer buffer = ByteBuffer.allocateDirect(10);
        when(tabState.contentsState.buffer()).thenReturn(buffer);
        when(tabState.contentsState.version()).thenReturn(2);
        return tabState;
    }

    private File getCacheFile(String fileName) {
        return getLegacyCacheFile(fileName);
    }

    private File getLegacyCacheDir() {
        return ContextUtils.getApplicationContext().getDir(CACHE_DIR_NAME, Context.MODE_PRIVATE);
    }

    private File getSecondaryCacheDir() {
        return new File(
                new File(PathUtils.getDataDirectory(), SECONDARY_PROFILE_DIR), CACHE_DIR_NAME);
    }

    private File getLegacyCacheFile(String fileName) {
        return new File(getLegacyCacheDir(), fileName);
    }

    private File getSecondaryCacheFile(String fileName) {
        return new File(getSecondaryCacheDir(), fileName);
    }
}
