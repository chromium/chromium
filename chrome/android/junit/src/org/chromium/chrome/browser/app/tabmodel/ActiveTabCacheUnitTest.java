// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.tabmodel;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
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
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.task.PostTask;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.profiles.ProfileTokenProvider;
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
public class ActiveTabCacheUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    private static final String WINDOW_TAG = "window_tag";
    private static final String CACHE_DIR_NAME = "active_tabs";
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
        TabCacheManager.resetForTesting();
        // Clear global state to ensure a clean start.
        ActiveTabCache.clearGlobalState(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN);
        // Run the clear global state task.
        mExecutor.runAll();
        mSessionStateCryptor = new SessionStateCryptor();
    }

    @After
    public void tearDown() {
        TabCacheManager.resetForTesting();
        ActiveTabCache.clearGlobalState(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN);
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
        ChromeSharedPreferences.getInstance()
                .removeKey(ChromePreferenceKeys.TAB_PERSISTENCE_ACTIVE_TAB_CACHE_VERSION);
        assertVersionMismatchClearsCache();
    }

    @Test
    public void testVersionMismatch_StaleVersion_ClearsCacheBeforePreload() {
        ChromeSharedPreferences.getInstance()
                .writeInt(
                        ChromePreferenceKeys.TAB_PERSISTENCE_ACTIVE_TAB_CACHE_VERSION,
                        PersistentStoreMigrationManagerImpl.MANAGER_VERSION - 1);
        assertVersionMismatchClearsCache();
    }

    @Test
    public void testVersionMatch_PreservesCacheAcrossConstructionAndSecondWindow() {
        initActiveTabCache(/* hasSessionStateCryptor= */ false);
        assertEquals(
                PersistentStoreMigrationManagerImpl.MANAGER_VERSION,
                ChromeSharedPreferences.getInstance()
                        .readInt(ChromePreferenceKeys.TAB_PERSISTENCE_ACTIVE_TAB_CACHE_VERSION, 0));

        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(7);
        when(tab.isOffTheRecord()).thenReturn(false);
        TabStateExtractor.setTabStateForTesting(7, createMockTabState());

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

    private File getCacheFile(boolean incognito) {
        String suffix = incognito ? INCOGNITO_SUFFIX : REGULAR_SUFFIX;
        String fileName = FLATBUFFER_PREFIX + WINDOW_TAG + suffix;
        return new File(
                ContextUtils.getApplicationContext().getDir(CACHE_DIR_NAME, Context.MODE_PRIVATE),
                fileName);
    }

    private SharedPreferences getSharedPreferences() {
        return ContextUtils.getApplicationContext()
                .getSharedPreferences(CACHE_DIR_NAME, Context.MODE_PRIVATE);
    }

    private String getFileName(boolean incognito) {
        String suffix = incognito ? INCOGNITO_SUFFIX : REGULAR_SUFFIX;
        return FLATBUFFER_PREFIX + WINDOW_TAG + suffix;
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
                ChromeSharedPreferences.getInstance()
                        .readInt(ChromePreferenceKeys.TAB_PERSISTENCE_ACTIVE_TAB_CACHE_VERSION, 0));

        mExecutor.runAll();
        assertFalse(getCacheFile(false).exists());
        assertNull(cache.getPreLoadedActiveTabOrLoad(/* incognito= */ false));
    }
}
