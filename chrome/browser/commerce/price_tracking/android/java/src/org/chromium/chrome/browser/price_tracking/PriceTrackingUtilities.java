// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.price_tracking;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.prefs.PrefChangeRegistrar;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;

/**
 * Utility class for price tracking. The settings are kept in the prefs of the original profile, so
 * off-the-record profiles share them, as they did when they were app-wide SharedPreferences.
 */
@NullMarked
public class PriceTrackingUtilities {
    /**
     * Starts observing the track prices on tabs setting of {@code profile}. Off-the-record profiles
     * observe the setting of their original profile.
     *
     * @param profile The {@link Profile} whose setting is observed.
     * @param observer Called when the setting changes.
     * @return The {@link PrefChangeRegistrar} holding the observer. The caller must destroy it.
     */
    public static PrefChangeRegistrar observeTrackPricesOnTabs(Profile profile, Runnable observer) {
        PrefChangeRegistrar registrar =
                UserPrefs.get(profile.getOriginalProfile()).createPrefChangeRegistrar();
        registrar.addObserver(Pref.PRICE_TRACKING_TRACK_PRICES_ON_TABS, observer::run);
        return registrar;
    }

    /** Update the pref when users turn on/off the feature tracking prices on tabs. */
    public static void setTrackPricesOnTabsEnabled(Profile profile, boolean enabled) {
        UserPrefs.get(profile.getOriginalProfile())
                .setBoolean(Pref.PRICE_TRACKING_TRACK_PRICES_ON_TABS, enabled);
    }

    /**
     * @return Whether the track prices on tabs is turned on by users.
     */
    public static boolean isTrackPricesOnTabsEnabled(Profile profile) {
        // The pref defaults to true, which matches the previous default of
        // isPriceAnnotationsEnabled() whenever price annotations are eligible.
        return PriceTrackingFeatures.isPriceAnnotationsEligible(profile)
                && UserPrefs.get(profile.getOriginalProfile())
                        .getBoolean(Pref.PRICE_TRACKING_TRACK_PRICES_ON_TABS);
    }

    /** Forbid showing the PriceWelcomeMessageCard any more. */
    public static void disablePriceWelcomeMessageCard(Profile profile) {
        UserPrefs.get(profile.getOriginalProfile())
                .setBoolean(Pref.PRICE_TRACKING_PRICE_WELCOME_MESSAGE_CARD_ENABLED, false);
    }

    /**
     * @return Whether the PriceWelcomeMessageCard is enabled.
     */
    public static boolean isPriceWelcomeMessageCardEnabled(Profile profile) {
        // The pref defaults to true, which matches the previous default of
        // isPriceAnnotationsEnabled() whenever price annotations are eligible.
        return PriceTrackingFeatures.isPriceAnnotationsEligible(profile)
                && UserPrefs.get(profile.getOriginalProfile())
                        .getBoolean(Pref.PRICE_TRACKING_PRICE_WELCOME_MESSAGE_CARD_ENABLED);
    }

    /**
     * Increase the show count of PriceWelcomeMessageCard every time it shows in the tab switcher.
     */
    public static void increasePriceWelcomeMessageCardShowCount(Profile profile) {
        UserPrefs.get(profile.getOriginalProfile())
                .setInteger(
                        Pref.PRICE_TRACKING_PRICE_WELCOME_MESSAGE_CARD_SHOW_COUNT,
                        getPriceWelcomeMessageCardShowCount(profile) + 1);
    }

    /**
     * @return The show count of PriceWelcomeMessageCard.
     */
    public static int getPriceWelcomeMessageCardShowCount(Profile profile) {
        return UserPrefs.get(profile.getOriginalProfile())
                .getInteger(Pref.PRICE_TRACKING_PRICE_WELCOME_MESSAGE_CARD_SHOW_COUNT);
    }

    /**
     * Returns a fake {@link PrefService} for tests, with the price tracking settings set to their
     * registered default values, which {@link PrefService#createForTesting()} doesn't know about.
     */
    public static PrefService createPrefServiceForTesting() {
        PrefService prefs = PrefService.createForTesting();
        prefs.setBoolean(Pref.PRICE_TRACKING_TRACK_PRICES_ON_TABS, true);
        prefs.setBoolean(Pref.PRICE_TRACKING_PRICE_WELCOME_MESSAGE_CARD_ENABLED, true);
        return prefs;
    }
}
