// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.tabmodel;

import static org.chromium.base.ThreadUtils.assertOnUiThread;

import org.chromium.base.Callback;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.preferences.ProfilePreferenceKeys;
import org.chromium.chrome.browser.profiles.ProfileSharedPreferences;
import org.chromium.chrome.browser.profiles.proto.ProfileTokenProtos.ProfileToken;
import org.chromium.chrome.browser.session_crypto.SessionStateCryptor;
import org.chromium.chrome.browser.tab.StorageLoadedData.LoadedTabState;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;

/**
 * Responsible for caching the active tab's state by coordinating window active-tab tracking and
 * delegating disk/FlatBuffer persistence to {@link TabCache}.
 *
 * <p>Note: ActiveTabCache cannot depend on native {@code Profile} since it is meant to be available
 * pre-native. Instead, it is partitioned per regular {@link ProfileToken}, per window ({@code
 * windowTag}), and per model type ({@code isIncognito} boolean) using {@link TabCacheKey} with
 * {@link SessionStateCryptor} providing incognito encryption. Do NOT introduce dependencies on
 * {@code Profile}.
 */
@NullMarked
public class ActiveTabCache {
    public static final String CACHE_TAG = "active_tabs";

    /** Creates an instance of {@link ActiveTabCache}. */
    @FunctionalInterface
    public interface Factory {
        /**
         * @param profileToken The token of the regular profile.
         * @param windowTag The tag for the window being tracked.
         * @param selector The selector associated with the window.
         * @param sessionStateCryptor The {@link SessionStateCryptor} for the store.
         */
        ActiveTabCache build(
                ProfileToken profileToken,
                String windowTag,
                TabModelSelector selector,
                @Nullable SessionStateCryptor sessionStateCryptor);
    }

    private final Callback<@Nullable Tab> mOnRegularActiveTabChanged =
            (tab) -> onActiveTabChanged(false, tab);
    private final Callback<@Nullable Tab> mOnIncognitoActiveTabChanged =
            (tab) -> onActiveTabChanged(true, tab);

    private final TabModelSelector mTabModelSelector;
    private final @Nullable SessionStateCryptor mSessionStateCryptor;

    private final TabCacheKey mRegularTabCacheKey;
    private final TabCacheKey mIncognitoTabCacheKey;
    private final TabCache mTabCache;

    /**
     * @param profileToken The token of the regular profile.
     * @param windowTag The tag for the window being tracked.
     * @param selector The {@link TabModelSelector} to track.
     * @param sessionStateCryptor The {@link SessionStateCryptor} used to encrypt the incognito
     *     file.
     */
    public ActiveTabCache(
            ProfileToken profileToken,
            String windowTag,
            TabModelSelector selector,
            @Nullable SessionStateCryptor sessionStateCryptor) {
        assertOnUiThread();
        mTabModelSelector = selector;
        mSessionStateCryptor = sessionStateCryptor;
        mRegularTabCacheKey = new TabCacheKey(windowTag, /* isIncognito= */ false);
        mIncognitoTabCacheKey = new TabCacheKey(windowTag, /* isIncognito= */ true);
        mTabCache = TabCacheManager.createForProfile(profileToken, CACHE_TAG, sessionStateCryptor);

        SharedPreferencesManager prefs = ProfileSharedPreferences.getForProfileToken(profileToken);
        if (prefs.readInt(ProfilePreferenceKeys.TAB_PERSISTENCE_ACTIVE_TAB_CACHE_VERSION, 0)
                != PersistentStoreMigrationManagerImpl.MANAGER_VERSION) {
            mTabCache.clearAll();
            prefs.writeInt(
                    ProfilePreferenceKeys.TAB_PERSISTENCE_ACTIVE_TAB_CACHE_VERSION,
                    PersistentStoreMigrationManagerImpl.MANAGER_VERSION);
        }

        if (sessionStateCryptor == null) {
            clearActiveTab(/* incognito= */ true);
        }

        mTabCache.preloadTab(mRegularTabCacheKey);
        if (sessionStateCryptor != null) {
            mTabCache.preloadTab(mIncognitoTabCacheKey);
        }
    }

