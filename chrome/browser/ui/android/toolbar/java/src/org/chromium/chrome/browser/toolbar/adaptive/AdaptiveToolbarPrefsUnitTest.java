// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.adaptive;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.TestProfile;
import org.chromium.components.prefs.PrefChangeRegistrar;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;

/** Unit tests for {@link AdaptiveToolbarPrefs}. */
@RunWith(BaseRobolectricTestRunner.class)
public class AdaptiveToolbarPrefsUnitTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Runnable mObserver;

    private final PrefService mDefaultPrefs = AdaptiveToolbarPrefs.createPrefServiceForTesting();
    private final PrefService mSecondPrefs = AdaptiveToolbarPrefs.createPrefServiceForTesting();
    private TestProfile mDefaultProfile;
    private TestProfile mSecondProfile;

    @Before
    public void setUp() {
        mDefaultProfile = TestProfile.createRegular("Default");
        mSecondProfile = TestProfile.createRegular("Profile 1");
        UserPrefs.setPrefServiceForTesting(mDefaultProfile, mDefaultPrefs);
        UserPrefs.setPrefServiceForTesting(mSecondProfile, mSecondPrefs);
    }

    @Test
    public void testDefaults() {
        assertTrue(AdaptiveToolbarPrefs.isCustomizationPreferenceEnabled(mDefaultProfile));
        assertEquals(
                AdaptiveToolbarButtonVariant.AUTO,
                AdaptiveToolbarPrefs.getCustomizationSetting(mDefaultProfile));
    }

    @Test
    public void testSettingsAreStoredInProfilePrefs() {
        AdaptiveToolbarPrefs.saveToolbarButtonManualOverride(
                mDefaultProfile, AdaptiveToolbarButtonVariant.SHARE);
        AdaptiveToolbarPrefs.saveToolbarSettingsToggleState(mDefaultProfile, false);

        assertEquals(
                AdaptiveToolbarButtonVariant.SHARE,
                mDefaultPrefs.getInteger(Pref.ADAPTIVE_TOOLBAR_CUSTOMIZATION_SETTING));
        assertFalse(mDefaultPrefs.getBoolean(Pref.ADAPTIVE_TOOLBAR_CUSTOMIZATION_ENABLED));
    }

    @Test
    public void testSettingsAreNotSharedBetweenProfiles() {
        AdaptiveToolbarPrefs.saveToolbarButtonManualOverride(
                mDefaultProfile, AdaptiveToolbarButtonVariant.SHARE);
        AdaptiveToolbarPrefs.saveToolbarSettingsToggleState(mDefaultProfile, false);

        assertEquals(
                AdaptiveToolbarButtonVariant.SHARE,
                AdaptiveToolbarPrefs.getCustomizationSetting(mDefaultProfile));
        assertFalse(AdaptiveToolbarPrefs.isCustomizationPreferenceEnabled(mDefaultProfile));
        assertEquals(
                AdaptiveToolbarButtonVariant.AUTO,
                AdaptiveToolbarPrefs.getCustomizationSetting(mSecondProfile));
        assertTrue(AdaptiveToolbarPrefs.isCustomizationPreferenceEnabled(mSecondProfile));
    }

    @Test
    public void testOffTheRecordProfileUsesOriginalProfileSettings() {
        TestProfile incognitoProfile = TestProfile.createIncognito(mSecondProfile);
        AdaptiveToolbarPrefs.saveToolbarButtonManualOverride(
                incognitoProfile, AdaptiveToolbarButtonVariant.NEW_TAB);

        assertEquals(
                AdaptiveToolbarButtonVariant.NEW_TAB,
                AdaptiveToolbarPrefs.getCustomizationSetting(mSecondProfile));
        assertEquals(
                AdaptiveToolbarButtonVariant.AUTO,
                AdaptiveToolbarPrefs.getCustomizationSetting(mDefaultProfile));
    }

    @Test
    public void testObserveOriginalProfileSettings() {
        TestProfile incognitoProfile = TestProfile.createIncognito(mSecondProfile);
        PrefChangeRegistrar registrar = AdaptiveToolbarPrefs.observe(incognitoProfile, mObserver);

        // Off-the-record profiles observe the original profile's prefs.
        mDefaultPrefs.setBoolean(Pref.ADAPTIVE_TOOLBAR_CUSTOMIZATION_ENABLED, false);
        verify(mObserver, never()).run();
        mSecondPrefs.setBoolean(Pref.ADAPTIVE_TOOLBAR_CUSTOMIZATION_ENABLED, false);
        mSecondPrefs.setInteger(
                Pref.ADAPTIVE_TOOLBAR_CUSTOMIZATION_SETTING, AdaptiveToolbarButtonVariant.SHARE);
        verify(mObserver, times(2)).run();

        registrar.destroy();
        mSecondPrefs.setBoolean(Pref.ADAPTIVE_TOOLBAR_CUSTOMIZATION_ENABLED, true);
        verify(mObserver, times(2)).run();
    }
}
