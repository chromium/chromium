// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.tabmodel;

import static org.chromium.base.ThreadUtils.assertOnUiThread;
import static org.chromium.chrome.browser.tab.Tab.INVALID_TAB_ID;

import android.util.ArrayMap;
import android.util.ArraySet;

import org.chromium.base.StrictModeContext;
import org.chromium.base.shared_preferences.KeyPrefix;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.proto.ProfileTokenProtos.ProfileToken;
import org.chromium.chrome.browser.session_crypto.SessionStateCryptor;
import org.chromium.chrome.browser.tab.StorageLoadedData.LoadedTabState;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TabState;
import org.chromium.chrome.browser.tab.TabStateExtractor;
import org.chromium.chrome.browser.tabpersistence.TabStateFileManager;

import java.io.File;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.Callable;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.FutureTask;

/**
 * Pure multi-tab FlatBuffer storage engine. Manages asynchronous FlatBuffer serialization,
 * zero-copy mmap deserialization, SessionStateCryptor incognito encryption, and multi-key
 * preloading. Has zero dependency on TabModelSelector or UI observables.
 *
 * <p>Storage is partitioned per tag or regular {@link ProfileToken} and base tag (managed by {@link
 * TabCacheDirScope}) and regular/incognito state via {@link TabCacheKey} and {@link
 * SessionStateCryptor}.
 */
@NullMarked
public class TabCache {
    private static final KeyPrefix KEY_PREFIX =
            new KeyPrefix(TabStateFileManager.FLATBUFFER_PREFIX + "*");

    private final TabCacheDirScope mDirScope;
    private final @Nullable SessionStateCryptor mSessionStateCryptor;
    private final ArrayMap<TabCacheKey, FutureTask<@Nullable LoadedTabState>> mPreloadTasks =
            new ArrayMap<>();

    /**
     * Package-private constructor. Use {@link TabCacheManager#create(String, SessionStateCryptor)}
     * or {@link TabCacheManager#createForProfile(ProfileToken, String, SessionStateCryptor)} to
     * instantiate.
     *
     * @param dirScope The directory scope managing storage and tasks for this cache.
     * @param sessionStateCryptor The {@link SessionStateCryptor} used to encrypt incognito tab
     *     state files.
     */
    /* package */ TabCache(
            TabCacheDirScope dirScope, @Nullable SessionStateCryptor sessionStateCryptor) {
        assertOnUiThread();
        mDirScope = dirScope;
        mSessionStateCryptor = sessionStateCryptor;
    }

    /**
     * Returns a set of all tab IDs currently tracked in this {@link TabCache}'s SharedPreferences.
     *
     * @return A {@link Set} of {@link TabId} integers.
     */
    public Set<@TabId Integer> getAllTabIds() {
        assertOnUiThread();
        Map<String, Integer> allPrefs =
                mDirScope.getSharedPreferences().readIntsWithPrefix(KEY_PREFIX);
        ArraySet<@TabId Integer> tabIds = new ArraySet<>(allPrefs.size());
        for (@TabId int tabId : allPrefs.values()) {
            assert tabId != Tab.INVALID_TAB_ID : "TabCache pref must not contain INVALID_TAB_ID.";
            tabIds.add(tabId);
        }
        return tabIds;
    }

    /** Returns the tag used for this cache instance. */
    public String getTag() {
        return mDirScope.getTag();
    }

    /** Returns the directory scope associated with this cache instance. */
    /* package */ TabCacheDirScope getDirScope() {
        return mDirScope;
    }

    /**
     * Saves the tab state for a given cache key.
     *
     * @param key The {@link TabCacheKey} to save the tab state for.
     * @param tab The tab whose state is being saved.
     */
    public void saveTab(TabCacheKey key, Tab tab) {
        assertOnUiThread();
        saveTabState(key, tab.getId(), TabStateExtractor.from(tab));
    }

    /**
     * Saves the tab state for a given cache key.
     *
     * @param key The {@link TabCacheKey} to save the tab state for.
     * @param tabId The ID of the tab whose state is being saved.
     * @param tabState The state of the tab being saved.
     */
    public void saveTabState(TabCacheKey key, @TabId int tabId, @Nullable TabState tabState) {
        assertOnUiThread();
        cancelTask(key);

        boolean isOffTheRecord = key.isIncognito();
        assert !isOffTheRecord || mSessionStateCryptor != null;

        String fileName = key.getFileName();
        if (tabState == null || tabState.contentsState == null) {
            mDirScope.deleteFileAndPref(fileName);
            return;
        }

        mDirScope.getSharedPreferences().writeInt(fileName, tabId);
        if (isOffTheRecord && mSessionStateCryptor != null) {
            mSessionStateCryptor.ensureGcmKey();
        }
        int currClearCount = mDirScope.getClearCounter().get();
        mDirScope
                .getTaskRunner()
                .execute(
                        () -> {
                            if (currClearCount != mDirScope.getClearCounter().get()) return;

                            File file = new File(mDirScope.getOrCreateCacheDirectory(), fileName);
                            TabStateFileManager.saveStateInternal(
                                    file, tabState, isOffTheRecord, mSessionStateCryptor);
                        });
    }

