// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.settings.search;

import org.chromium.base.ThreadUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileKeyedMap;
import org.chromium.chrome.browser.profiles.ProfileKeyedMap.ProfileSelection;
import org.chromium.components.browser_ui.settings.search.SettingsIndexData;

/** Holds {@link SettingsIndexData} instances scoped per {@link Profile}. */
@NullMarked
public final class SettingsIndexDataHolder {
    private static final ProfileKeyedMap<SettingsIndexData> sProfileMap =
            new ProfileKeyedMap<>(
                    ProfileSelection.REDIRECTED_TO_ORIGINAL,
                    ProfileKeyedMap.noRequiredCleanupAction());

    private SettingsIndexDataHolder() {}

    /**
     * Returns the {@link SettingsIndexData} for {@code profile}, creating one if it does not yet
     * exist.
     */
    public static SettingsIndexData getForProfile(Profile profile) {
        ThreadUtils.assertOnUiThread();
        return sProfileMap.getForProfile(profile, _ -> new SettingsIndexData());
    }

    /** Removes the {@link SettingsIndexData} associated with {@code profile}, if any. */
    public static void resetForProfile(Profile profile) {
        ThreadUtils.assertOnUiThread();
        var _ = sProfileMap.removeForProfile(profile);
    }

    /** Removes all {@link SettingsIndexData} entries across all profiles for testing. */
    public static void resetForTesting() {
        ThreadUtils.assertOnUiThread();
        sProfileMap.destroy();
    }
}
