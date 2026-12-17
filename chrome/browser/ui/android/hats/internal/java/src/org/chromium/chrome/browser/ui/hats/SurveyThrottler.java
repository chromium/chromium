// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.hats;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.CommandLine;
import org.chromium.base.ThreadUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.browser_ui.util.date.CalendarFactory;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.Calendar;
import java.util.Random;
import java.util.concurrent.TimeUnit;

/**
 * Class used to check whether survey can be shown based on metadata. The class is also responsible
 * to collect survey related information, and update the metadata for a triggerId.
 *
 * <p>Internally, the class checks criteria(s) for the given trggerId and global state. If all the
 * throttling checks passed, the instance will perform a dice roll to decide if the survey can show
 * based on the probability.
 */
@NullMarked
public class SurveyThrottler {
    private static final int MIN_DAYS_BETWEEN_ANY_PROMPT_DISPLAYED = 180;
    private static final long THIRTY_DAYS_MS = TimeUnit.DAYS.toMillis(30);

    /**
     * Reasons that the user was rejected from being selected for a survey Note: these values cannot
     * change and must match the SurveyFilteringResult enum in enums.xml because they're written to
     * logs.
     */
    @IntDef({
        FilteringResult.SURVEY_PROMPT_ALREADY_DISPLAYED,
        FilteringResult.FORCE_SURVEY_ON_COMMAND_PRESENT,
        FilteringResult.USER_ALREADY_SAMPLED_TODAY,
        FilteringResult.MAX_NUMBER_MISSING,
        FilteringResult.ROLLED_NON_ZERO_NUMBER,
        FilteringResult.USER_SELECTED_FOR_SURVEY,
        FilteringResult.FIRST_TIME_USER,
        FilteringResult.USER_PROMPT_SURVEY,
        FilteringResult.OTHER_SURVEY_DISPLAYED_RECENTLY,
        FilteringResult.PROFILE_TOO_NEW,
        FilteringResult.NUM_ENTRIES
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface FilteringResult {
        int SURVEY_PROMPT_ALREADY_DISPLAYED = 0;
        int FORCE_SURVEY_ON_COMMAND_PRESENT = 2;
        int USER_ALREADY_SAMPLED_TODAY = 3;
        int MAX_NUMBER_MISSING = 4;
        int ROLLED_NON_ZERO_NUMBER = 5;
        int USER_SELECTED_FOR_SURVEY = 6;
        int FIRST_TIME_USER = 8;
        int USER_PROMPT_SURVEY = 9;
        int OTHER_SURVEY_DISPLAYED_RECENTLY = 10;
        int PROFILE_TOO_NEW = 11;

        // Number of entries
        int NUM_ENTRIES = 12;
    }

    private final SurveyConfig mSurveyConfig;
    private final Profile mProfile;
    private final long mProfileCreationTimeMs;
    private @MonotonicNonNull SurveyMetadata mMetadata;

    /**
     * @param config Survey config associated with the throttler.
     * @param profile The regular (non-OTR) profile whose survey metadata is used for throttling.
     * @param profileCreationTimeMs The creation time of the profile in ms.
     */
    SurveyThrottler(SurveyConfig config, Profile profile, long profileCreationTimeMs) {
        mSurveyConfig = config;
        mProfile = profile;
        mProfileCreationTimeMs = profileCreationTimeMs;
    }

    /**
     * @return Whether the given survey can be shown.
     */
    public boolean canShowSurvey() {
        // Assert to be run on the background thread, since reading calendar can be a blocking call.
        ThreadUtils.assertOnBackgroundThread();

        if (isSurveyForceEnabled()) {
            recordSurveyFilteringResult(FilteringResult.FORCE_SURVEY_ON_COMMAND_PRESENT);
            return true;
        }

        if (mSurveyConfig.mProfileAgeRequirement == ProfileAgeRequirement.ONE_MONTH_OR_OLDER) {
            long ageMs = System.currentTimeMillis() - mProfileCreationTimeMs;
            if (ageMs < THIRTY_DAYS_MS) {
                recordSurveyFilteringResult(FilteringResult.PROFILE_TOO_NEW);
                return false;
            }
        }

        // Ignore the random selection since it's a user prompt survey.
        if (mSurveyConfig.mUserPrompted) {
            // Warm up the side store on this background thread so recordSurveyPromptDisplayed() on
            // the UI thread does not block on disk I/O.
            SurveyMetadata.getSharedPrefs(mProfile)
                    .contains(SurveyMetadata.KEY_LAST_PROMPT_DISPLAYED_DATE);
            recordSurveyFilteringResult(FilteringResult.USER_PROMPT_SURVEY);
            return true;
        }

        return isRandomlySelectedForSurvey();
    }

    /** Logs in the profile's SharedPreferences that the survey prompt was displayed. */
    public void recordSurveyPromptDisplayed() {
        getMetadata().setPromptDisplayed();
    }

    private boolean doesCooldownApply() {
        int today = getMetadata().getCurrentDate();
        return today - getMetadata().getLastPromptDisplayedDateForAnySurvey()
                < MIN_DAYS_BETWEEN_ANY_PROMPT_DISPLAYED;
    }

    /**
     * Rolls a random number to see if the user was eligible for the survey. The user will skip the
     * roll if: 1. User is a first time user; 2. User has performed the roll for the survey today;
     * 3. Max number is not setup correctly.
     *
     * @return Whether the user is eligible (i.e. the random number rolled was 0).
     */
    private boolean isRandomlySelectedForSurvey() {
        int lastDiceRolledDate = getMetadata().getSurveyLastDiceRolledDate();
        int today = getMetadata().getCurrentDate();
        if (lastDiceRolledDate == today) {
            recordSurveyFilteringResult(FilteringResult.USER_ALREADY_SAMPLED_TODAY);
            return false;
        }

        if (mSurveyConfig.mProbability <= 0) {
            recordSurveyFilteringResult(FilteringResult.MAX_NUMBER_MISSING);
            return false;
        }

        // Do not roll when current survey is displayed previously.
        // TODO(crbug.com/40759323): Support configure display survey again by the client.
        if (getMetadata().getLastPromptDisplayedDate() > 0) {
            recordSurveyFilteringResult(FilteringResult.SURVEY_PROMPT_ALREADY_DISPLAYED);
            return false;
        }

        if (doesCooldownApply()) {
            recordSurveyFilteringResult(FilteringResult.OTHER_SURVEY_DISPLAYED_RECENTLY);
            return false;
        }

        getMetadata().setDiceRolled();
        if (isSelectedWithByRandom()) {
            recordSurveyFilteringResult(FilteringResult.USER_SELECTED_FOR_SURVEY);
            return true;
        } else {
            recordSurveyFilteringResult(FilteringResult.ROLLED_NON_ZERO_NUMBER);
            return false;
        }
    }

    private SurveyMetadata getMetadata() {
        // Create the metadata lazily since getEncodedDate might be blocking.
        if (mMetadata == null) {
            mMetadata =
                    new SurveyMetadata(mProfile, mSurveyConfig.mTriggerId, this::getEncodedDate);
        }
        return mMetadata;
    }

    @VisibleForTesting
    boolean isSelectedWithByRandom() {
        return new Random().nextFloat() <= mSurveyConfig.mProbability;
    }

    /**
     * Return the encoded date as int based on the current year and day of year from the calendar.
     */
    @VisibleForTesting
    int getEncodedDate() {
        return getEncodedDateImpl(CalendarFactory.get());
    }

    static int getEncodedDateImpl(Calendar calendar) {
        return calendar.get(Calendar.YEAR) * 366 + calendar.get(Calendar.DAY_OF_YEAR);
    }

    private static void recordSurveyFilteringResult(@FilteringResult int value) {
        // TODO(crbug.com/40283353): Add per-survey metrics.
        RecordHistogram.recordEnumeratedHistogram(
                "Android.Survey.SurveyFilteringResults", value, FilteringResult.NUM_ENTRIES);
    }

    /** @return Whether survey is enabled by command line flag. */
    private static boolean isSurveyForceEnabled() {
        return CommandLine.getInstance().hasSwitch(ChromeSwitches.CHROME_FORCE_ENABLE_SURVEY);
    }
}
