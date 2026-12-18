// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ntp_customization.policy;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.ui.util.ColorUtils.setInNightModeForTesting;

import android.content.Context;
import android.graphics.Color;
import android.view.ContextThemeWrapper;

import androidx.core.graphics.ColorUtils;
import androidx.test.core.app.ApplicationProvider;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.NtpBackgroundType;
import org.chromium.chrome.browser.ntp_customization.R;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorFromHexInfo;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorInfo.NtpThemeColorId;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.components.prefs.PrefChangeRegistrar;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;

/** Unit tests for {@link NtpCustomizationPolicyManager}. */
@RunWith(BaseRobolectricTestRunner.class)
public class NtpCustomizationPolicyManagerUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private Profile mProfile;
    @Mock private Profile mOriginalProfile;
    @Mock private Profile mOtherProfile;
    @Mock private PrefService mPrefService;
    @Mock private PrefChangeRegistrar mPrefChangeRegistrar;
    @Mock private PrefChangeRegistrar mOtherPrefChangeRegistrar;
    @Captor private ArgumentCaptor<PrefChangeRegistrar.PrefObserver> mPrefObserverCaptor;

    private NtpCustomizationPolicyManager mManager;

    @Before
    public void setUp() {
        when(mProfile.getOriginalProfile()).thenReturn(mOriginalProfile);
        UserPrefs.setPrefServiceForTesting(mOriginalProfile, mPrefService);
        NtpCustomizationPolicyManager.setPrefChangeRegistrarForTesting(mPrefChangeRegistrar);

        mManager = new NtpCustomizationPolicyManager();
        mManager.onFinishNativeInitialization(mProfile);
    }

    @After
    public void tearDown() {
        mManager.destroy();
        setInNightModeForTesting(false);
        NtpCustomizationPolicyManager.resetSharedPreferenceForTesting();
    }

    @Test
    public void testIsNtpCustomBackgroundEnabled_Default() {
        assertTrue(mManager.isNtpCustomBackgroundEnabled());
    }

    @Test
    public void testConstructor_FromSharedPreferences() {
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_ENABLED, false);
        NtpCustomizationPolicyManager manager = new NtpCustomizationPolicyManager();
        assertFalse(manager.isNtpCustomBackgroundEnabled());
    }

    @Test
    public void testOnPreferenceChange() {
        verify(mPrefChangeRegistrar)
                .addObserver(eq(Pref.NTP_CUSTOM_BACKGROUND_DICT), mPrefObserverCaptor.capture());
        var sharedPreferencesManager = ChromeSharedPreferences.getInstance();

        // Initial values.
        assertTrue(mManager.isNtpCustomBackgroundEnabled());
        assertTrue(
                sharedPreferencesManager.readBoolean(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_ENABLED, true));

        // Disable NtpCustomBackgroundEnabled policy.
        when(mPrefService.isManagedPreference(Pref.NTP_CUSTOM_BACKGROUND_DICT)).thenReturn(true);
        mPrefObserverCaptor.getValue().onPreferenceChange();

        // Verifies that the isNtpCustomBackgroundEnabled() returns the same return value while the
        // shared preference is updated.
        assertTrue(mManager.isNtpCustomBackgroundEnabled());
        assertFalse(
                sharedPreferencesManager.readBoolean(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_ENABLED, true));

        // Enable NtpCustomBackgroundEnabled policy.
        when(mPrefService.isManagedPreference(Pref.NTP_CUSTOM_BACKGROUND_DICT)).thenReturn(false);
        mPrefObserverCaptor.getValue().onPreferenceChange();

        assertTrue(mManager.isNtpCustomBackgroundEnabled());
        assertTrue(
                sharedPreferencesManager.readBoolean(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_ENABLED, false));
    }

    @Test
    public void testGetNtpCustomBackgroundEnabledPolicyValue() {
        when(mPrefService.isManagedPreference(Pref.NTP_CUSTOM_BACKGROUND_DICT)).thenReturn(true);
        assertFalse(mManager.getNtpCustomBackgroundEnabledPolicyValue(mPrefService));

        when(mPrefService.isManagedPreference(Pref.NTP_CUSTOM_BACKGROUND_DICT)).thenReturn(false);
        assertTrue(mManager.getNtpCustomBackgroundEnabledPolicyValue(mPrefService));
    }

    @Test
    public void testOnDeferredStartup_Disabled() {
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_ENABLED, false);
        NtpCustomizationPolicyManager manager = new NtpCustomizationPolicyManager();
        assertFalse(manager.isNtpCustomBackgroundEnabled());

        // Test case for background image type.
        var sharedPreferencesManager = ChromeSharedPreferences.getInstance();
        sharedPreferencesManager.writeInt(
                ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_TYPE,
                NtpBackgroundType.IMAGE_FROM_DISK);
        sharedPreferencesManager.writeInt(
                ChromePreferenceKeys.NTP_CUSTOMIZATION_PRIMARY_COLOR, Color.BLUE);

        manager.onDeferredStartup();
        assertFalse(
                sharedPreferencesManager.contains(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_TYPE));
        assertFalse(
                sharedPreferencesManager.contains(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_PRIMARY_COLOR));

        // Test case for background image type.
        sharedPreferencesManager.writeInt(
                ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_TYPE,
                NtpBackgroundType.CHROME_COLOR);
        sharedPreferencesManager.writeInt(
                ChromePreferenceKeys.NTP_CUSTOMIZATION_THEME_COLOR_ID,
                NtpThemeColorId.NTP_COLORS_BLUE);

        manager.onDeferredStartup();
        assertFalse(
                sharedPreferencesManager.contains(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_TYPE));
        assertFalse(
                sharedPreferencesManager.contains(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_THEME_COLOR_ID));
    }

    @Test
    public void testOnDeferredStartup_Disabled_usesAttachedProfile() {
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_ENABLED, false);
        NtpCustomizationPolicyManager manager = new NtpCustomizationPolicyManager();
        manager.onFinishNativeInitialization(mProfile);
        when(mOriginalProfile.getBaseName()).thenReturn("Profile 1");
        var sharedPreferencesManager = ChromeSharedPreferences.getInstance();
        sharedPreferencesManager.writeInt(
                ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_TYPE,
                NtpBackgroundType.IMAGE_FROM_DISK);

        manager.onDeferredStartup();

        assertFalse(
                sharedPreferencesManager.contains(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_TYPE));
        // The attached profile's base name is used rather than the fallback.
        verify(mOriginalProfile).getBaseName();
        manager.destroy();
    }

    @Test
    public void testOnDeferredStartup_Enabled() {
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_ENABLED, true);
        NtpCustomizationPolicyManager manager = new NtpCustomizationPolicyManager();
        assertTrue(manager.isNtpCustomBackgroundEnabled());

        // Set some keys that should NOT be cleared.
        var sharedPreferencesManager = ChromeSharedPreferences.getInstance();
        sharedPreferencesManager.writeInt(
                ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_TYPE,
                NtpBackgroundType.IMAGE_FROM_DISK);

        manager.onDeferredStartup();
        assertEquals(
                NtpBackgroundType.IMAGE_FROM_DISK,
                sharedPreferencesManager.readInt(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_TYPE,
                        NtpBackgroundType.DEFAULT));
    }

    @Test
    public void testGetPolicyThemeColor_Default() {
        assertNull(mManager.getPolicyThemeColor());
    }

    @Test
    public void testConstructor_PolicyThemeColorFromSharedPreferences() {
        ChromeSharedPreferences.getInstance()
                .writeInt(ChromePreferenceKeys.NTP_CUSTOMIZATION_POLICY_THEME_COLOR, Color.BLUE);
        NtpCustomizationPolicyManager manager = new NtpCustomizationPolicyManager();
        assertEquals(Integer.valueOf(Color.BLUE), manager.getPolicyThemeColor());
    }

    @Test
    public void testConstructor_TransparentPolicyThemeColorIgnored() {
        ChromeSharedPreferences.getInstance()
                .writeInt(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_POLICY_THEME_COLOR,
                        Color.TRANSPARENT);
        NtpCustomizationPolicyManager manager = new NtpCustomizationPolicyManager();
        assertNull(manager.getPolicyThemeColor());
    }

    @Test
    public void testGetPolicyThemeColor_NtpCustomBackgroundDisabledTakesPrecedence() {
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_ENABLED, false);
        ChromeSharedPreferences.getInstance()
                .writeInt(ChromePreferenceKeys.NTP_CUSTOMIZATION_POLICY_THEME_COLOR, Color.BLUE);
        NtpCustomizationPolicyManager manager = new NtpCustomizationPolicyManager();
        assertFalse(manager.isNtpCustomBackgroundEnabled());
        assertNull(manager.getPolicyThemeColor());
    }

    @Test
    public void testOnPreferenceChange_PolicyThemeColor() {
        verify(mPrefChangeRegistrar)
                .addObserver(eq(Pref.POLICY_THEME_COLOR), mPrefObserverCaptor.capture());
        var sharedPreferencesManager = ChromeSharedPreferences.getInstance();

        assertNull(mManager.getPolicyThemeColor());
        assertFalse(
                sharedPreferencesManager.contains(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_POLICY_THEME_COLOR));

        when(mPrefService.isManagedPreference(Pref.POLICY_THEME_COLOR)).thenReturn(true);
        when(mPrefService.getInteger(Pref.POLICY_THEME_COLOR)).thenReturn(Color.RED);
        mPrefObserverCaptor.getValue().onPreferenceChange();

        assertNull(mManager.getPolicyThemeColor());
        assertTrue(
                sharedPreferencesManager.contains(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_POLICY_THEME_COLOR));
        assertEquals(
                Color.RED,
                sharedPreferencesManager.readInt(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_POLICY_THEME_COLOR, 0));

        when(mPrefService.isManagedPreference(Pref.POLICY_THEME_COLOR)).thenReturn(false);
        mPrefObserverCaptor.getValue().onPreferenceChange();

        assertFalse(
                sharedPreferencesManager.contains(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_POLICY_THEME_COLOR));
    }

    @Test
    public void testCreatePolicyThemeColorInfoAndGetPolicyPrimaryColor() {
        Context context =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
        int seedColor = Color.parseColor("#1A73E8");

        NtpThemeColorFromHexInfo info =
                NtpCustomizationPolicyManager.createPolicyThemeColorInfo(seedColor);
        assertNotEquals(info.backgroundColorLight, info.backgroundColorDark);
        assertNotEquals(info.primaryColorLight, info.primaryColorDark);

        float[] hct = new float[3];
        ColorUtils.colorToM3HCT(seedColor, hct);
        assertEquals(ColorUtils.M3HCTToColor(hct[0], 40f, 40f), info.primaryColorLight);
        assertEquals(ColorUtils.M3HCTToColor(hct[0], 40f, 67f), info.primaryColorDark);
        assertEquals(
                Integer.valueOf(ColorUtils.M3HCTToColor(hct[0], 6f, 92f)),
                info.backgroundColorLight);
        assertEquals(
                Integer.valueOf(ColorUtils.M3HCTToColor(hct[0], 6f, 6f)), info.backgroundColorDark);

        NtpThemeColorFromHexInfo whiteInfo =
                NtpCustomizationPolicyManager.createPolicyThemeColorInfo(Color.WHITE);
        assertNotEquals(whiteInfo.backgroundColorLight, whiteInfo.backgroundColorDark);
        assertNotEquals(whiteInfo.primaryColorLight, whiteInfo.primaryColorDark);

        NtpThemeColorFromHexInfo blackInfo =
                NtpCustomizationPolicyManager.createPolicyThemeColorInfo(Color.BLACK);
        NtpThemeColorFromHexInfo nearBlackInfo =
                NtpCustomizationPolicyManager.createPolicyThemeColorInfo(Color.rgb(1, 1, 1));
        assertEquals(nearBlackInfo.primaryColorLight, blackInfo.primaryColorLight);
        assertEquals(nearBlackInfo.primaryColorDark, blackInfo.primaryColorDark);
        assertEquals(nearBlackInfo.backgroundColorLight, blackInfo.backgroundColorLight);
        assertEquals(nearBlackInfo.backgroundColorDark, blackInfo.backgroundColorDark);
        setInNightModeForTesting(false);
        assertEquals(
                nearBlackInfo.primaryColorLight,
                NtpCustomizationPolicyManager.getPolicyPrimaryColor(context, Color.BLACK));
        setInNightModeForTesting(true);
        assertEquals(
                nearBlackInfo.primaryColorDark,
                NtpCustomizationPolicyManager.getPolicyPrimaryColor(context, Color.BLACK));

        setInNightModeForTesting(false);
        assertEquals(
                info.primaryColorLight,
                NtpCustomizationPolicyManager.getPolicyPrimaryColor(context, seedColor));

        setInNightModeForTesting(true);
        assertEquals(
                info.primaryColorDark,
                NtpCustomizationPolicyManager.getPolicyPrimaryColor(context, seedColor));
    }

    @Test
    public void testOnDeferredStartup_PolicyThemeColorOnly_PreservesUserTheme() {
        var sharedPreferencesManager = ChromeSharedPreferences.getInstance();
        sharedPreferencesManager.writeBoolean(
                ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_ENABLED, true);
        sharedPreferencesManager.writeInt(
                ChromePreferenceKeys.NTP_CUSTOMIZATION_POLICY_THEME_COLOR, Color.BLUE);
        NtpCustomizationPolicyManager manager = new NtpCustomizationPolicyManager();
        assertTrue(manager.isNtpCustomBackgroundEnabled());
        assertEquals(Integer.valueOf(Color.BLUE), manager.getPolicyThemeColor());

        sharedPreferencesManager.writeInt(
                ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_TYPE,
                NtpBackgroundType.IMAGE_FROM_DISK);
        sharedPreferencesManager.writeInt(
                ChromePreferenceKeys.NTP_CUSTOMIZATION_PRIMARY_COLOR, Color.GREEN);

        manager.onDeferredStartup();

        assertEquals(
                NtpBackgroundType.IMAGE_FROM_DISK,
                sharedPreferencesManager.readInt(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_TYPE,
                        NtpBackgroundType.DEFAULT));
        assertEquals(
                Color.GREEN,
                sharedPreferencesManager.readInt(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_PRIMARY_COLOR, Color.TRANSPARENT));
    }

    @Test
    public void testDestroy() {
        verify(mPrefChangeRegistrar)
                .addObserver(eq(Pref.NTP_CUSTOM_BACKGROUND_DICT), mPrefObserverCaptor.capture());
        verify(mPrefChangeRegistrar)
                .addObserver(eq(Pref.POLICY_THEME_COLOR), mPrefObserverCaptor.capture());
        mManager.destroy();

        verify(mPrefChangeRegistrar).removeObserver(eq(Pref.NTP_CUSTOM_BACKGROUND_DICT));
        verify(mPrefChangeRegistrar).removeObserver(eq(Pref.POLICY_THEME_COLOR));
    }

    @Test
    public void testOnProfileDestroyed_ReleasesProfileState() {
        // Attaching registered the manager, so notifications reach it via ProfileManager.
        ProfileManager.onProfileDestroyed(mOtherProfile);
        verify(mPrefChangeRegistrar, never()).destroy();

        ProfileManager.onProfileDestroyed(mOriginalProfile);

        verify(mPrefChangeRegistrar).removeObserver(eq(Pref.NTP_CUSTOM_BACKGROUND_DICT));
        verify(mPrefChangeRegistrar).removeObserver(eq(Pref.POLICY_THEME_COLOR));
        verify(mPrefChangeRegistrar).destroy();
    }

    @Test
    public void testOnFinishNativeInitialization_SameProfile_InitializesOnce() {
        mManager.onFinishNativeInitialization(mProfile);

        verify(mPrefChangeRegistrar).addObserver(eq(Pref.NTP_CUSTOM_BACKGROUND_DICT), any());
        verify(mPrefChangeRegistrar).addObserver(eq(Pref.POLICY_THEME_COLOR), any());
        verify(mPrefChangeRegistrar, never()).destroy();
    }

    @Test
    public void testOnFinishNativeInitialization_DifferentProfile_DestroysPreviousState() {
        when(mOtherProfile.getOriginalProfile()).thenReturn(mOtherProfile);
        UserPrefs.setPrefServiceForTesting(mOtherProfile, mPrefService);
        NtpCustomizationPolicyManager.setPrefChangeRegistrarForTesting(mOtherPrefChangeRegistrar);

        mManager.onFinishNativeInitialization(mOtherProfile);

        verify(mPrefChangeRegistrar).removeObserver(eq(Pref.NTP_CUSTOM_BACKGROUND_DICT));
        verify(mPrefChangeRegistrar).removeObserver(eq(Pref.POLICY_THEME_COLOR));
        verify(mPrefChangeRegistrar).destroy();
        verify(mOtherPrefChangeRegistrar).addObserver(eq(Pref.NTP_CUSTOM_BACKGROUND_DICT), any());
        verify(mOtherPrefChangeRegistrar).addObserver(eq(Pref.POLICY_THEME_COLOR), any());

        // The previous profile is no longer attached, so its destruction is ignored.
        ProfileManager.onProfileDestroyed(mOriginalProfile);
        verify(mOtherPrefChangeRegistrar, never()).destroy();

        ProfileManager.onProfileDestroyed(mOtherProfile);
        verify(mOtherPrefChangeRegistrar).destroy();
    }

    @Test
    public void testOnPreferenceChange_ProfileShutdownStarted_SkipsUpdate() {
        verify(mPrefChangeRegistrar)
                .addObserver(eq(Pref.NTP_CUSTOM_BACKGROUND_DICT), mPrefObserverCaptor.capture());
        when(mOriginalProfile.shutdownStarted()).thenReturn(true);
        clearInvocations(mPrefService);

        mPrefObserverCaptor.getValue().onPreferenceChange();

        verify(mPrefService, never()).isManagedPreference(any());
    }
}
