// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.settings;

import static org.junit.Assert.assertNotEquals;

import android.os.Build.VERSION_CODES;

import androidx.test.filters.LargeTest;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.transit.Condition;
import org.chromium.base.test.transit.SimpleConditions;
import org.chromium.base.test.transit.TransitAsserts;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.ChromeTriggers;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.MultiProfileCleanupRule;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.transit.settings.SettingsFacility;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.test.util.DeviceRestriction;

/**
 * Public Transit integration test verifying {@link SettingsActivity} (rather than Settings-in-Tab)
 * uses the profile of the window that launched it rather than {@link
 * ProfileManager#getLastUsedRegularProfile()}.
 */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@MinAndroidSdkLevel(
        value = VERSION_CODES.S,
        reason = "Multi-instance singleInstancePerTask requires API 31+")
@Restriction(DeviceRestriction.RESTRICTION_TYPE_NON_AUTO)
@EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
public class MultiProfileSettingsActivityTest {
    @Rule(order = 0)
    public FreshCtaTransitTestRule mCtaTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Rule(order = 1)
    public MultiProfileCleanupRule mMultiProfileCleanupRule = new MultiProfileCleanupRule();

    private Profile mFirstProfile;

    @Before
    public void setUp() {
        SettingsInTab.setShouldOpenSettingsInTabForTesting(false);
    }

    @After
    public void tearDown() {
        if (mFirstProfile != null) {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> UserPrefs.get(mFirstProfile).clearPref(Pref.USAGE_STATS_ENABLED));
        }
    }

    @Test
    @LargeTest
    @Feature("Multi-Profile")
    @DisabledTest(message = "https://crbug.com/40254448")
    public void testSettingsActivityUsesLaunchingWindowProfile() {
        WebPageStation firstWindow = mCtaTestRule.startOnBlankPage();
        Profile firstProfile = firstWindow.getOriginalProfile();
        mFirstProfile = firstProfile;

        RegularNewTabPageStation secondWindow =
                firstWindow.openNewWindowInNewProfileFast("Secondary");
        Profile secondProfile = secondWindow.getOriginalProfile();
        assertNotEquals(firstProfile, secondProfile);

        // Opt Profile 1 into usage stats reporting and leave Profile 2 opted out.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    UserPrefs.get(firstProfile).setBoolean(Pref.USAGE_STATS_ENABLED, true);
                    UserPrefs.get(secondProfile).setBoolean(Pref.USAGE_STATS_ENABLED, false);
                });

        // Ensure Profile 2 is the last-used regular profile before launching SettingsActivity from
        // Profile 1's window.
        secondWindow
                .noopTo()
                .waitFor(
                        SimpleConditions.uiThreadCondition(
                                "Profile 2 is last-used regular profile",
                                () -> {
                                    Profile actual = ProfileManager.getLastUsedRegularProfile();
                                    return Condition.whether(
                                            secondProfile.equals(actual),
                                            "Expected: %s; Actual: %s",
                                            secondProfile.getBaseName(),
                                            actual.getBaseName());
                                }));

        // Launch SettingsActivity from Profile 1's window without focusing it first, so
        // ProfileManager.getLastUsedRegularProfile() still returns Profile 2.
        SettingsFacility<MainSettings> firstSettings =
                ChromeTriggers.invokeCustomMenuActionTo(R.id.preferences_id, firstWindow)
                        .reach(SettingsFacility.showing(MainSettings.class));

        // Profile 1 has Digital Wellbeing enabled, so it should appear in Settings Search. While
        // SettingsActivity uses ProfileManager.getLastUsedRegularProfile() (Profile 2), it is
        // missing from the UI.
        firstSettings.openSearch().searchFor(R.string.usage_stats_setting_title).exitSearch();

        TransitAsserts.assertFinalDestinations(firstSettings.getHostStation(), secondWindow);
    }
}
