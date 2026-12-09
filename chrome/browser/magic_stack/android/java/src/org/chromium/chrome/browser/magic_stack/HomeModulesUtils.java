// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.magic_stack;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.magic_stack.ModuleDelegate.ModuleType.ADDRESS_BAR_PLACEMENT_PROMO;
import static org.chromium.chrome.browser.magic_stack.ModuleDelegate.ModuleType.AUXILIARY_SEARCH;
import static org.chromium.chrome.browser.magic_stack.ModuleDelegate.ModuleType.DEFAULT_BROWSER_PROMO;
import static org.chromium.chrome.browser.magic_stack.ModuleDelegate.ModuleType.ENHANCED_SAFE_BROWSING_PROMO;
import static org.chromium.chrome.browser.magic_stack.ModuleDelegate.ModuleType.FUSEBOX_PROMO;
import static org.chromium.chrome.browser.magic_stack.ModuleDelegate.ModuleType.HISTORY_SYNC_PROMO;
import static org.chromium.chrome.browser.magic_stack.ModuleDelegate.ModuleType.NTP_THEME_PROMO;
import static org.chromium.chrome.browser.magic_stack.ModuleDelegate.ModuleType.PRICE_CHANGE;
import static org.chromium.chrome.browser.magic_stack.ModuleDelegate.ModuleType.QUICK_DELETE_PROMO;
import static org.chromium.chrome.browser.magic_stack.ModuleDelegate.ModuleType.SAFETY_HUB;
import static org.chromium.chrome.browser.magic_stack.ModuleDelegate.ModuleType.SETUP_LIST_CELEBRATORY_PROMO;
import static org.chromium.chrome.browser.magic_stack.ModuleDelegate.ModuleType.SETUP_LIST_TWO_CELL_CONTAINER;
import static org.chromium.chrome.browser.magic_stack.ModuleDelegate.ModuleType.SINGLE_TAB;
import static org.chromium.chrome.browser.magic_stack.ModuleDelegate.ModuleType.TAB_GROUP_PROMO;
import static org.chromium.chrome.browser.magic_stack.ModuleDelegate.ModuleType.TAB_GROUP_SYNC_PROMO;
import static org.chromium.chrome.browser.magic_stack.ModuleDelegate.ModuleType.TIPS_NOTIFICATIONS_PROMO;

import android.content.Context;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.Log;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.auxiliary_search.AuxiliarySearchDonationServiceUtils;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.magic_stack.ModuleDelegate.ModuleType;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Objects;

/** Utility class for the magic stack. */
@NullMarked
public class HomeModulesUtils {

    private static final String TAG = "XplatSyncedSetup";

    static final int INVALID_IMPRESSION_COUNT_BEFORE_INTERACTION = 0;

    // List of all educational tip modules.
    private static final HashSet<Integer> sEducationalTipCardList =
            new HashSet<>(
                    Arrays.asList(
                            DEFAULT_BROWSER_PROMO,
                            TAB_GROUP_PROMO,
                            TAB_GROUP_SYNC_PROMO,
                            QUICK_DELETE_PROMO,
                            HISTORY_SYNC_PROMO,
                            ENHANCED_SAFE_BROWSING_PROMO,
                            ADDRESS_BAR_PLACEMENT_PROMO,
                            SETUP_LIST_TWO_CELL_CONTAINER,
                            SETUP_LIST_CELEBRATORY_PROMO,
                            NTP_THEME_PROMO,
                            TIPS_NOTIFICATIONS_PROMO,
                            FUSEBOX_PROMO));

    static boolean belongsToEducationalTipModule(@ModuleType int moduleType) {
        return sEducationalTipCardList.contains(moduleType);
    }

    static HashSet<Integer> getEducationalTipModuleList() {
        return sEducationalTipCardList;
    }

