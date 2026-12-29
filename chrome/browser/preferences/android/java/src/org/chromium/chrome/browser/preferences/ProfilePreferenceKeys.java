// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.preferences;

import org.chromium.base.shared_preferences.KeyPrefix;
import org.chromium.base.shared_preferences.PreferenceKeyRegistry;
import org.chromium.build.BuildConfig;
import org.chromium.build.annotations.CheckDiscard;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.Collections;
import java.util.List;

/**
 * Contains String and {@link KeyPrefix} constants for per-profile SharedPreferences keys accessed
 * via {@code ProfileSharedPreferences}.
 *
 * <p>New keys must follow the format {@code "Chrome.[Feature].[Key]"} and be added to {@link
 * #getKeysInUse()}. Existing legacy-format keys and prefixes moved from {@link
 * ChromePreferenceKeys#getLegacyKeysInUse()} or {@link
 * ChromePreferenceKeys#getLegacyPrefixesInUse()} belong in {@link #getLegacyKeysInUse()} or {@link
 * #getLegacyPrefixesInUse()}. Every legacy-format entry must also be listed in the OWNERS-gated
 * {@code LegacyChromePreferenceKeys} allowlist, which is enforced by ChromePreferenceKeysTest.
 */
@NullMarked
public final class ProfilePreferenceKeys {
    /**
     * Saved {@code BottomBarConfigUtils.DefaultPinState} for AndroidBottomBar experiment users
     * (both their saved default_user_enabled value and whether they saw the onboarding flow).
     * Stored in SharedPreferences because bottom bar visibility is read before native loads, and
     * kept defaults must outlive Feature Engagement's 360-day storage window.
     */
    public static final String BOTTOM_BAR_DEFAULT_PIN_STATE = "Chrome.BottomBar.DefaultPinState";

    /**
     * Whether the bottom bar is enabled by the user. Stored in SharedPreferences because bottom bar
     * visibility is read before native loads.
     */
    public static final String BOTTOM_BAR_ENABLED = "Chrome.BottomBar.Enabled";

    /** The version of the ActiveTabCache. */
    public static final String TAB_PERSISTENCE_ACTIVE_TAB_CACHE_VERSION =
            "Chrome.TabPersistence.ActiveTabCacheVersion";

    /** Represents the current authoritative store type for a given window. */
    public static final KeyPrefix TAB_PERSISTENCE_CURRENT_AUTHORITATIVE_STORE =
            new KeyPrefix("Chrome.TabPersistence.CurrentAuthoritativeStore.*");

    /** Represents a persistent store that has fully written all tab state for a given window. */
    public static final KeyPrefix TAB_PERSISTENCE_SHADOW_WRITTEN_STORE =
            new KeyPrefix("Chrome.TabPersistence.ShadowWrittenStore.*");

    /** The version of the PersistentStoreManager. */
    public static final String TAB_PERSISTENCE_STORE_MANAGER_VERSION =
            "Chrome.TabPersistence.StoreManagerVersion";

    /** KeyPrefix for tab store metrics stored in SharedPreferences. */
    public static final KeyPrefix TAB_STORE_METRICS =
            new KeyPrefix("Chrome.TabModel.TabStoreMetrics.*");

    public static final @Nullable PreferenceKeyRegistry REGISTRY =
            BuildConfig.ENABLE_ASSERTS
                    ? new PreferenceKeyRegistry(
                            "profile_shared_preferences",
                            getKeysInUse(),
                            getLegacyKeysInUse(),
                            getLegacyPrefixesInUse())
                    : null;

    /**
     * Stores the user preference for displaying vertical tabs. Moved 12/2026 from {@link
     * ChromePreferenceKeys}.
     */
    public static final String VERTICAL_TABS_ENABLED = "Chrome.VerticalTabs.Enabled";

    /** Returns the modern {@code "Chrome.[Feature].[Key]"} keys and prefixes in use. */
    @CheckDiscard("Validation is performed in tests and in debug builds.")
    static List<String> getKeysInUse() {
        return List.of(
                BOTTOM_BAR_DEFAULT_PIN_STATE,
                BOTTOM_BAR_ENABLED,
                TAB_PERSISTENCE_ACTIVE_TAB_CACHE_VERSION,
                TAB_PERSISTENCE_CURRENT_AUTHORITATIVE_STORE.pattern(),
                TAB_PERSISTENCE_SHADOW_WRITTEN_STORE.pattern(),
                TAB_PERSISTENCE_STORE_MANAGER_VERSION,
                TAB_STORE_METRICS.pattern(),
                VERTICAL_TABS_ENABLED);
    }

    /** Returns legacy-format per-profile keys migrated from {@link ChromePreferenceKeys}. */
    @CheckDiscard("Validation is performed in tests and in debug builds.")
    static List<String> getLegacyKeysInUse() {
        return Collections.emptyList();
    }

    /**
     * Returns legacy-format per-profile key prefixes migrated from {@link ChromePreferenceKeys}.
     */
    @CheckDiscard("Validation is performed in tests and in debug builds.")
    static List<KeyPrefix> getLegacyPrefixesInUse() {
        return Collections.emptyList();
    }

    private ProfilePreferenceKeys() {}
}
