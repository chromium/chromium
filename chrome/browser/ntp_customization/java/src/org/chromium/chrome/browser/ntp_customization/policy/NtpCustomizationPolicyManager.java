// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ntp_customization.policy;

import static org.chromium.ui.util.ColorUtils.inNightMode;

import android.content.Context;
import android.graphics.Color;

import androidx.annotation.ColorInt;
import androidx.annotation.VisibleForTesting;
import androidx.core.graphics.ColorUtils;

import org.chromium.base.ResettersForTesting;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorFromHexInfo;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.preferences.PrefServiceUtil;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.components.prefs.PrefChangeRegistrar;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;

/**
 * Provides information for New Tab Page customization related policies. Monitors changes for these
 * policies. The manager is process-wide while its pref observation is profile-scoped, so it
 * releases that state when the profile is destroyed.
 */
@NullMarked
public class NtpCustomizationPolicyManager implements ProfileManager.Observer {
    // Material 3 TonalSpot HCT chroma and tone constants matching ui::GeneratePalette
    // (ui/color/dynamic_color/palette_factory.cc) and Android NTP surface tokens
    // (?attr/colorSurfaceContainerHigh light = neutral(92), ?attr/colorSurface dark = neutral(6)).
    // Dark primary uses tone 67 (matching ntp_color_*_primary_dark in one_off_colors.xml) so
    // DynamicColorsOptions.Builder#setContentBasedSource() (SchemeContent) renders colorPrimary at
    // tone 80 rather than shifting it to tone 90 due to primaryContainer/primary contrast.
    private static final float POLICY_TONAL_SPOT_PRIMARY_CHROMA = 40f;
    private static final float POLICY_TONAL_SPOT_PRIMARY_LIGHT_TONE = 40f;
    private static final float POLICY_TONAL_SPOT_PRIMARY_DARK_TONE = 67f;
    private static final float POLICY_TONAL_SPOT_BACKGROUND_CHROMA = 6f;
    private static final float POLICY_TONAL_SPOT_BACKGROUND_LIGHT_TONE = 92f;
    private static final float POLICY_TONAL_SPOT_BACKGROUND_DARK_TONE = 6f;

    /** The registrar for listening to preference changes. */
    private @Nullable PrefChangeRegistrar mPrefChangeRegistrar;

    /** The current user profile. */
    private @Nullable Profile mProfile;

    /** Whether the NTP background customization is enabled by policy. */
    private final boolean mIsNtpCustomBackgroundEnabled;

    /** The theme seed color set by enterprise policy, or {@code null} if not managed. */
    private final @Nullable @ColorInt Integer mPolicyThemeColor;

    /**
     * Inner class to hold the singleton instance. This pattern ensures thread-safe, lazy
     * initialization.
     */
    private static class LazyHolder {
        static final NtpCustomizationPolicyManager INSTANCE = new NtpCustomizationPolicyManager();
    }

    private static @Nullable NtpCustomizationPolicyManager sInstanceForTesting;
    private static @Nullable PrefChangeRegistrar sPrefChangeRegistrarForTesting;

    /**
     * @return The singleton instance of {@link NtpCustomizationPolicyManager}.
     */
    public static NtpCustomizationPolicyManager getInstance() {
        if (sInstanceForTesting != null) {
            return sInstanceForTesting;
        }
        return LazyHolder.INSTANCE;
    }

    @VisibleForTesting
    NtpCustomizationPolicyManager() {
        mIsNtpCustomBackgroundEnabled = getNtpCustomBackgroundEnabledFromSharedPreferences();
        mPolicyThemeColor = getPolicyThemeColorFromSharedPreferences();
    }