    /**
     * Preloads the tab state for a given key on a background thread.
     *
     * @param key The key to preload.
     */
    public void preloadTab(TabCacheKey key) {
        assertOnUiThread();
        if (key.isIncognito() && mSessionStateCryptor == null) {
            return;
        }
        if (mPreloadTasks.containsKey(key)) {
            return;
        }

        Callable<@Nullable LoadedTabState> callable = () -> restoreTab(key);
        FutureTask<@Nullable LoadedTabState> task = new FutureTask<>(callable);
        mPreloadTasks.put(key, task);
        mDirScope.getTaskRunner().execute(task);
    }

    /**
     * Gets the preloaded tab state for a given key, or loads it immediately if not preloaded.
     *
     * @param key The key to get or load.
     * @return The loaded tab state, or null if loading failed.
     */
    public @Nullable LoadedTabState getPreLoadedTabOrLoad(TabCacheKey key) {
        assertOnUiThread();
        FutureTask<@Nullable LoadedTabState> task = mPreloadTasks.remove(key);
        if (task != null && !task.isCancelled()) {
            try {
                if (!task.isDone()) {
                    // Run inline if a background worker has not started the task yet, so the UI
                    // thread does not wait behind unrelated queued tasks. FutureTask.run() is a
                    // no-op if a worker has already started it.
                    try (StrictModeContext ignored = StrictModeContext.allowDiskReads()) {
                        task.run();
                    }
                }
                return task.get();
            } catch (ExecutionException | InterruptedException e) {
                // Ignore and attempt to restore on the UI thread.
            }
        }
        try (StrictModeContext ignored = StrictModeContext.allowDiskReads()) {
            return restoreTab(key);
        }
    }

    private @Nullable LoadedTabState restoreTab(TabCacheKey key) {
        boolean incognito = key.isIncognito();
        assert !incognito || mSessionStateCryptor != null;

        String fileName = key.getFileName();
        File file = new File(mDirScope.getCacheDirectory(), fileName);
        if (!file.exists()) return null;

        @TabId int tabId = mDirScope.getSharedPreferences().readInt(fileName, INVALID_TAB_ID);
        if (tabId == INVALID_TAB_ID) return null;

        TabState tabState =
                TabStateFileManager.restoreTabStateInternal(
                        file, /* isEncrypted= */ incognito, mSessionStateCryptor);
        if (tabState == null) return null;

        return new LoadedTabState(tabId, tabState);
    }

    /**
     * Clears the tab cache for the given key.
     *
     * @param key The key to clear.
     */
    public void clear(TabCacheKey key) {
        assertOnUiThread();
        cancelTask(key);
        mDirScope.deleteFileAndPref(key.getFileName());
    }

    /** Clears all pending preloading tasks. */
    public void cancelAllTasks() {
        assertOnUiThread();
        for (FutureTask<@Nullable LoadedTabState> task : mPreloadTasks.values()) {
            task.cancel(/* mayInterruptIfRunning= */ false);
        }
        mPreloadTasks.clear();
    }

    private void cancelTask(TabCacheKey key) {
        FutureTask<@Nullable LoadedTabState> task = mPreloadTasks.remove(key);
        if (task != null) {
            task.cancel(/* mayInterruptIfRunning= */ false);
        }
    }

    /** Clears all cached tabs and files for this TabCache instance. */
    public void clearAll() {
        assertOnUiThread();
        cancelAllTasks();
        mDirScope.clearAll();
    }

    /**
     * Static cleanup for a specific cache key.
     *
     * @param tag The tag used as the cache directory and SharedPreferences name.
     * @param key The cache key to clean up.
     */
    public static void cleanup(String tag, TabCacheKey key) {
        assertOnUiThread();
        TabCacheManager.getOrCreateDirScope(tag).deleteFileAndPref(key.getFileName());
    }

    /**
     * Clears all tab cache state for the given tag.
     *
     * @param tag The tag used as the cache directory and SharedPreferences name.
     */
    public static void clearGlobalState(String tag) {
        assertOnUiThread();
        TabCacheManager.getOrCreateDirScope(tag).clearAll();
    }

    /**
     * Cleans up the cached tab state for a specific profile and cache key.
     *
     * @param profileToken The token of the regular profile.
     * @param tag The base tag for the cache directory and side-store name.
     * @param key The cache key to clean up.
     */
    public static void cleanupForProfile(ProfileToken profileToken, String tag, TabCacheKey key) {
        assertOnUiThread();
        TabCacheManager.getOrCreateDirScopeForProfile(profileToken, tag)
                .deleteFileAndPref(key.getFileName());
    }

    /**
     * Clears all tab cache state for the given profile and tag.
     *
     * @param profileToken The token of the regular profile.
     * @param tag The base tag for the cache directory and side-store name.
     */
    public static void clearGlobalStateForProfile(ProfileToken profileToken, String tag) {
        assertOnUiThread();
        TabCacheManager.getOrCreateDirScopeForProfile(profileToken, tag).clearAll();
    }
}
