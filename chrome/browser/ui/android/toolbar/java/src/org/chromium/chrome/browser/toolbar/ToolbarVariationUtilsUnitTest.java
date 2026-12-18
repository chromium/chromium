// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import org.junit.After;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.RuntimeEnvironment;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.preferences.ProfilePreferenceKeys;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileSharedPreferences;
import org.chromium.chrome.browser.profiles.TestProfile;
import org.chromium.chrome.browser.ui.bottombar.BottomBarConfigUtils;

/** Unit tests for {@link ToolbarVariationUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ToolbarVariationUtilsUnitTest {
    private final Profile mProfile = TestProfile.createRegular();

    @After
    public void tearDown() {
        ProfileSharedPreferences.get(mProfile).removeKey(ProfilePreferenceKeys.BOTTOM_BAR_ENABLED);
    }

    @Test
    @EnableFeatures({ChromeFeatureList.ANDROID_BOTTOM_BAR + ":keep_app_menu_in_toolbar/false"})
    public void testArm1A() {
        // Arm 1A: Back in omnibox, no home, no appmenu
        assertTrue(ToolbarVariationUtils.shouldBackButtonBeInOmnibox());
        assertFalse(ToolbarVariationUtils.shouldAppMenuBeInToolbar());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.ANDROID_BOTTOM_BAR + ":keep_app_menu_in_toolbar/true"})
    public void testArm1B() {
        // Arm 1B: Back out of omnibox, no home, yes appmenu
        assertFalse(ToolbarVariationUtils.shouldBackButtonBeInOmnibox());
        assertTrue(ToolbarVariationUtils.shouldAppMenuBeInToolbar());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testIsNewToolbarUiEnabled_Enabled() {
        assertTrue(
                ToolbarVariationUtils.isToolbarUiRefactorEnabled(
                        RuntimeEnvironment.getApplication()));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testIsNewToolbarUiEnabled_Disabled() {
        assertFalse(
                ToolbarVariationUtils.isToolbarUiRefactorEnabled(
                        RuntimeEnvironment.getApplication()));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testIsNewToolbarUiEnabled_UserDisabled() {
        BottomBarConfigUtils.setBottomBarUserEnabled(mProfile, false);
        assertFalse(
                ToolbarVariationUtils.isToolbarUiRefactorEnabled(
                        RuntimeEnvironment.getApplication()));
    }
}
