// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.settings.search;

import static org.junit.Assert.assertNotEquals;

import static org.chromium.base.test.transit.Condition.awaiting;
import static org.chromium.base.test.transit.Condition.fulfilled;
import static org.chromium.build.NullUtil.assertNonNull;

import android.os.Build.VERSION_CODES;

import androidx.test.filters.LargeTest;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.transit.ConditionalState.Phase;
import org.chromium.base.test.transit.SimpleConditions;
import org.chromium.base.test.transit.TransitAsserts;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeBaseAppCompatActivity;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.language.settings.LanguageSettings;
import org.chromium.chrome.browser.native_page.NativePageAssassin;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.privacy.settings.PrivacySettings;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.settings.MainSettings;
import org.chromium.chrome.browser.settings.SettingsHostFragment;
import org.chromium.chrome.browser.settings.SettingsInTab;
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
 * Public Transit integration tests verifying Settings Search state is isolated across multiple
 * regular profiles when Settings is hosted in a tab.
 */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@MinAndroidSdkLevel(
        value = VERSION_CODES.S,
        reason = "Multi-instance singleInstancePerTask requires API 31+")
@Restriction(DeviceRestriction.RESTRICTION_TYPE_NON_AUTO)
@EnableFeatures({
    ChromeFeatureList.ANDROID_MULTIPROFILE,
    ChromeFeatureList.SETTINGS_IN_TAB,
    ChromeFeatureList.SETTINGS_IN_TAB_DESKTOP,
})
public class MultiProfileSettingsInTabSearchTest {
    @Rule(order = 0)
    public FreshCtaTransitTestRule mCtaTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Rule(order = 1)
    public MultiProfileCleanupRule mMultiProfileCleanupRule = new MultiProfileCleanupRule();

    private Profile mFirstProfile;

    @Before
    public void setUp() {
        SettingsInTab.setShouldOpenSettingsInTabForTesting(true);
        NativePageAssassin.setDisableFreezeAllHiddenPagesForTesting(true);
    }