    /**
     * Attaches the manager to the original profile of the given profile: observes {@link
     * ProfileManager} and the policy prefs of that profile. Calling this again with the same
     * profile is a no-op; calling it with a different profile releases the previous profile's state
     * first. The state is also released when the profile is destroyed.
     */
    public void onFinishNativeInitialization(Profile profile) {
        Profile originalProfile = profile.getOriginalProfile();
        if (mProfile == originalProfile) return;

        if (mProfile != null) {
            destroy();
        }

        ProfileManager.addObserver(this);
        mProfile = originalProfile;
        if (sPrefChangeRegistrarForTesting != null) {
            mPrefChangeRegistrar = sPrefChangeRegistrarForTesting;
        } else {
            mPrefChangeRegistrar = PrefServiceUtil.createFor(mProfile);
        }

        mPrefChangeRegistrar.addObserver(Pref.NTP_CUSTOM_BACKGROUND_DICT, this::onPreferenceChange);
        mPrefChangeRegistrar.addObserver(Pref.POLICY_THEME_COLOR, this::onPreferenceChange);
        // Syncs with the latest policy value.
        onPreferenceChange();
    }

    /**
     * Called on Activity's onDeferredStartup() to clean up previously cached the NTP's custom
     * background data if policy is disabled.
     */
    public void onDeferredStartup() {
        if (mIsNtpCustomBackgroundEnabled) return;

        // Removes all NTP custom background related info if disabled by policy. No profile is
        // attached if the NTP theme isn't supported on the device, or after it is destroyed.
        // TODO(crbug.com/595240120): Pass in the profile which owns the background.
        NtpCustomizationUtils.resetNtpCustomBackgroundDataForPolicy(
                mProfile != null
                        ? mProfile.getBaseName()
                        : NtpCustomizationUtils.getProfileBaseNameForThemeImages());
    }

    /** Returns whether New Tab Page customization is allowed by enterprise policy. */
    public boolean isNtpCustomBackgroundEnabled() {
        return mIsNtpCustomBackgroundEnabled;
    }

    /**
     * Returns the opaque theme seed color set by the BrowserThemeColor enterprise policy, or {@code
     * null} if the policy is not set or if NTPCustomBackgroundEnabled disables customization.
     */
    public @Nullable @ColorInt Integer getPolicyThemeColor() {
        return mIsNtpCustomBackgroundEnabled ? mPolicyThemeColor : null;
    }

    /**
     * Derives a Material 3 TonalSpot {@link NtpThemeColorFromHexInfo} (light and dark background
     * and primary colors) from the enterprise policy seed color.
     *
     * @param context The context to load the icon resources with.
     * @param seedColor The opaque seed color configured by the BrowserThemeColor policy.
     */
    public static NtpThemeColorFromHexInfo createPolicyThemeColorInfo(
            Context context, @ColorInt int seedColor) {
        float hue = getPolicySeedHue(seedColor);
        @ColorInt
        int primaryLight =
                ColorUtils.M3HCTToColor(
                        hue,
                        POLICY_TONAL_SPOT_PRIMARY_CHROMA,
                        POLICY_TONAL_SPOT_PRIMARY_LIGHT_TONE);
        @ColorInt
        int primaryDark =
                ColorUtils.M3HCTToColor(
                        hue, POLICY_TONAL_SPOT_PRIMARY_CHROMA, POLICY_TONAL_SPOT_PRIMARY_DARK_TONE);
        @ColorInt
        int backgroundLight =
                ColorUtils.M3HCTToColor(
                        hue,
                        POLICY_TONAL_SPOT_BACKGROUND_CHROMA,
                        POLICY_TONAL_SPOT_BACKGROUND_LIGHT_TONE);
        @ColorInt
        int backgroundDark =
                ColorUtils.M3HCTToColor(
                        hue,
                        POLICY_TONAL_SPOT_BACKGROUND_CHROMA,
                        POLICY_TONAL_SPOT_BACKGROUND_DARK_TONE);
        return new NtpThemeColorFromHexInfo(
                context, backgroundLight, backgroundDark, primaryLight, primaryDark);
    }