    /**
     * @param moduleType Type of the home module
     * @param context The application {@link Context} instance.
     * @return The string of switch title for the module type.
     */
    public static String getTitleForModuleType(@ModuleType int moduleType, Context context) {
        switch (moduleType) {
            case SINGLE_TAB:
                return context.getString(R.string.home_modules_single_tab_title);
            case PRICE_CHANGE:
                return context.getString(R.string.price_change_module_name);
            case SAFETY_HUB:
                return context.getString(R.string.safety_hub_magic_stack_module_name);
            case DEFAULT_BROWSER_PROMO:
            case TAB_GROUP_PROMO:
            case TAB_GROUP_SYNC_PROMO:
            case QUICK_DELETE_PROMO:
            case NTP_THEME_PROMO:
            case FUSEBOX_PROMO:
            case HISTORY_SYNC_PROMO:
            case ENHANCED_SAFE_BROWSING_PROMO:
            case ADDRESS_BAR_PLACEMENT_PROMO:
            case SETUP_LIST_TWO_CELL_CONTAINER:
            case SETUP_LIST_CELEBRATORY_PROMO:
            case TIPS_NOTIFICATIONS_PROMO:
                // All tips use the same name.
                return context.getString(R.string.educational_tip_module_name);
            case AUXILIARY_SEARCH:
                // TODO(crbug.com/512359034): Remove this dependency on auxiliary search after we
                // implement a better UX flow.
                if (AuxiliarySearchDonationServiceUtils.isBrowsingDataDonationEnabled()) {
                    return context.getString(R.string.auxiliary_search_browsing_data_module_name);
                }
                return context.getString(R.string.auxiliary_search_module_name);
            default:
                assert false : "Module type not supported!";
                return assumeNonNull(null);
        }
    }

    /**
     * Returns whether the feature flag
     * ChromeFeatureList.SEGMENTATION_PLATFORM_ANDROID_HOME_MODULE_RANKER_V2 is enabled.
     */
    static boolean isHomeModuleRankerV2Enabled() {
        return ChromeFeatureList.isEnabled(
                ChromeFeatureList.SEGMENTATION_PLATFORM_ANDROID_HOME_MODULE_RANKER_V2);
    }

    /** Returns the preference key of the module type for impression count before interaction. */
    private static String getImpressionCountBeforeInteractionPreferenceKey(
            @ModuleType int moduleType) {
        assert HomeModulesUtils.belongsToEducationalTipModule(moduleType);

        return ChromePreferenceKeys.HOME_MODULES_IMPRESSION_COUNT_BEFORE_INTERACTION.createKey(
                String.valueOf(moduleType));
    }

    /**
     * Called to increase the impression count before interaction for the module type provided by 1.
     * The count is increased from 0.
     */
    @VisibleForTesting
    public static void increaseImpressionCountBeforeInteraction(@ModuleType int moduleType) {
        SharedPreferencesManager sharedPreferencesManager = ChromeSharedPreferences.getInstance();
        String impressionCountBeforeInteractionKey =
                getImpressionCountBeforeInteractionPreferenceKey(moduleType);
        int totalCount =
                sharedPreferencesManager.readInt(
                                impressionCountBeforeInteractionKey,
                                INVALID_IMPRESSION_COUNT_BEFORE_INTERACTION)
                        + 1;
        sharedPreferencesManager.writeInt(impressionCountBeforeInteractionKey, totalCount);
    }

    /** Gets the impression count before interaction of a module. */
    @VisibleForTesting
    static int getImpressionCountBeforeInteraction(@ModuleType int moduleType) {
        SharedPreferencesManager sharedPreferencesManager = ChromeSharedPreferences.getInstance();
        String impressionCountBeforeInteractionKey =
                getImpressionCountBeforeInteractionPreferenceKey(moduleType);
        return sharedPreferencesManager.readInt(
                impressionCountBeforeInteractionKey, INVALID_IMPRESSION_COUNT_BEFORE_INTERACTION);
    }

