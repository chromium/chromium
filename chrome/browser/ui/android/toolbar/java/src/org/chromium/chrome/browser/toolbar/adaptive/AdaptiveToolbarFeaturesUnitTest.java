// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.adaptive;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.when;

import android.content.Context;

import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.Config;

import org.chromium.base.DeviceInfo;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.glic.GlicEnablingJni;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.preferences.ProfilePreferenceKeys;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileSharedPreferences;
import org.chromium.chrome.browser.profiles.TestProfile;
import org.chromium.chrome.browser.ui.bottombar.BottomBarConfigUtils;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;

/** Unit tests for {@link AdaptiveToolbarFeatures}. */
@RunWith(BaseRobolectricTestRunner.class)
public class AdaptiveToolbarFeaturesUnitTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Profile mProfile;
    @Mock private GlicEnabling.Natives mGlicEnablingJniMock;
    @Mock private PrefService mPrefService;

    private Context mContext;

    @Before
    public void setUp() {
        GlicEnablingJni.setInstanceForTesting(mGlicEnablingJniMock);
        when(mGlicEnablingJniMock.isEnabledForProfile(any())).thenReturn(true);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mProfile.getBaseName()).thenReturn(ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        UserPrefs.setPrefServiceForTesting(mProfile, mPrefService);
        mContext = ApplicationProvider.getApplicationContext();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.GLIC)
    @DisableFeatures({
        ChromeFeatureList.ANDROID_BOTTOM_BAR,
        ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL
    })
    public void testGetDefaultButtonVariant_BottomBarDisabled_GlicEnabled() {
        assertEquals(
                AdaptiveToolbarButtonVariant.NEW_TAB,
                AdaptiveToolbarFeatures.getDefaultButtonVariant(mContext, mProfile));
    }

    @Test
    @EnableFeatures({ChromeFeatureList.GLIC, ChromeFeatureList.ANDROID_BOTTOM_BAR})
    @DisableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
    public void testGetDefaultButtonVariant_BottomBarEnabled_GlicEnabled() {
        assertEquals(
                AdaptiveToolbarButtonVariant.SHARE,
                AdaptiveToolbarFeatures.getDefaultButtonVariant(mContext, mProfile));
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.GLIC,
        ChromeFeatureList.ANDROID_BOTTOM_BAR,
        ChromeFeatureList.ANDROID_MULTIPROFILE
    })
    @DisableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
    public void testBottomBarState_IsPerProfile() {
        Profile secondProfile = TestProfile.createRegular("Profile 1");
        try {
            BottomBarConfigUtils.setBottomBarUserEnabled(secondProfile, /* enabled= */ false);

            assertEquals(
                    AdaptiveToolbarButtonVariant.SHARE,
                    AdaptiveToolbarFeatures.getDefaultButtonVariant(mContext, mProfile));
            assertEquals(
                    AdaptiveToolbarButtonVariant.NEW_TAB,
                    AdaptiveToolbarFeatures.getDefaultButtonVariant(mContext, secondProfile));
            assertFalse(
                    AdaptiveToolbarFeatures.isGlicEnabledForAdaptiveToolbar(mContext, mProfile));
            assertTrue(
                    AdaptiveToolbarFeatures.isGlicEnabledForAdaptiveToolbar(
                            mContext, secondProfile));
        } finally {
            ProfileSharedPreferences.get(secondProfile)
                    .removeKey(ProfilePreferenceKeys.BOTTOM_BAR_ENABLED);
        }
    }

    @Test
    public void testIsTranslateEnabled_ManagedAndDisabled() {
        when(mPrefService.isManagedPreference(Pref.OFFER_TRANSLATE_ENABLED)).thenReturn(true);
        when(mPrefService.getBoolean(Pref.OFFER_TRANSLATE_ENABLED)).thenReturn(false);
        assertFalse(AdaptiveToolbarFeatures.isTranslateEnabled(mProfile));
    }

    @Test
    public void testIsTranslateEnabled_UserModifiedAndDisabled() {
        when(mPrefService.isManagedPreference(Pref.OFFER_TRANSLATE_ENABLED)).thenReturn(false);
        when(mPrefService.getBoolean(Pref.OFFER_TRANSLATE_ENABLED)).thenReturn(false);
        assertTrue(AdaptiveToolbarFeatures.isTranslateEnabled(mProfile));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.GLIC)
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testIsGlicEnabledForAdaptiveToolbar_EnabledOnPhone() {
        assertTrue(AdaptiveToolbarFeatures.isGlicEnabledForAdaptiveToolbar(mContext, mProfile));
    }

    @Test
    @EnableFeatures({ChromeFeatureList.GLIC, ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL})
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testIsGlicEnabledForAdaptiveToolbar_EnabledOnPhone_SidePanelEnabled() {
        assertTrue(AdaptiveToolbarFeatures.isGlicEnabledForAdaptiveToolbar(mContext, mProfile));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.GLIC)
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    @Config(qualifiers = "sw600dp")
    public void testIsGlicEnabledForAdaptiveToolbar_TabletDisabled() {
        assertFalse(AdaptiveToolbarFeatures.isGlicEnabledForAdaptiveToolbar(mContext, mProfile));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.GLIC)
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    @Config(qualifiers = "sw600dp")
    public void testIsGlicEnabledForAdaptiveToolbar_FoldableUnfoldedEnabled() {
        DeviceInfo.setIsFoldableForTesting(true);
        assertTrue(AdaptiveToolbarFeatures.isGlicEnabledForAdaptiveToolbar(mContext, mProfile));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.GLIC)
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testIsGlicEnabledForAdaptiveToolbar_FoldableFoldedEnabled() {
        DeviceInfo.setIsFoldableForTesting(true);
        assertTrue(AdaptiveToolbarFeatures.isGlicEnabledForAdaptiveToolbar(mContext, mProfile));
    }

    @Test
    @EnableFeatures({ChromeFeatureList.GLIC, ChromeFeatureList.ANDROID_BOTTOM_BAR})
    public void testIsGlicEnabledForAdaptiveToolbar_BottomBarEnabled() {
        assertFalse(AdaptiveToolbarFeatures.isGlicEnabledForAdaptiveToolbar(mContext, mProfile));
    }
}
