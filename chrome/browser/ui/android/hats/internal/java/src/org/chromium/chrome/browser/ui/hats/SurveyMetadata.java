// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.hats;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.ResettersForTesting;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileSharedPreferences;

import java.util.function.Supplier;

/**
 * Helper class that holds the information for certain survey triggerId. Internally, this class
 * reads/ writes information into a per-profile {@link SharedPreferences} side store.
 */
@NullMarked
class SurveyMetadata {
    /**
     * Base name of the per-profile side store that stores survey metadata. The Default profile
     * keeps using the legacy file, while secondary profiles use a suffixed copy. See {@link
     * ProfileSharedPreferences#getSideStore(Profile, String)}.
     */
    private static final String SHARED_PREF_FILENAME = "pref_survey_meta_data";

    /** Key prefix for the date when the survey prompt is displayed for a certain triggerId. */
    @VisibleForTesting
    static final String KEY_PREFIX_DATE_PROMPT_DISPLAYED = "Chrome.Survey.Date.PromptDisplayed.";

    /** Key prefix for the date when a dice roll is performed for a certain triggerId. */
    @VisibleForTesting
    static final String KEY_PREFIX_DATE_DICE_ROLLED = "Chrome.Survey.Date.DiceRolled.";

    /** Key represent the last date any survey prompt is shown in a profile. */
    static final String KEY_LAST_PROMPT_DISPLAYED_DATE =
            "Chrome.Survey.Date.LastPromptDisplayedDate";

    private static final int INVALID_DATE = -1;
    private static @Nullable Integer sDateForTesting;

    /** Use the given date as the current date for testing purposes. */
    static void setDateForTesting(@Nullable Integer dateForTesting) {
        var originalDate = sDateForTesting;
        sDateForTesting = dateForTesting;
        ResettersForTesting.register(() -> sDateForTesting = originalDate);
    }

    static SharedPreferencesManager getSharedPrefs(Profile profile) {
        return ProfileSharedPreferences.getSideStore(profile, SHARED_PREF_FILENAME);
    }

    private final Profile mProfile;
    private final String mPrefKeyPromptDisplayedDate;
    private final String mPrefKeyDiceRolledDate;
    private final Supplier<Integer> mCurrentDateSupplier;
    private @MonotonicNonNull Integer mLastDiceRolledDate;
    private @MonotonicNonNull Integer mLastPromptDisplayedDate;
    private @MonotonicNonNull SharedPreferencesManager mSharedPrefs;

    /**
     * Internal class used by SurveyThrottler presenting survey metadata.
     *
     * @param profile The regular (non-OTR) profile whose survey metadata is read and written.
     * @param triggerId TriggerId for a certain survey. See {@link SurveyConfig}.
     * @param encodedDateSupplier The supplier that gives an encoded date.
     */
    SurveyMetadata(Profile profile, String triggerId, Supplier<Integer> encodedDateSupplier) {
        mProfile = profile;
        Integer dateForTesting = sDateForTesting;
        mCurrentDateSupplier = dateForTesting == null ? encodedDateSupplier : () -> dateForTesting;
        mPrefKeyPromptDisplayedDate = KEY_PREFIX_DATE_PROMPT_DISPLAYED + triggerId;
        mPrefKeyDiceRolledDate = KEY_PREFIX_DATE_DICE_ROLLED + triggerId;
    }

    /** Returns the last date any survey prompt was displayed for the profile. */
    int getLastPromptDisplayedDateForAnySurvey() {
        return getSharedPrefs().readInt(KEY_LAST_PROMPT_DISPLAYED_DATE, INVALID_DATE);
    }

    int getCurrentDate() {
        return mCurrentDateSupplier.get();
    }

    int getLastPromptDisplayedDate() {
        if (mLastPromptDisplayedDate == null) {
            mLastPromptDisplayedDate =
                    getSharedPrefs().readInt(mPrefKeyPromptDisplayedDate, INVALID_DATE);
        }
        return mLastPromptDisplayedDate;
    }

    int getSurveyLastDiceRolledDate() {
        if (mLastDiceRolledDate == null) {
            mLastDiceRolledDate = getSharedPrefs().readInt(mPrefKeyDiceRolledDate, INVALID_DATE);
        }
        return mLastDiceRolledDate;
    }

    void setDiceRolled() {
        if (mLastDiceRolledDate != null && mLastDiceRolledDate == getCurrentDate()) return;

        mLastDiceRolledDate = getCurrentDate();
        getSharedPrefs().writeInt(mPrefKeyDiceRolledDate, mLastDiceRolledDate);
    }

    void setPromptDisplayed() {
        if (mLastPromptDisplayedDate != null && mLastPromptDisplayedDate != INVALID_DATE) return;

        mLastPromptDisplayedDate = getCurrentDate();
        getSharedPrefs().writeInt(mPrefKeyPromptDisplayedDate, mLastPromptDisplayedDate);
        getSharedPrefs().writeInt(KEY_LAST_PROMPT_DISPLAYED_DATE, mLastPromptDisplayedDate);
    }

    private SharedPreferencesManager getSharedPrefs() {
        if (mSharedPrefs == null) {
            mSharedPrefs = getSharedPrefs(mProfile);
        }
        return mSharedPrefs;
    }
}