    @After
    public void tearDown() {
        if (mFirstProfile != null) {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        RecentSearchQueue.deleteDiskData(mFirstProfile);
                        SettingsIndexDataHolder.resetForProfile(mFirstProfile);
                        UserPrefs.get(mFirstProfile).clearPref(Pref.USAGE_STATS_ENABLED);
                    });
        }
    }

    @Test
    @LargeTest
    @Feature("Multi-Profile")
    public void testRecentSearchesIsolatedAcrossProfiles() {
        WebPageStation firstWindow = mCtaTestRule.startOnBlankPage();
        Profile firstProfile = firstWindow.getOriginalProfile();
        mFirstProfile = firstProfile;

        RegularNewTabPageStation secondWindow =
                firstWindow.openNewWindowInNewProfileFast("Secondary");
        Profile secondProfile = secondWindow.getOriginalProfile();
        assertNotEquals(firstProfile, secondProfile);

        // Profile 2 searches for Languages and selects it to record a recent search.
        // Navigate off the NTP first so tablet/desktop RegularNewTabPageStation's scoped URL_BAR
        // doesn't block transitioning into SettingsInTab (where the toolbar stays visible).
        WebPageStation secondWebPage = secondWindow.loadAboutBlank();
        SettingsFacility<MainSettings> secondSettings = openSettingsInTab(secondWebPage);
        secondSettings
                .openSearch()
                .searchFor(R.string.language_settings)
                .clickResult(R.string.language_settings, LanguageSettings.class)
                .pressBackToSearch()
                .exitSearch();

        // Profile 1 searches for Privacy Guide and selects it to record its own recent search.
        firstWindow.bringWindowToFront();
        SettingsFacility<MainSettings> firstSettings = openSettingsInTab(firstWindow);
        firstSettings
                .openSearch()
                .searchFor(R.string.privacy_guide_pref_title)
                .clickResult(R.string.privacy_guide_pref_title, PrivacySettings.class)
                .pressBackToSearch()
                .exitSearch();

        // Profile 1's recents should contain only Privacy Guide, not Languages.
        firstSettings
                .openSearch()
                .expectRecentSearch(R.string.privacy_guide_pref_title, R.string.language_settings)
                .exitSearch();

        // Profile 2's recents should contain only Languages, not Privacy Guide.
        secondSettings
                .openSearch()
                .expectRecentSearch(R.string.language_settings, R.string.privacy_guide_pref_title)
                .exitSearch();

        // Closing Profile 2's Settings tab should not affect Profile 1's recents.
        secondWebPage = closeSettingsInTab(secondSettings, secondWebPage);
        firstSettings
                .openSearch()
                .expectRecentSearch(R.string.privacy_guide_pref_title, R.string.language_settings)
                .exitSearch();

        // Close Profile 1's Settings tab too, then reopen both and assert recents remain isolated
        // after restoring from disk.
        firstWindow = closeSettingsInTab(firstSettings, firstWindow);

        firstSettings = openSettingsInTab(firstWindow);
        firstSettings
                .openSearch()
                .expectRecentSearch(R.string.privacy_guide_pref_title, R.string.language_settings)
                .exitSearch();

        secondWebPage.bringWindowToFront();
        secondSettings = openSettingsInTab(secondWebPage);
        secondSettings
                .openSearch()
                .expectRecentSearch(R.string.language_settings, R.string.privacy_guide_pref_title)
                .exitSearch();

        TransitAsserts.assertFinalDestinations(
                firstSettings.getHostStation(), secondSettings.getHostStation());
    }

    @Test
    @LargeTest
    @Feature("Multi-Profile")
    public void testSearchIndexIsolatedAcrossProfiles() {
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

        // Open Settings on both profile windows before searching.
        WebPageStation secondWebPage = secondWindow.loadAboutBlank();
        SettingsFacility<MainSettings> secondSettings = openSettingsInTab(secondWebPage);

        firstWindow.bringWindowToFront();
        SettingsFacility<MainSettings> firstSettings = openSettingsInTab(firstWindow);

        // Profile 1 should find the Digital Wellbeing setting.
        firstSettings.openSearch().searchFor(R.string.usage_stats_setting_title).exitSearch();

        // Profile 2 should not find the Digital Wellbeing setting, while other settings remain
        // searchable in its index.
        secondSettings
                .openSearch()
                .searchForNoResults(R.string.usage_stats_setting_title)
                .exitSearch();
        secondSettings.openSearch().searchFor(R.string.language_settings).exitSearch();

        TransitAsserts.assertFinalDestinations(
                firstSettings.getHostStation(), secondSettings.getHostStation());
    }

    private static SettingsFacility<MainSettings> openSettingsInTab(WebPageStation page) {
        return ChromeTriggers.invokeCustomMenuActionTo(R.id.preferences_id, page)
                .reach(SettingsFacility.showing(MainSettings.class));
    }

    private static WebPageStation closeSettingsInTab(
            SettingsFacility<?> settings, WebPageStation previousPage) {
        settings.assertInPhase(Phase.ACTIVE);
        previousPage.assertInPhase(Phase.FINISHED);
        ChromeBaseAppCompatActivity activity = settings.getHostStation().getActivity();
        SettingsHostFragment hostFragment =
                assertNonNull(SettingsHostFragment.get(settings.getFragment()));
        return settings.closeTo()
                .waitForAnd(
                        SimpleConditions.uiThreadCondition(
                                "SettingsHostFragment removed",
                                () ->
                                        !activity.getSupportFragmentManager()
                                                        .getFragments()
                                                        .contains(hostFragment)
                                                ? fulfilled()
                                                : awaiting("SettingsHostFragment still attached")))
                .reach(WebPageStation.newBuilder().inSameTab(previousPage));
    }
}
