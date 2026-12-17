// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.hats;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.firstrun.FirstRunStatus;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.TestProfile;
import org.chromium.chrome.browser.ui.hats.SurveyThrottler.FilteringResult;

import java.util.Calendar;

/** Unit tests for {@link SurveyThrottler}. */
@RunWith(BaseRobolectricTestRunner.class)
public class SurveyThrottlerUnitTest {
    private static final int TEST_YEAR = 2023;
    private static final int TEST_MONTH = Calendar.JANUARY;
    private static final String TEST_TRIGGER_ID = "foobar";

    private SharedPreferencesManager mSurveyMetadata;
    private Profile mProfile;

    @Before
    public void setup() {
        mProfile = TestProfile.createRegular();
        mSurveyMetadata = SurveyMetadata.getSharedPrefs(mProfile);
        mSurveyMetadata.getEditor().clear().apply();

        FirstRunStatus.setFirstRunTriggeredForTesting(false);
        ThreadUtils.hasSubtleSideEffectsSetThreadAssertsDisabledForTesting(true);
    }

    @Test
    public void testSuccessfullyShown() {
        RiggedSurveyThrottler throttler =
                new RiggedSurveyThrottler(/* randomlySelected= */ true, 1);

        try (HistogramWatcher ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Survey.SurveyFilteringResults",
                        FilteringResult.USER_SELECTED_FOR_SURVEY)) {
            assertTrue("Survey should be shown.", throttler.canShowSurvey());
        }
    }

    @Test
    public void testFirstTimeUserAllowedIfAnyAge() {
        FirstRunStatus.setFirstRunTriggeredForTesting(true);
        RiggedSurveyThrottler throttler =
                new RiggedSurveyThrottler(/* randomlySelected= */ true, /* date= */ 1);

        try (HistogramWatcher ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Survey.SurveyFilteringResults",
                        FilteringResult.USER_SELECTED_FOR_SURVEY)) {
            assertTrue(
                    "Survey should be shown for first time users if requirement is ANY_AGE.",
                    throttler.canShowSurvey());
        }
    }

    @Test
    public void testPromptDisplayedBefore() {
        final String triggerId1 = "triggerId1";
        int date = 1;
        RiggedSurveyThrottler throttler1 = new RiggedSurveyThrottler(true, date, triggerId1);
        assertTrue("User is selected for survey.", throttler1.canShowSurvey());
        throttler1.recordSurveyPromptDisplayed();

        // Try to show the survey in a far enough future.
        int newDate = date + 200;
        RiggedSurveyThrottler throttlerNew = new RiggedSurveyThrottler(true, newDate, triggerId1);
        try (HistogramWatcher ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Survey.SurveyFilteringResults",
                        FilteringResult.SURVEY_PROMPT_ALREADY_DISPLAYED)) {
            assertFalse("Survey can't shown if shown before.", throttlerNew.canShowSurvey());
        }
    }

    @Test
    public void testPromptDisplayedForOtherTriggerId() {
        final String triggerId1 = "triggerId1";
        final String triggerId2 = "triggerId2";
        int date = 1;

        mSurveyMetadata.writeInt(SurveyMetadata.KEY_PREFIX_DATE_DICE_ROLLED + triggerId1, 1);

        RiggedSurveyThrottler throttler2 =
                new RiggedSurveyThrottler(/* randomlySelected= */ true, date, triggerId2);

        try (HistogramWatcher ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Survey.SurveyFilteringResults",
                        FilteringResult.USER_SELECTED_FOR_SURVEY)) {
            assertTrue("Survey with different triggerId can show.", throttler2.canShowSurvey());
        }
    }

    @Test
    public void testPromptRequestedForOtherTriggerId() {
        String triggerId1 = "triggerId1";
        RiggedSurveyThrottler throttler1 =
                new RiggedSurveyThrottler(/* randomlySelected= */ false, /* date= */ 1, triggerId1);
        assertFalse("User is not selected for survey.", throttler1.canShowSurvey());
        assertEquals(
                "Trigger Id should be attempted.",
                throttler1.getEncodedDate(),
                getSurveyLastRequestedDate(triggerId1));

        String triggerId2 = "triggerId2";
        RiggedSurveyThrottler throttler2 =
                new RiggedSurveyThrottler(/* randomlySelected= */ true, /* date= */ 2, triggerId2);
        assertTrue(
                "TriggerId2 is not requested before and should show.", throttler2.canShowSurvey());
        assertEquals(
                "Trigger Id should be attempted.",
                throttler2.getEncodedDate(),
                getSurveyLastRequestedDate(triggerId2));
    }

    @Test
    public void testOtherPromptShownRecently() {
        String triggerId1 = "triggerId1";
        RiggedSurveyThrottler throttler1 =
                new RiggedSurveyThrottler(
                        /* randomlySelected= */ true,
                        /* year= */ 2023,
                        /* month= */ 0, // Calendar.JANUARY
                        /* date= */ 1,
                        newSurveyConfig(triggerId1, false));
        assertTrue("User is selected for survey.", throttler1.canShowSurvey());
        assertEquals(
                "Trigger Id should be attempted.",
                throttler1.getEncodedDate(),
                getSurveyLastRequestedDate(triggerId1));
        throttler1.recordSurveyPromptDisplayed();

        String triggerId2 = "triggerId2";
        RiggedSurveyThrottler throttler2 =
                new RiggedSurveyThrottler(
                        /* randomlySelected= */ true,
                        /* year= */ 2023,
                        /* month= */ 0, // Calendar.JANUARY
                        /* date= */ 2,
                        newSurveyConfig(triggerId2, false));
        try (HistogramWatcher ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Survey.SurveyFilteringResults",
                        FilteringResult.OTHER_SURVEY_DISPLAYED_RECENTLY)) {
            assertFalse(
                    "Survey can't show since other survey is shown recently.",
                    throttler2.canShowSurvey());
        }
    }

    @Test
    public void testOtherPromptShownBeyondRequiredWindow() {
        String triggerId1 = "triggerId1";
        RiggedSurveyThrottler throttler1 =
                new RiggedSurveyThrottler(
                        /* randomlySelected= */ true,
                        /* year= */ 2023,
                        /* month= */ 0, // Calendar.JANUARY
                        /* date= */ 1,
                        newSurveyConfig(triggerId1, false));
        assertTrue("User is selected for survey.", throttler1.canShowSurvey());
        assertEquals(
                "TriggerId should be attempted.",
                throttler1.getEncodedDate(),
                getSurveyLastRequestedDate(triggerId1));

        // Required window recorded in SurveyThrottler.MIN_DAYS_BETWEEN_ANY_PROMPT_DISPLAYED = 180
        String triggerId2 = "triggerId2";
        RiggedSurveyThrottler throttler2 =
                new RiggedSurveyThrottler(
                        /* randomlySelected= */ true,
                        /* year= */ 2023,
                        /* month= */ 6, // Calendar.JULY
                        /* date= */ 1,
                        newSurveyConfig(triggerId2, false));
        try (HistogramWatcher ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Survey.SurveyFilteringResults",
                        FilteringResult.USER_SELECTED_FOR_SURVEY)) {
            assertTrue(
                    "Survey can show since other survey shown past the required 180 days.",
                    throttler2.canShowSurvey());
        }
        assertEquals(
                "TriggerId should be attempted.",
                throttler2.getEncodedDate(),
                getSurveyLastRequestedDate(triggerId2));
    }

    @Test
    public void testEligibilityRolledYesterday() {
        RiggedSurveyThrottler throttler =
                new RiggedSurveyThrottler(/* randomlySelected= */ true, /* date= */ 5);
        setSurveyLastRequestedDate(TEST_TRIGGER_ID, throttler.getEncodedDate() - 1);

        try (HistogramWatcher ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Survey.SurveyFilteringResults",
                        FilteringResult.USER_SELECTED_FOR_SURVEY)) {
            assertTrue("Random selection should be true", throttler.canShowSurvey());
        }
    }

    @Test
    public void testEligibilityRollingTwiceSameDay() {
        RiggedSurveyThrottler throttler =
                new RiggedSurveyThrottler(/* randomlySelected= */ true, /* date= */ 5);
        setSurveyLastRequestedDate(TEST_TRIGGER_ID, throttler.getEncodedDate());
        try (HistogramWatcher ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Survey.SurveyFilteringResults",
                        FilteringResult.USER_ALREADY_SAMPLED_TODAY)) {
            assertFalse("Random selection should be false.", throttler.canShowSurvey());
        }
    }

    @Test
    public void testEligibilityFirstTimeRollingQualifies() {
        RiggedSurveyThrottler throttler =
                new RiggedSurveyThrottler(/* randomlySelected= */ true, /* date= */ 1);
        assertEquals(
                "Last requested date do not exist yet.",
                -1,
                getSurveyLastRequestedDate(TEST_TRIGGER_ID));
        assertTrue("Random selection should be true", throttler.canShowSurvey());
        assertEquals(
                "Trigger Id should be attempted.",
                throttler.getEncodedDate(),
                getSurveyLastRequestedDate(TEST_TRIGGER_ID));
    }

    @Test
    public void testEligibilityFirstTimeRollingDoesNotQualify() {
        RiggedSurveyThrottler throttler =
                new RiggedSurveyThrottler(/* randomlySelected= */ false, /* date= */ 1);
        try (HistogramWatcher ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Survey.SurveyFilteringResults",
                        FilteringResult.ROLLED_NON_ZERO_NUMBER)) {
            assertFalse("Random selection should be false.", throttler.canShowSurvey());
        }
        assertEquals(
                "Trigger Id should be attempted.",
                throttler.getEncodedDate(),
                getSurveyLastRequestedDate(TEST_TRIGGER_ID));
    }

    @Test
    public void testUserPromptSurveyAlwaysTriggerWithoutRandomSelection() {
        SurveyConfig config = newSurveyConfig(TEST_TRIGGER_ID, true);
        RiggedSurveyThrottler throttler =
                new RiggedSurveyThrottler(
                        /* randomlySelected= */ false,
                        /* year= */ 2000,
                        /* month= */ 1,
                        /* date= */ 1,
                        config);
        try (HistogramWatcher ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Survey.SurveyFilteringResults",
                        FilteringResult.USER_PROMPT_SURVEY)) {
            assertTrue(
                    "User prompted survey will show without random selection.",
                    throttler.canShowSurvey());
        }
    }

    @Test
    @CommandLineFlags.Add(ChromeSwitches.CHROME_FORCE_ENABLE_SURVEY)
    public void testCommandLineForceEnableSurvey() {
        RiggedSurveyThrottler throttler =
                new RiggedSurveyThrottler(/* randomlySelected= */ false, /* date= */ 1);
        try (HistogramWatcher ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Survey.SurveyFilteringResults",
                        FilteringResult.FORCE_SURVEY_ON_COMMAND_PRESENT)) {
            assertTrue("Survey should be enabled by commandline flag.", throttler.canShowSurvey());
        }
    }

    @Test
    public void testProfileTooNew() {
        SurveyConfig config =
                newSurveyConfig(TEST_TRIGGER_ID, ProfileAgeRequirement.ONE_MONTH_OR_OLDER);
        long now = System.currentTimeMillis();
        long tenDaysAgo = now - 10L * 24 * 60 * 60 * 1000;
        RiggedSurveyThrottler throttler =
                new RiggedSurveyThrottler(
                        /* randomlySelected= */ true,
                        /* year= */ 2023,
                        /* month= */ 0,
                        /* date= */ 1,
                        config,
                        tenDaysAgo);

        try (HistogramWatcher ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Survey.SurveyFilteringResults", FilteringResult.PROFILE_TOO_NEW)) {
            assertFalse("Survey shouldn't shown for new profiles.", throttler.canShowSurvey());
        }
    }

    @Test
    public void testProfileOldEnough() {
        SurveyConfig config =
                newSurveyConfig(TEST_TRIGGER_ID, ProfileAgeRequirement.ONE_MONTH_OR_OLDER);
        long now = System.currentTimeMillis();
        long fortyDaysAgo = now - 40L * 24 * 60 * 60 * 1000;
        RiggedSurveyThrottler throttler =
                new RiggedSurveyThrottler(
                        /* randomlySelected= */ true,
                        /* year= */ 2023,
                        /* month= */ 0,
                        /* date= */ 1,
                        config,
                        fortyDaysAgo);

        try (HistogramWatcher ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Survey.SurveyFilteringResults",
                        FilteringResult.USER_SELECTED_FOR_SURVEY)) {
            assertTrue("Survey should be shown for old profiles.", throttler.canShowSurvey());
        }
    }

    @Test
    public void testProfileAnyAge() {
        SurveyConfig config = newSurveyConfig(TEST_TRIGGER_ID, ProfileAgeRequirement.ANY_AGE);
        long now = System.currentTimeMillis();
        long tenDaysAgo = now - 10L * 24 * 60 * 60 * 1000;
        RiggedSurveyThrottler throttler =
                new RiggedSurveyThrottler(
                        /* randomlySelected= */ true,
                        /* year= */ 2023,
                        /* month= */ 0,
                        /* date= */ 1,
                        config,
                        tenDaysAgo);

        try (HistogramWatcher ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Survey.SurveyFilteringResults",
                        FilteringResult.USER_SELECTED_FOR_SURVEY)) {
            assertTrue(
                    "Survey should be shown for any age if requirement is ANY_AGE.",
                    throttler.canShowSurvey());
        }
    }

    @Test
    public void testEncodeDateImpl() {
        Calendar calendar = Calendar.getInstance();

        calendar.set(2020, Calendar.JANUARY, 1);
        int dateJan1st2020 = SurveyThrottler.getEncodedDateImpl(calendar);
        calendar.set(2020, Calendar.FEBRUARY, 1);
        int dateFeb1st2020 = SurveyThrottler.getEncodedDateImpl(calendar);
        assertEquals(
                "Date in between encoded dates is wrong.", 31, dateFeb1st2020 - dateJan1st2020);

        calendar.set(2019, Calendar.DECEMBER, 31);
        int dateDec31th2019 = SurveyThrottler.getEncodedDateImpl(calendar);
        assertEquals(
                "The last date has a gap for non-leap year. This is expected.",
                2,
                dateJan1st2020 - dateDec31th2019);

        calendar.set(2020, Calendar.DECEMBER, 31);
        int dateDec31th2020 = SurveyThrottler.getEncodedDateImpl(calendar);
        calendar.set(2021, Calendar.JANUARY, 1);
        int dateJan1st2021 = SurveyThrottler.getEncodedDateImpl(calendar);
        assertEquals(
                "The last date has no gap for leap year.", 1, dateJan1st2021 - dateDec31th2020);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testMetadataIsPerProfile() {
        Profile profile1 = TestProfile.createRegular("Profile 1");
        int date = 1;

        RiggedSurveyThrottler defaultThrottler =
                new RiggedSurveyThrottler(
                        mProfile,
                        /* randomlySelected= */ true,
                        TEST_YEAR,
                        TEST_MONTH,
                        date,
                        newSurveyConfig(TEST_TRIGGER_ID, false),
                        0);
        assertTrue("Survey should be shown in Default.", defaultThrottler.canShowSurvey());
        defaultThrottler.recordSurveyPromptDisplayed();

        RiggedSurveyThrottler defaultThrottlerAgain =
                new RiggedSurveyThrottler(
                        mProfile,
                        /* randomlySelected= */ true,
                        TEST_YEAR,
                        TEST_MONTH,
                        date + 1,
                        newSurveyConfig(TEST_TRIGGER_ID, false),
                        0);
        assertFalse(
                "Survey should not be shown again in Default.",
                defaultThrottlerAgain.canShowSurvey());

        RiggedSurveyThrottler profile1ThrottlerSameDay =
                new RiggedSurveyThrottler(
                        profile1,
                        /* randomlySelected= */ true,
                        TEST_YEAR,
                        TEST_MONTH,
                        date,
                        newSurveyConfig(TEST_TRIGGER_ID, false),
                        0);
        try (HistogramWatcher ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Survey.SurveyFilteringResults",
                        FilteringResult.USER_SELECTED_FOR_SURVEY)) {
            assertTrue(
                    "Survey displayed in Default should not throttle Profile 1 on the same day.",
                    profile1ThrottlerSameDay.canShowSurvey());
        }

        RiggedSurveyThrottler profile1ThrottlerNextDay =
                new RiggedSurveyThrottler(
                        profile1,
                        /* randomlySelected= */ true,
                        TEST_YEAR,
                        TEST_MONTH,
                        date + 1,
                        newSurveyConfig(TEST_TRIGGER_ID, false),
                        0);
        try (HistogramWatcher ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Survey.SurveyFilteringResults",
                        FilteringResult.USER_SELECTED_FOR_SURVEY)) {
            assertTrue(
                    "Survey displayed in Default should not throttle Profile 1 on the next day.",
                    profile1ThrottlerNextDay.canShowSurvey());
        }
    }

    private void setSurveyLastRequestedDate(String triggerId, int value) {
        mSurveyMetadata.writeInt(SurveyMetadata.KEY_PREFIX_DATE_DICE_ROLLED + triggerId, value);
    }

    private int getSurveyLastRequestedDate(String triggerId) {
        return mSurveyMetadata.readInt(SurveyMetadata.KEY_PREFIX_DATE_DICE_ROLLED + triggerId, -1);
    }

    private static SurveyConfig newSurveyConfig(String triggerId, boolean userPrompted) {
        return new SurveyConfig(
                "trigger",
                triggerId,
                0.5f,
                userPrompted,
                new String[0],
                new String[0],
                RequestedBrowserType.REGULAR,
                ProfileAgeRequirement.ANY_AGE);
    }

    private static SurveyConfig newSurveyConfig(
            String triggerId, @ProfileAgeRequirement int profileAgeRequirement) {
        return new SurveyConfig(
                "trigger",
                triggerId,
                0.5f,
                false,
                new String[0],
                new String[0],
                RequestedBrowserType.REGULAR,
                profileAgeRequirement);
    }

    /** Test class used to test the rate limiting logic for {@link SurveyThrottler}. */
    private class RiggedSurveyThrottler extends SurveyThrottler {
        private final boolean mRandomlySelected;
        private final Calendar mCalendar;

        RiggedSurveyThrottler(
                Profile profile,
                boolean randomlySelected,
                int year,
                int month,
                int date,
                SurveyConfig config,
                long profileCreationTimeMs) {
            super(config, profile, profileCreationTimeMs);

            mRandomlySelected = randomlySelected;
            mCalendar = Calendar.getInstance();
            mCalendar.set(year, month, date);
        }

        RiggedSurveyThrottler(
                boolean randomlySelected, int year, int month, int date, SurveyConfig config) {
            this(randomlySelected, year, month, date, config, 0);
        }

        RiggedSurveyThrottler(
                boolean randomlySelected,
                int year,
                int month,
                int date,
                SurveyConfig config,
                long profileCreationTimeMs) {
            this(mProfile, randomlySelected, year, month, date, config, profileCreationTimeMs);
        }

        RiggedSurveyThrottler(boolean randomlySelected, int date, String triggerId) {
            this(randomlySelected, TEST_YEAR, TEST_MONTH, date, newSurveyConfig(triggerId, false));
        }

        RiggedSurveyThrottler(boolean randomlySelected, int date) {
            this(randomlySelected, date, TEST_TRIGGER_ID);
        }

        @Override
        boolean isSelectedWithByRandom() {
            return mRandomlySelected;
        }

        @Override
        int getEncodedDate() {
            return getEncodedDateImpl(mCalendar);
        }
    }
}
