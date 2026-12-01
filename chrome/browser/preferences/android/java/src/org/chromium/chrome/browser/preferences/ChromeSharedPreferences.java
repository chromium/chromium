// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.preferences;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;

import org.chromium.base.shared_preferences.PreferenceKeyRegistry;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.build.BuildConfig;
import org.chromium.build.annotations.CheckDiscard;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.build.annotations.OptimizeAsNonNull;

import java.util.Set;

@JNINamespace("android::shared_preferences")
@NullMarked
public class ChromeSharedPreferences {
    public static final @Nullable PreferenceKeyRegistry REGISTRY =
            (BuildConfig.ENABLE_ASSERTS
                    ? new PreferenceKeyRegistry(
                            "chrome",
                            ChromePreferenceKeys.getKeysInUse(),
                            ChromePreferenceKeys.getLegacyKeysInUse(),
                            ChromePreferenceKeys.getLegacyPrefixesInUse())
                    : null);

    /**
     * @return The //base SharedPreferencesManager singleton.
     */
    @OptimizeAsNonNull
    @CalledByNative
    public static SharedPreferencesManager getInstance() {
        return SharedPreferencesManager.getInstanceForRegistry(REGISTRY);
    }

    /**
     * Returns a {@link SharedPreferencesManager} for a global side-store file in {@code //chrome}:
     * a dedicated file owned by a single feature (see {@link
     * SharedPreferencesManager#getSideStore(String)}).
     *
     * <p>{@code fileName} must be listed in {@link #getGlobalSideStoreFileNames()} (checked in
     * debug builds). Per-profile side stores must use {@code
     * ProfileSharedPreferences.getSideStore()} instead.
     */
    public static SharedPreferencesManager getSideStore(String fileName) {
        assert getGlobalSideStoreFileNames().contains(fileName)
                : "\""
                        + fileName
                        + "\" is not an audited global side store. Add it to"
                        + " ChromeSharedPreferences.getGlobalSideStoreFileNames() if it only holds"
                        + " browser-global data, or use ProfileSharedPreferences.getSideStore() for"
                        + " per-profile data.";
        return SharedPreferencesManager.getSideStore(fileName);
    }

    /**
     * Returns the side-store files that have been audited as holding only browser-global (not
     * per-profile) data, and so may be opened with {@link #getSideStore(String)}.
     */
    @CheckDiscard("Validation is performed in tests and in debug builds.")
    static Set<String> getGlobalSideStoreFileNames() {
        return Set.of(
                // OmahaPrefUtils, ExponentialBackoffScheduler.
                "com.google.android.apps.chrome.omaha",
                // RequestThrottler.
                "customtabs_client_bans",
                // InstalledWebappDataRegister.
                "trusted_web_activity_client_apps",
                // WebappRegistry.
                "webapp_registry");
    }
}