    /** Called to remove the impression count before interaction shared preference key. */
    @VisibleForTesting
    public static void removeImpressionCountBeforeInteractionKey(@ModuleType int moduleType) {
        SharedPreferencesManager sharedPreferencesManager = ChromeSharedPreferences.getInstance();
        String impressionCountBeforeInteractionKey =
                getImpressionCountBeforeInteractionPreferenceKey(moduleType);
        sharedPreferencesManager.removeKey(impressionCountBeforeInteractionKey);
    }

    /** Returns the preference key of the module type. */
    public static String getSettingsPreferenceKey(@ModuleType int moduleType) {
        assert 0 <= moduleType && moduleType < ModuleType.NUM_ENTRIES;

        // All the educational tip modules are controlled by the same preference key.
        if (HomeModulesUtils.belongsToEducationalTipModule(moduleType)) {
            return ChromePreferenceKeys.HOME_MODULES_MODULE_TYPE.createKey(
                    String.valueOf(DEFAULT_BROWSER_PROMO));
        }

        return ChromePreferenceKeys.HOME_MODULES_MODULE_TYPE.createKey(String.valueOf(moduleType));
    }

    /**
     * Updates the C++ boolean user pref for profile {@code profile} with key {@code cKey}, to have
     * the same value as the Java SharedPreference with key {@code javaKey}.
     *
     * @param javaKey The key of the Java preference.
     * @param cKey The key of the C++ preference.
     * @param profile The profile that the preference is associated with.
     */
    public static void updateBooleanUserPrefs(String javaKey, String cKey, Profile profile) {
        SharedPreferencesManager sharedPreferencesManager = ChromeSharedPreferences.getInstance();
        if (sharedPreferencesManager.contains(javaKey)) {
            // Default value should not be read since we already checked that the key was set.
            boolean value =
                    sharedPreferencesManager.readBoolean(javaKey, /* defaultValue= */ false);
            if (ChromeFeatureList.isEnabled(
                    ChromeFeatureList.CROSS_DEVICE_PREF_TRACKER_EXTRA_LOGS)) {
                Log.i(
                        TAG,
                        "HomeModulesUtils:updateBooleanUserPrefs - setting "
                                + cKey
                                + " to "
                                + value);
            }
            UserPrefs.get(profile).setBoolean(cKey, value);
        }
    }

    /**
     * Returns whether the NTPCardsVisible enterprise policy sets whether the cards in the magic
     * stack are shown.
     *
     * @param prefService The {@link PrefService} of the profile of the magic stack.
     */
    public static boolean areCardsManagedByPolicy(PrefService prefService) {
        return prefService.isManagedPreference(Pref.NTP_MODULES_VISIBLE);
    }

    /**
     * Returns whether the NTPCardsVisible enterprise policy disables all the cards in the magic
     * stack.
     *
     * @param prefService The {@link PrefService} of the profile of the magic stack.
     */
    public static boolean areCardsDisabledByPolicy(PrefService prefService) {
        return areCardsManagedByPolicy(prefService)
                && !prefService.getBoolean(Pref.NTP_MODULES_VISIBLE);
    }

    /**
     * Returns whether the NTPCardsVisible enterprise policy enables all the cards in the magic
     * stack, so users can't turn off the cards or any card.
     *
     * @param prefService The {@link PrefService} of the profile of the magic stack.
     */
    public static boolean areCardsEnabledByPolicy(PrefService prefService) {
        return areCardsManagedByPolicy(prefService)
                && prefService.getBoolean(Pref.NTP_MODULES_VISIBLE);
    }

    /**
     * Sorts a list of module types based on a provided rank map.
     *
     * @param rankMap A map from ModuleType to its integer rank.
     * @return List of sorted modules
     */
    public static List<Integer> sortModulesByRank(Map<Integer, Integer> rankMap) {
        List<Integer> modules = new ArrayList<>(rankMap.keySet());
        modules.sort(
                (a, b) -> {
                    int orderA = Objects.requireNonNull(rankMap.get(a));
                    int orderB = Objects.requireNonNull(rankMap.get(b));
                    return Integer.compare(orderA, orderB);
                });
        return modules;
    }
}
