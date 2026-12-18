// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bottombar;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertTrue;

import android.os.Build.VERSION_CODES;

import androidx.test.filters.LargeTest;
import androidx.test.platform.app.InstrumentationRegistry;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ThreadUtils;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.preferences.ProfilePreferenceKeys;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileSharedPreferences;
import org.chromium.chrome.browser.ui.actions.ActionId;
import org.chromium.chrome.browser.ui.bottombar.BottomBarActionEligibility;
import org.chromium.chrome.browser.ui.bottombar.BottomBarConfigUtils;
import org.chromium.chrome.browser.ui.bottombar.BottomBarConfigUtils.DefaultPinState;
import org.chromium.chrome.browser.ui.bottombar.BottomBarEducationCoordinator;
import org.chromium.chrome.browser.ui.bottombar.BottomBarEducationUtils;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.MultiProfileCleanupRule;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.TestTracker;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.test.util.DeviceRestriction;

/** Multi-profile Public Transit integration tests for the Bottom Bar and Bottom Bar Education. */
@NullMarked
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@MinAndroidSdkLevel(
        value = VERSION_CODES.S,
        reason = "Multi-instance singleInstancePerTask requires API 31+")
@Restriction({DeviceFormFactor.PHONE, DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
@EnableFeatures({
    ChromeFeatureList.ANDROID_MULTIPROFILE,
    ChromeFeatureList.ANDROID_BOTTOM_BAR
            + ":show_settings_toggle/true/show_glic_setting_toggle/true"
            + "/education_enabled/true/default_user_enabled/true"
})
public class BottomBarMultiProfileTest {
    @Rule(order = 0)
    public FreshCtaTransitTestRule mCtaTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Rule(order = 1)
    public MultiProfileCleanupRule mMultiProfileCleanupRule = new MultiProfileCleanupRule();

    private WebPageStation mFirstWindow;
    private RegularNewTabPageStation mSecondWindow;
    private Profile mFirstProfile;
    private Profile mSecondProfile;

    @Before
    public void setUp() {
        mFirstWindow = mCtaTestRule.startOnBlankPage();
        mSecondWindow = mFirstWindow.openNewWindowInNewProfileFast("Secondary");
        mFirstProfile = mFirstWindow.getOriginalProfile();
        mSecondProfile = mSecondWindow.getOriginalProfile();
        assertNotEquals(mFirstProfile, mSecondProfile);
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    clearPrefs(mFirstProfile);
                    clearPrefs(mSecondProfile);
                });
    }

    @Test
    @LargeTest
    @Feature("Multi-Profile")
    public void testGlicCandidateEligibility_IsolatedAcrossProfiles() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    GlicEnabling.setEnabledForTesting(false);
                    assertEquals(
                            BottomBarActionEligibility.ACTION_NONE,
                            BottomBarActionEligibility.getCandidateExtraAction(mSecondProfile));

                    GlicEnabling.setEnabledForTesting(true);
                    BottomBarConfigUtils.setGlicButtonEnabled(mFirstProfile, true);
                    BottomBarConfigUtils.setGlicButtonEnabled(mSecondProfile, false);

                    assertEquals(
                            ActionId.GLIC,
                            BottomBarActionEligibility.getCandidateExtraAction(mFirstProfile));
                    assertEquals(
                            BottomBarActionEligibility.ACTION_NONE,
                            BottomBarActionEligibility.getCandidateExtraAction(mSecondProfile));
                    assertTrue(
                            BottomBarActionEligibility.shouldShowBottomBarGlicSetting(
                                    mFirstProfile));
                    assertTrue(
                            BottomBarActionEligibility.shouldShowBottomBarGlicSetting(
                                    mSecondProfile));
                });
    }

    @Test
    @LargeTest
    @Feature("Multi-Profile")
    public void testEducationShownThisSession_IsolatedAcrossProfiles() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    BottomBarEducationCoordinator.setEducationShownThisSessionForTesting(
                            mFirstProfile);
                    assertTrue(
                            BottomBarEducationCoordinator.hasEducationShownThisSession(
                                    mFirstProfile));
                    assertFalse(
                            BottomBarEducationCoordinator.hasEducationShownThisSession(
                                    mSecondProfile));
                });
    }

    @Test
    @LargeTest
    @Feature("Multi-Profile")
    public void testReleasedPinForProcess_IsolatedAcrossProfiles() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TrackerFactory.setTrackerForTests(createNeverSeenEducationTracker());
                    ProfileSharedPreferences.get(mFirstProfile)
                            .writeInt(
                                    ProfilePreferenceKeys.BOTTOM_BAR_DEFAULT_PIN_STATE,
                                    DefaultPinState.PENDING_OFF);
                    BottomBarEducationUtils.maybeBackfillEducationSeen(mFirstProfile);

                    assertFalse(
                            BottomBarConfigUtils.isBottomBarEnabled(mFirstWindow.getActivity()));
                    assertTrue(
                            BottomBarConfigUtils.isBottomBarEnabled(mSecondWindow.getActivity()));
                    assertFalse(BottomBarConfigUtils.isEducationEnabled(mFirstProfile));
                    assertTrue(BottomBarConfigUtils.isEducationEnabled(mSecondProfile));
                });
    }

    @Test
    @LargeTest
    @Feature("Multi-Profile")
    public void testTogglingBottomBarEnabled_DoesNotAffectOrRecreateOtherProfile() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(BottomBarConfigUtils.isBottomBarEnabled(mFirstWindow.getActivity()));
                    assertTrue(
                            BottomBarConfigUtils.isBottomBarEnabled(mSecondWindow.getActivity()));

                    BottomBarConfigUtils.setBottomBarUserEnabled(mFirstProfile, false);
                });
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertFalse(
                            BottomBarConfigUtils.isBottomBarEnabled(mFirstWindow.getActivity()));
                    assertTrue(
                            BottomBarConfigUtils.isBottomBarEnabled(mSecondWindow.getActivity()));
                    ChromeTabbedActivity secondActivity = mSecondWindow.getActivity();
                    assertFalse(secondActivity.isFinishing());
                    assertFalse(secondActivity.isDestroyed());
                    assertNotEquals(
                            ActivityState.DESTROYED,
                            ApplicationStatus.getStateForActivity(secondActivity));
                });
    }

    private static void clearPrefs(@Nullable Profile profile) {
        if (profile == null || profile.shutdownStarted()) return;
        SharedPreferencesManager prefs = ProfileSharedPreferences.get(profile);
        prefs.removeKey(ProfilePreferenceKeys.BOTTOM_BAR_ENABLED);
        prefs.removeKey(ProfilePreferenceKeys.BOTTOM_BAR_DEFAULT_PIN_STATE);
    }

    private static TestTracker createNeverSeenEducationTracker() {
        return new TestTracker() {
            @Override
            @SuppressWarnings("deprecation")
            public boolean wouldTriggerHelpUi(String feature) {
                return FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION.equals(feature);
            }
        };
    }
}
