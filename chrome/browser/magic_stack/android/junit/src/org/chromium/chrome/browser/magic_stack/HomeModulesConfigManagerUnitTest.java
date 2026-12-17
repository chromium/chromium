// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.magic_stack;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.magic_stack.HomeModulesUtils.getSettingsPreferenceKey;

import com.google.android.apps.common.testing.accessibility.framework.replacements.TextUtils;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ResettersForTesting;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.magic_stack.HomeModulesConfigManager.HomeModulesStateListener;
import org.chromium.chrome.browser.magic_stack.ModuleDelegate.ModuleType;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;

/** Unit tests for {@link HomeModulesConfigManager}. */
@RunWith(BaseRobolectricTestRunner.class)
public class HomeModulesConfigManagerUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private HomeModulesStateListener mListener;
    @Mock private Profile mProfile;
    @Mock private Profile mIncognitoProfile;
    @Mock private Profile mOtherProfile;

    private HomeModulesConfigManager mHomeModulesConfigManager;

    @Before
    public void setUp() {
        mHomeModulesConfigManager = new HomeModulesConfigManager(mProfile);
        mHomeModulesConfigManager.addListener(mListener);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testGetForProfileReturnsOneInstancePerRegularProfile() {
        testGetForProfileImpl(/* multiprofileEnabled= */ true);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testGetForProfileReturnsOneInstanceWithoutMultiprofile() {
        testGetForProfileImpl(/* multiprofileEnabled= */ false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testPreNativeInstanceIsInitializedForProfileWhenMoved() {
        testInstanceCreatedBeforeNativeIsInitializedForProfileImpl();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testSingleInstanceIsInitializedForProfileWithoutMultiprofile() {
        testInstanceCreatedBeforeNativeIsInitializedForProfileImpl();
    }

    @Test
    public void testSetAndGetPrefModuleTypeEnabled() {
        String priceChangePreferenceKey =
                ChromePreferenceKeys.HOME_MODULES_MODULE_TYPE.createKey(
                        String.valueOf(ModuleType.PRICE_CHANGE));

        ChromeSharedPreferences.getInstance().writeBoolean(priceChangePreferenceKey, true);
        assertTrue(mHomeModulesConfigManager.getPrefModuleTypeEnabled(ModuleType.PRICE_CHANGE));

        ChromeSharedPreferences.getInstance().writeBoolean(priceChangePreferenceKey, false);
        Assert.assertFalse(
                mHomeModulesConfigManager.getPrefModuleTypeEnabled(ModuleType.PRICE_CHANGE));

        mHomeModulesConfigManager.setPrefModuleTypeEnabled(ModuleType.PRICE_CHANGE, true);
        assertTrue(
                ChromeSharedPreferences.getInstance().readBoolean(priceChangePreferenceKey, true));
        verify(mListener).onModuleConfigChanged(eq(ModuleType.PRICE_CHANGE), eq(true));

        mHomeModulesConfigManager.setPrefModuleTypeEnabled(ModuleType.PRICE_CHANGE, false);
        Assert.assertFalse(
                ChromeSharedPreferences.getInstance().readBoolean(priceChangePreferenceKey, true));
        verify(mListener).onModuleConfigChanged(eq(ModuleType.PRICE_CHANGE), eq(false));
    }

    @Test
    public void testGetSettingsPreferenceKey() {
        String singleTabPreferenceKey =
                ChromePreferenceKeys.HOME_MODULES_MODULE_TYPE.createKey(
                        String.valueOf(ModuleType.SINGLE_TAB));
        String defaultBrowserPromoPreferenceKey =
                ChromePreferenceKeys.HOME_MODULES_MODULE_TYPE.createKey(
                        String.valueOf(ModuleType.DEFAULT_BROWSER_PROMO));
        String priceChangePreferenceKey =
                ChromePreferenceKeys.HOME_MODULES_MODULE_TYPE.createKey(
                        String.valueOf(ModuleType.PRICE_CHANGE));

        assertFalse(TextUtils.equals(singleTabPreferenceKey, priceChangePreferenceKey));
        assertFalse(TextUtils.equals(defaultBrowserPromoPreferenceKey, priceChangePreferenceKey));

        assertEquals(singleTabPreferenceKey, getSettingsPreferenceKey(ModuleType.SINGLE_TAB));

        // Verifies that all the educational tip modules are shared with the same preference key.
        assertEquals(
                defaultBrowserPromoPreferenceKey,
                getSettingsPreferenceKey(ModuleType.DEFAULT_BROWSER_PROMO));
        assertEquals(
                defaultBrowserPromoPreferenceKey,
                getSettingsPreferenceKey(ModuleType.TAB_GROUP_PROMO));
        assertEquals(
                defaultBrowserPromoPreferenceKey,
                getSettingsPreferenceKey(ModuleType.TAB_GROUP_SYNC_PROMO));
        assertEquals(
                defaultBrowserPromoPreferenceKey,
                getSettingsPreferenceKey(ModuleType.QUICK_DELETE_PROMO));
        assertEquals(
                defaultBrowserPromoPreferenceKey,
                getSettingsPreferenceKey(ModuleType.NTP_THEME_PROMO));
        assertEquals(
                defaultBrowserPromoPreferenceKey,
                getSettingsPreferenceKey(ModuleType.FUSEBOX_PROMO));

        // Verifies that the PRICE_CHANGE has its own preference key.
        assertEquals(priceChangePreferenceKey, getSettingsPreferenceKey(ModuleType.PRICE_CHANGE));
    }

    @Test
    public void testSetPrefAllCardsEnabled() {
        PrefService prefService = PrefService.createForTesting();
        PrefService otherPrefService = PrefService.createForTesting();
        UserPrefs.setPrefServiceForTesting(mProfile, prefService);
        UserPrefs.setPrefServiceForTesting(mOtherProfile, otherPrefService);
        prefService.setBoolean(Pref.MAGIC_STACK_HOME_MODULE_ENABLED, true);
        otherPrefService.setBoolean(Pref.MAGIC_STACK_HOME_MODULE_ENABLED, true);

        mHomeModulesConfigManager.setPrefAllCardsEnabled(false);
        assertFalse(prefService.getBoolean(Pref.MAGIC_STACK_HOME_MODULE_ENABLED));
        assertFalse(mHomeModulesConfigManager.getPrefAllCardsEnabled());
        // Other profiles have their own value.
        assertTrue(new HomeModulesConfigManager(mOtherProfile).getPrefAllCardsEnabled());
        verify(mListener).allCardsConfigChanged(eq(false));

        mHomeModulesConfigManager.setPrefAllCardsEnabled(true);
        assertTrue(prefService.getBoolean(Pref.MAGIC_STACK_HOME_MODULE_ENABLED));
        assertTrue(mHomeModulesConfigManager.getPrefAllCardsEnabled());
        verify(mListener).allCardsConfigChanged(eq(true));
    }

    private void testGetForProfileImpl(boolean multiprofileEnabled) {
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mIncognitoProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mOtherProfile.getOriginalProfile()).thenReturn(mOtherProfile);
        HomeModulesConfigManager.resetProfileMapAfterTestForTesting();

        HomeModulesConfigManager configManager = HomeModulesConfigManager.getForProfile(mProfile);

        assertSame(configManager, HomeModulesConfigManager.getForProfile(mProfile));
        assertSame(configManager, HomeModulesConfigManager.getForProfile(mIncognitoProfile));
        HomeModulesConfigManager otherConfigManager =
                HomeModulesConfigManager.getForProfile(mOtherProfile);
        if (multiprofileEnabled) {
            assertNotSame(configManager, otherConfigManager);
        } else {
            assertSame(configManager, otherConfigManager);
        }
        // Without AndroidMultiprofile, the single instance keeps the first profile it was given.
        assertEquals(mProfile, configManager.getProfileForTesting());
        assertEquals(
                multiprofileEnabled ? mOtherProfile : mProfile,
                otherConfigManager.getProfileForTesting());
    }

    private void testInstanceCreatedBeforeNativeIsInitializedForProfileImpl() {
        String profileBaseName = "Default";
        when(mProfile.getBaseName()).thenReturn(profileBaseName);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        ChromeSharedPreferences.getInstance()
                .writeString(
                        ChromePreferenceKeys.PROFILES_LAST_USED_PROFILE_BASE_NAME, profileBaseName);

        ProfileManager.resetForTesting();
        ResettersForTesting.register(ProfileManager::resetForTesting);
        HomeModulesConfigManager.resetProfileMapAfterTestForTesting();

        // The map creates the instance with a null profile.
        HomeModulesConfigManager instance =
                HomeModulesConfigManager.getForProfile(/* profile= */ null);
        assertNull(instance.getProfileForTesting());

        ProfileManager.onProfileAdded(mProfile);

        assertSame(mProfile, instance.getProfileForTesting());
        assertSame(instance, HomeModulesConfigManager.getForProfile(mProfile));
    }
}