    /**
     * Saves the active tab's state.
     *
     * @param tab The active tab whose state is being saved.
     */
    public void saveActiveTab(Tab tab) {
        assertOnUiThread();
        boolean isOffTheRecord = tab.isOffTheRecord();
        assert !isOffTheRecord || mSessionStateCryptor != null;

        TabCacheKey key = isOffTheRecord ? mIncognitoTabCacheKey : mRegularTabCacheKey;
        mTabCache.saveTab(key, tab);
    }

    /**
     * Restores the active tab from the cache. If it doesn't exist or failed to restore, return
     * null.
     *
     * @param incognito Whether to restore the incognito active tab.
     */
    public @Nullable LoadedTabState getPreLoadedActiveTabOrLoad(boolean incognito) {
        assertOnUiThread();
        TabCacheKey key = incognito ? mIncognitoTabCacheKey : mRegularTabCacheKey;
        return mTabCache.getPreLoadedTabOrLoad(key);
    }

    public void startTracking(boolean incognito) {
        assertOnUiThread();
        mTabCache.cancelAllTasks();

        TabModel model = mTabModelSelector.getModel(incognito);

        NullableObservableSupplier<Tab> currentTabSupplier = model.getCurrentTabSupplier();
        Callback<@Nullable Tab> onActiveTabChanged = getActiveTabChangedCallback(incognito);

        currentTabSupplier.addSyncObserverAndCallIfNonNull(onActiveTabChanged);
    }

    public void stopTracking(boolean incognito) {
        assertOnUiThread();
        TabModel model = mTabModelSelector.getModel(incognito);
        NullableObservableSupplier<Tab> currentTabSupplier = model.getCurrentTabSupplier();
        currentTabSupplier.removeObserver(getActiveTabChangedCallback(incognito));
    }

    /**
     * Clears the active tab cache for the given incognito state.
     *
     * @param incognito Whether to clear the incognito or regular active tab.
     */
    public void clearActiveTab(boolean incognito) {
        assertOnUiThread();
        TabCacheKey key = incognito ? mIncognitoTabCacheKey : mRegularTabCacheKey;
        mTabCache.clear(key);
    }

    /** Clears all active tab cache for the current window. */
    public void clearCurrentWindow() {
        clearActiveTab(false);
        clearActiveTab(true);
    }

    /**
     * Cleans up the active tab cache for the given profile and window tag.
     *
     * @param profileToken The token of the regular profile.
     * @param windowTag The window tag to clean up.
     */
    public static void cleanupWindow(ProfileToken profileToken, String windowTag) {
        TabCache.cleanupForProfile(
                profileToken, CACHE_TAG, new TabCacheKey(windowTag, /* isIncognito= */ false));
        TabCache.cleanupForProfile(
                profileToken, CACHE_TAG, new TabCacheKey(windowTag, /* isIncognito= */ true));
    }

    /**
     * Clears all active tab cache global state for the given profile.
     *
     * @param profileToken The token of the regular profile.
     */
    public static void clearGlobalState(ProfileToken profileToken) {
        assertOnUiThread();
        TabCache.clearGlobalStateForProfile(profileToken, CACHE_TAG);
    }

    private void onActiveTabChanged(boolean isModelOtr, @Nullable Tab tab) {
        if (tab != null) {
            saveActiveTab(tab);
        } else if (mTabModelSelector.getModel(isModelOtr).getCount() == 0) {
            clearActiveTab(isModelOtr);
        }
    }

    private Callback<@Nullable Tab> getActiveTabChangedCallback(boolean incognito) {
        return incognito ? mOnIncognitoActiveTabChanged : mOnRegularActiveTabChanged;
    }
}
