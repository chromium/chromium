// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.adaptive;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.prefs.PrefChangeRegistrar;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;

/**
 * A utility class for handling adaptive toolbar customization user settings used by {@link
 * AdaptiveToolbarButtonController}.
 *
 * <p>The settings are stored in the prefs of each regular profile. Off-the-record profiles read and
 * write the settings of their original profile, as they did when the settings were app-wide
 * SharedPreferences.
 */
@NullMarked
public class AdaptiveToolbarPrefs {
    /**
     * Returns whether the customization preference toggle is enabled. Returns true if no value has
     * been set. The value returned is orthogonal to whether the corresponding feature flag is
     * enabled.
     *
     * @param profile The {@link Profile} whose setting is read.
     */
    public static boolean isCustomizationPreferenceEnabled(Profile profile) {
        return UserPrefs.get(profile.getOriginalProfile())
                .getBoolean(Pref.ADAPTIVE_TOOLBAR_CUSTOMIZATION_ENABLED);
    }

    /**
     * Sets customization setting enabled or not.
     *
     * @param profile The {@link Profile} whose setting is written.
     * @param enabled Whether the customization should be enabled.
     */
    public static void saveToolbarSettingsToggleState(Profile profile, boolean enabled) {
        UserPrefs.get(profile.getOriginalProfile())
                .setBoolean(Pref.ADAPTIVE_TOOLBAR_CUSTOMIZATION_ENABLED, enabled);
    }

    /**
     * The current customization setting, reflecting either the user setting or the default if the
     * user has not explicitly set a preference.
     *
     * @param profile The {@link Profile} whose setting is read.
     * @return The current customization setting. See {@link AdaptiveToolbarButtonVariant}.
     */
    public static @AdaptiveToolbarButtonVariant int getCustomizationSetting(Profile profile) {
        return UserPrefs.get(profile.getOriginalProfile())
                .getInteger(Pref.ADAPTIVE_TOOLBAR_CUSTOMIZATION_SETTING);
    }

    /**
     * Set customization setting.
     *
     * @param profile The {@link Profile} whose setting is written.
     * @param settings The {@link AdaptiveToolbarButtonVariant} for this Preference.
     */
    public static void saveToolbarButtonManualOverride(
            Profile profile, @AdaptiveToolbarButtonVariant int settings) {
        UserPrefs.get(profile.getOriginalProfile())
                .setInteger(Pref.ADAPTIVE_TOOLBAR_CUSTOMIZATION_SETTING, settings);
    }

    /**
     * Starts observing the settings for {@code profile}. Off-the-record profiles observe the
     * settings of their original profile.
     *
     * @param profile The {@link Profile} whose settings are observed.
     * @param observer Called when either setting changes.
     * @return The {@link PrefChangeRegistrar} holding the observer. The caller must destroy it.
     */
    public static PrefChangeRegistrar observe(Profile profile, Runnable observer) {
        PrefService prefs = UserPrefs.get(profile.getOriginalProfile());
        PrefChangeRegistrar registrar = prefs.createPrefChangeRegistrar();
        registrar.addObserver(Pref.ADAPTIVE_TOOLBAR_CUSTOMIZATION_ENABLED, observer::run);
        registrar.addObserver(Pref.ADAPTIVE_TOOLBAR_CUSTOMIZATION_SETTING, observer::run);
        return registrar;
    }

    /**
     * Returns a fake {@link PrefService} for tests, with the settings set to their registered
     * default values, which {@link PrefService#createForTesting()} doesn't know about.
     */
    public static PrefService createPrefServiceForTesting() {
        PrefService prefs = PrefService.createForTesting();
        prefs.setBoolean(Pref.ADAPTIVE_TOOLBAR_CUSTOMIZATION_ENABLED, true);
        prefs.setInteger(
                Pref.ADAPTIVE_TOOLBAR_CUSTOMIZATION_SETTING, AdaptiveToolbarButtonVariant.AUTO);
        return prefs;
    }
}