    /**
     * Returns the Material 3 TonalSpot primary color derived from {@code seedColor} for the current
     * day/night mode.
     */
    public static @ColorInt int getPolicyPrimaryColor(Context context, @ColorInt int seedColor) {
        float tone =
                inNightMode(context)
                        ? POLICY_TONAL_SPOT_PRIMARY_DARK_TONE
                        : POLICY_TONAL_SPOT_PRIMARY_LIGHT_TONE;
        return ColorUtils.M3HCTToColor(
                getPolicySeedHue(seedColor), POLICY_TONAL_SPOT_PRIMARY_CHROMA, tone);
    }

    private static float getPolicySeedHue(@ColorInt int seedColor) {
        // ColorUtils.colorToM3HCT() returns hue 0 (pink/rose) for Color.BLACK. Step pure black to
        // #010101 to match ui::GeneratePalette() (crbug.com/1457314).
        @ColorInt int effectiveSeed = seedColor == Color.BLACK ? Color.rgb(1, 1, 1) : seedColor;
        float[] hct = new float[3];
        ColorUtils.colorToM3HCT(effectiveSeed, hct);
        return hct[0];
    }

    /**
     * Releases the profile-dependent state: stops observing pref changes and {@link
     * ProfileManager}, and destroys the native PrefChangeRegistrar.
     */
    public void destroy() {
        if (mPrefChangeRegistrar != null) {
            mPrefChangeRegistrar.removeObserver(Pref.NTP_CUSTOM_BACKGROUND_DICT);
            mPrefChangeRegistrar.removeObserver(Pref.POLICY_THEME_COLOR);
            mPrefChangeRegistrar.destroy();
            mPrefChangeRegistrar = null;
        }
        ProfileManager.removeObserver(this);
        mProfile = null;
    }

    @Override
    public void onProfileAdded(Profile profile) {}

    /**
     * Releases the attached profile's state before its PrefService is destroyed: ProfileImpl's
     * destructor sends this notification first.
     *
     * <p>The cached policy values are process-wide, so the manager only follows the most recently
     * attached profile. Once that profile is destroyed, other live profiles aren't observed until
     * the next {@link #onFinishNativeInitialization(Profile)}.
     */
    @Override
    public void onProfileDestroyed(Profile profile) {
        if (profile == mProfile) destroy();
    }

    @VisibleForTesting
    void onPreferenceChange() {
        PrefService prefService = getPrefService();
        // A pref change can still arrive after the profile started shutting down, e.g. from a
        // ProfileManager observer notified before this manager's onProfileDestroyed().
        if (prefService == null) return;

        // We don't apply the policy change, but cache the latest value to the shared preference
        // and apply it on the next launch.
        setNtpCustomBackgroundEnabledToSharedPreferences(
                getNtpCustomBackgroundEnabledPolicyValue(prefService));
        setPolicyThemeColorToSharedPreferences(getPolicyThemeColorValue(prefService));
    }

    /**
     * Returns the {@link PrefService} for the current profile, or null if there is no profile or
     * the profile has started shutting down.
     */
    private @Nullable PrefService getPrefService() {
        if (mProfile == null || mProfile.shutdownStarted()) return null;

        return UserPrefs.get(mProfile);
    }

    /**
     * Returns the value of policy NtpCustomBackgroundEnabled.
     *
     * @param prefService The {@link PrefService} of the current profile.
     * @return True if the preference {@link Pref.NTP_CUSTOM_BACKGROUND_DICT} isn't managed, false
     *     otherwise.
     */
    @VisibleForTesting
    boolean getNtpCustomBackgroundEnabledPolicyValue(PrefService prefService) {
        return !prefService.isManagedPreference(Pref.NTP_CUSTOM_BACKGROUND_DICT);
    }

