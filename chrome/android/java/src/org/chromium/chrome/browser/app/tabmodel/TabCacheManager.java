// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.tabmodel;

import static org.chromium.base.ThreadUtils.assertOnUiThread;

import android.content.Context;
import android.util.ArrayMap;

import org.chromium.base.ContextUtils;
import org.chromium.base.PathUtils;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.base.task.SequencedTaskRunner;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileSharedPreferences;
import org.chromium.chrome.browser.profiles.ProfileTokenUtils;
import org.chromium.chrome.browser.profiles.proto.ProfileTokenProtos.ProfileToken;
import org.chromium.chrome.browser.session_crypto.SessionStateCryptor;

import java.io.File;

/**
 * Manager and entry point for {@link TabCache} storage scopes.
 *
 * <p>Follows a 3-tier architecture:
 *
 * <ul>
 *   <li><b>Tier 1 (Storage Partition Scope - {@link TabCacheDirScope}):</b> Encapsulates the
 *       underlying directory on disk, {@link SharedPreferencesManager}, {@link
 *       SequencedTaskRunner}, and atomic clear invalidation counter for a storage partition.
 *   <li><b>Tier 2 (Manager - {@link TabCacheManager}):</b> Manages the global registry of shared
 *       {@link TabCacheDirScope} instances keyed by scope and serves as the factory for
 *       constructing {@link TabCache} instances.
 *   <li><b>Tier 3 (Storage Engine - {@link TabCache}):</b> The lightweight instance-level caching
 *       engine that handles asynchronous FlatBuffer serialization, zero-copy mmap deserialization,
 *       optional encryption via {@link SessionStateCryptor}, and preloading.
 * </ul>
 */
@NullMarked
public class TabCacheManager {
    private static final ArrayMap<String, TabCacheDirScope> sDirScopes = new ArrayMap<>();

    private TabCacheManager() {}

    /**
     * Creates a {@link TabCache} instance with the given tag.
     *
     * @param tag The tag used as the cache directory and side-store name.
     * @param sessionStateCryptor The {@link SessionStateCryptor} used to encrypt incognito tab
     *     states, or null for unencrypted storage.
     * @return A new {@link TabCache} instance.
     */
    public static TabCache create(String tag, @Nullable SessionStateCryptor sessionStateCryptor) {
        assertOnUiThread();
        return new TabCache(getOrCreateDirScope(tag), sessionStateCryptor);
    }

    /**
     * Creates a {@link TabCache} instance partitioned by the given regular profile and base tag.
     *
     * @param profileToken The token of the regular profile.
     * @param tag The base tag for the cache directory and side-store name.
     * @param sessionStateCryptor The {@link SessionStateCryptor} used to encrypt incognito tab
     *     states, or null for unencrypted storage.
     * @return A new {@link TabCache} instance.
     */
    public static TabCache createForProfile(
            ProfileToken profileToken,
            String tag,
            @Nullable SessionStateCryptor sessionStateCryptor) {
        assertOnUiThread();
        return new TabCache(getOrCreateDirScopeForProfile(profileToken, tag), sessionStateCryptor);
    }

    /* package */ static TabCacheDirScope getOrCreateDirScope(String tag) {
        assertOnUiThread();
        TabCacheDirScope scope = sDirScopes.get(tag);
        if (scope == null) {
            // TODO(crbug.com/581917375): Remove this legacy path once BackgroundTabPool is
            // migrated to ProfileToken.
            SharedPreferencesManager sharedPreferences = SharedPreferencesManager.getSideStore(tag);
            scope = new TabCacheDirScope(tag, getLegacyCacheDirectory(tag), sharedPreferences);
            sDirScopes.put(tag, scope);
        }
        return scope;
    }

    /* package */ static TabCacheDirScope getOrCreateDirScopeForProfile(
            ProfileToken profileToken, String tag) {
        assertOnUiThread();
        ProfileTokenUtils.checkRegularProfileToken(profileToken);
        boolean useLegacyDir = usesLegacyDirectory(profileToken);
        String scopeKey = useLegacyDir ? tag : profileToken.getRelativePath() + "/" + tag;
        TabCacheDirScope scope = sDirScopes.get(scopeKey);
        if (scope == null) {
            SharedPreferencesManager sharedPreferences =
                    ProfileSharedPreferences.getSideStoreForProfileToken(profileToken, tag);
            File cacheDirectory =
                    useLegacyDir
                            ? getLegacyCacheDirectory(tag)
                            : getSecondaryProfileCacheDirectory(profileToken, tag);
            scope = new TabCacheDirScope(tag, cacheDirectory, sharedPreferences);
            sDirScopes.put(scopeKey, scope);
        }
        return scope;
    }

    /** Resets all cached scopes and clears all directories for testing. */
    public static void resetForTesting() {
        assertOnUiThread();
        for (int i = 0; i < sDirScopes.size(); i++) {
            sDirScopes.valueAt(i).clearAll();
        }
        sDirScopes.clear();
    }

    private static boolean usesLegacyDirectory(ProfileToken profileToken) {
        return ProfileManager.DEFAULT_PROFILE_BASE_NAME.equals(profileToken.getRelativePath())
                || !ChromeFeatureList.sAndroidMultiprofile.isEnabled();
    }

    private static File getLegacyCacheDirectory(String tag) {
        return ContextUtils.getApplicationContext().getDir(tag, Context.MODE_PRIVATE);
    }

    private static File getSecondaryProfileCacheDirectory(ProfileToken profileToken, String tag) {
        File profileDir = new File(PathUtils.getDataDirectory(), profileToken.getRelativePath());
        return new File(profileDir, tag);
    }
}