    /**
     * Returns the value of policy BrowserThemeColor, or null if {@link Pref#POLICY_THEME_COLOR} is
     * not managed.
     *
     * @param prefService The {@link PrefService} of the current profile.
     */
    private @Nullable @ColorInt Integer getPolicyThemeColorValue(PrefService prefService) {
        if (!prefService.isManagedPreference(Pref.POLICY_THEME_COLOR)) {
            return null;
        }
        return prefService.getInteger(Pref.POLICY_THEME_COLOR);
    }

    /**
     * Reads the cached value of the NTPCustomBackgroundEnabled policy from the shared preferences.
     */
    private boolean getNtpCustomBackgroundEnabledFromSharedPreferences() {
        SharedPreferencesManager sharedPreferencesManager = ChromeSharedPreferences.getInstance();
        return sharedPreferencesManager.readBoolean(
                ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_ENABLED, true);
    }

    /**
     * Caches the value of the NTPCustomBackgroundEnabled policy to shared preferences.
     *
     * @param isNtpCustomBackgroundEnabled The value to cache.
     */
    private void setNtpCustomBackgroundEnabledToSharedPreferences(
            boolean isNtpCustomBackgroundEnabled) {
        SharedPreferencesManager sharedPreferencesManager = ChromeSharedPreferences.getInstance();
        sharedPreferencesManager.writeBoolean(
                ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_ENABLED,
                isNtpCustomBackgroundEnabled);
    }

    /** Reads the cached value of the BrowserThemeColor policy from shared preferences. */
    private @Nullable @ColorInt Integer getPolicyThemeColorFromSharedPreferences() {
        SharedPreferencesManager sharedPreferencesManager = ChromeSharedPreferences.getInstance();
        if (!sharedPreferencesManager.contains(
                ChromePreferenceKeys.NTP_CUSTOMIZATION_POLICY_THEME_COLOR)) {
            return null;
        }
        @ColorInt
        int color =
                sharedPreferencesManager.readInt(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_POLICY_THEME_COLOR,
                        Color.TRANSPARENT);
        return Color.alpha(color) != 0 ? color : null;
    }

    /**
     * Caches the value of the BrowserThemeColor policy to shared preferences, or removes the key if
     * unmanaged or transparent.
     */
    private void setPolicyThemeColorToSharedPreferences(@Nullable @ColorInt Integer color) {
        SharedPreferencesManager sharedPreferencesManager = ChromeSharedPreferences.getInstance();
        if (color != null && Color.alpha(color) != 0) {
            sharedPreferencesManager.writeInt(
                    ChromePreferenceKeys.NTP_CUSTOMIZATION_POLICY_THEME_COLOR, color);
        } else {
            sharedPreferencesManager.removeKey(
                    ChromePreferenceKeys.NTP_CUSTOMIZATION_POLICY_THEME_COLOR);
        }
    }

    public static NtpCustomizationPolicyManager createInstanceForTesting() {
        NtpCustomizationPolicyManager instance = new NtpCustomizationPolicyManager();
        setInstanceForTesting(instance);
        return instance;
    }

    public static void setInstanceForTesting(NtpCustomizationPolicyManager instance) {
        sInstanceForTesting = instance;
        ResettersForTesting.register(() -> sInstanceForTesting = null);
    }

    public static void setPrefChangeRegistrarForTesting(
            PrefChangeRegistrar prefChangeRegistrarForTest) {
        var oldValue = sPrefChangeRegistrarForTesting;
        sPrefChangeRegistrarForTesting = prefChangeRegistrarForTest;
        ResettersForTesting.register(() -> sPrefChangeRegistrarForTesting = oldValue);
    }

    public static void resetSharedPreferenceForTesting() {
        SharedPreferencesManager sharedPreferencesManager = ChromeSharedPreferences.getInstance();
        sharedPreferencesManager.removeKey(
                ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_ENABLED);
        sharedPreferencesManager.removeKey(
                ChromePreferenceKeys.NTP_CUSTOMIZATION_POLICY_THEME_COLOR);
    }
}
