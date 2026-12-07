// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.reader_mode;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.ObserverList;
import org.chromium.base.ResettersForTesting;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileKeyedMap;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;

import java.util.concurrent.TimeUnit;

/**
 * A class to manage rate limiting of the reader mode contextual page action (CPA). This works by:
 *
 * <ol>
 *   <li>Allowing a certain number of CPA show events (READER_MODE_ACTION_SHOW_COUNT) within a
 *       certain window of time (READER_MODE_ACTION_FIRST_SHOWN_TIMESTAMP).
 *   <li>If the READER_MODE_ACTION_SHOW_COUNT exceeds {@link #CPA_SHOW_LIMIT} within {@link
 *       #TRACKING_WINDOW_MS}, then the CPA is temporarily suppressed for {@link
 *       #SUPPRESSION_WINDOW_MS} (READER_MODE_ACTION_SUPPRESSION_END_TIMESTAMP).
 *   <li>If ReaderModeCpaReentry is disabled and the CPA is temporarily suppressed at least {@link
 *       #SUPPRESSION_LIMIT} times (READER_MODE_ACTION_SUPPRESSION_COUNT), then it is permanently
 *       suppressed.
 * </ol>
 *
 * <p>When {@link ChromeFeatureList#READER_MODE_CPA_SNOOZE_POLICY} is enabled, the show limit,
 * temporary suppression window, accessibility opt-in bypass, and accessibility opt-in requirement
 * are controlled by its feature parameters instead of the hardcoded constants.
 *
 * <p>The rate limiting state is stored in the profile's prefs. Off-the-record profiles share the
 * state of their original profile.
 */
@NullMarked
public class ReaderModeActionRateLimiter {
    private static final int INVALID_TIME = -1;

    /** The number of times the CPA can be shown without interaction before being suppressed. */
    @VisibleForTesting static final int CPA_SHOW_LIMIT = 3;

    /** The window of time to track the CPA being shown in milliseconds. */
    @VisibleForTesting static final long TRACKING_WINDOW_MS = TimeUnit.DAYS.toMillis(1);

    /**
     * The number of times that the CPA can be temporarily suppressed before being permanently
     * suppressed.
     */
    @VisibleForTesting static final int SUPPRESSION_LIMIT = 3;

    /**
     * The window of time to suppress the CPA after it's been shown without interaction in
     * milliseconds.
     */
    @VisibleForTesting static final long SUPPRESSION_WINDOW_MS = TimeUnit.DAYS.toMillis(3);

    private static final ProfileKeyedMap<ReaderModeActionRateLimiter> sProfileMap =
            new ProfileKeyedMap<>(
                    ProfileKeyedMap.ProfileSelection.REDIRECTED_TO_ORIGINAL,
                    ProfileKeyedMap.noRequiredCleanupAction());

    private static @Nullable ReaderModeActionRateLimiter sInstanceForTesting;

    private final ObserverList<Observer> mObservers = new ObserverList<>();
    private final PrefService mPrefs;

    public interface Observer {
        /** Called when the contextual page action was just shown. */
        default void onActionShown() {}
    }

    /**
     * Returns the rate limiter for the given profile. Off-the-record profiles use the rate limiter
     * of their original profile.
     */
    public static ReaderModeActionRateLimiter getInstance(Profile profile) {
        if (sInstanceForTesting != null) return sInstanceForTesting;
        return sProfileMap.getForProfile(profile, ReaderModeActionRateLimiter::new);
    }

    private ReaderModeActionRateLimiter(Profile profile) {
        mPrefs = UserPrefs.get(profile);
    }

    /** Adds an observer */
    public void addObserver(Observer obs) {
        mObservers.addObserver(obs);
    }

    /** Removes an observer */
    public void removeObserver(Observer obs) {
        mObservers.removeObserver(obs);
    }

    /**
     * Checks if the reader mode action should be suppressed.
     *
     * @param isA11yOptedIn Whether the accessibility simplified view setting is enabled.
     * @return True if the action should be suppressed, false otherwise.
     */
    public boolean isActionSuppressed(boolean isA11yOptedIn) {
        if (!isA11yOptedIn && isA11yOptInRequired()) {
            return true;
        }
        if (isA11yOptedIn && doesA11yOptInBypassLimit()) {
            return false;
        }
        if (getShowLimit() <= 0 || getSuppressionWindowMs() <= 0) {
            return false;
        }

        // With re-entry disabled, hitting SUPPRESSION_LIMIT blocks the action permanently, since
        // nothing resets the count.
        if (!ChromeFeatureList.isEnabled(ChromeFeatureList.READER_MODE_CPA_REENTRY)
                && mPrefs.getInteger(Pref.READER_MODE_ACTION_SUPPRESSION_COUNT)
                        >= SUPPRESSION_LIMIT) {
            return true;
        }

        long suppressionEnd = mPrefs.getLong(Pref.READER_MODE_ACTION_SUPPRESSION_END_TIMESTAMP);
        return System.currentTimeMillis() < suppressionEnd;
    }

    /**
     * Called when the reader mode action is shown.
     *
     * @param isA11yOptedIn Whether the user has opted into Reader Mode via accessibility settings.
     */
    public void onActionShown(boolean isA11yOptedIn) {
        int showLimit = getShowLimit();
        long suppressionWindowMs = getSuppressionWindowMs();
        boolean bypassPrefUpdates =
                (isA11yOptedIn && doesA11yOptInBypassLimit())
                        || (!isA11yOptedIn && isA11yOptInRequired())
                        || showLimit <= 0
                        || suppressionWindowMs <= 0;
        if (!bypassPrefUpdates) {
            long now = System.currentTimeMillis();
            long suppressionEnd = mPrefs.getLong(Pref.READER_MODE_ACTION_SUPPRESSION_END_TIMESTAMP);
            if (now >= suppressionEnd) {
                // A previous suppression has expired, so start a clean cycle.
                if (suppressionEnd > 0) {
                    resetTemporarySuppression();
                }

                long firstShownTimestamp =
                        mPrefs.getLong(Pref.READER_MODE_ACTION_FIRST_SHOWN_TIMESTAMP);
                int showCount = mPrefs.getInteger(Pref.READER_MODE_ACTION_SHOW_COUNT);

                // The tracking window has elapsed, reset the variables.
                if (now - firstShownTimestamp > TRACKING_WINDOW_MS) {
                    showCount = 0;
                    firstShownTimestamp = INVALID_TIME;
                }

                // The tracking window is unset, use the current timestamp.
                if (firstShownTimestamp == INVALID_TIME) {
                    firstShownTimestamp = now;
                    mPrefs.setLong(
                            Pref.READER_MODE_ACTION_FIRST_SHOWN_TIMESTAMP, firstShownTimestamp);
                }

                showCount++;
                mPrefs.setInteger(Pref.READER_MODE_ACTION_SHOW_COUNT, showCount);
                if (showCount >= showLimit) {
                    startTemporarySuppression(suppressionWindowMs);
                }
            }
        }

        for (Observer obs : mObservers) {
            obs.onActionShown();
        }
    }

    /** Called when the reader mode action is clicked. */
    public void onActionClicked() {
        resetTemporarySuppression();
    }

    /**
     * Starts the temporary suppression window by:
     *
     * <ol>
     *   <li>Calculate the suppression ending timestamp, and store it.
     *   <li>Increment the number of times that the CPA has been suppressed and store it.
     * </ol>
     */
    private void startTemporarySuppression(long suppressionWindowMs) {
        long suppressionEnd = System.currentTimeMillis() + suppressionWindowMs;
        mPrefs.setLong(Pref.READER_MODE_ACTION_SUPPRESSION_END_TIMESTAMP, suppressionEnd);
        mPrefs.setInteger(
                Pref.READER_MODE_ACTION_SUPPRESSION_COUNT,
                mPrefs.getInteger(Pref.READER_MODE_ACTION_SUPPRESSION_COUNT) + 1);
    }

    /** Reset all temporary suppression variables. */
    private void resetTemporarySuppression() {
        mPrefs.clearPref(Pref.READER_MODE_ACTION_SHOW_COUNT);
        mPrefs.clearPref(Pref.READER_MODE_ACTION_FIRST_SHOWN_TIMESTAMP);
        mPrefs.clearPref(Pref.READER_MODE_ACTION_SUPPRESSION_END_TIMESTAMP);
    }

    private static int getShowLimit() {
        return ChromeFeatureList.sReaderModeCpaSnoozePolicy.isEnabled()
                ? ChromeFeatureList.sReaderModeCpaSnoozePolicyShowLimit.getValue()
                : CPA_SHOW_LIMIT;
    }

    private static long getSuppressionWindowMs() {
        return ChromeFeatureList.sReaderModeCpaSnoozePolicy.isEnabled()
                ? TimeUnit.HOURS.toMillis(
                        ChromeFeatureList.sReaderModeCpaSnoozePolicySnoozeHours.getValue())
                : SUPPRESSION_WINDOW_MS;
    }

    private static boolean doesA11yOptInBypassLimit() {
        return ChromeFeatureList.sReaderModeCpaSnoozePolicy.isEnabled()
                && ChromeFeatureList.sReaderModeCpaSnoozePolicyA11yOptInBypassesLimit.getValue();
    }

    private static boolean isA11yOptInRequired() {
        return ChromeFeatureList.sReaderModeCpaSnoozePolicy.isEnabled()
                && ChromeFeatureList.sReaderModeCpaSnoozePolicyRequireA11yOptIn.getValue();
    }

    // Testing methods.

    /** Makes {@link #getInstance(Profile)} return {@code instance} for every profile. */
    public static void setInstanceForTesting(@Nullable ReaderModeActionRateLimiter instance) {
        var oldInstance = sInstanceForTesting;
        sInstanceForTesting = instance;
        ResettersForTesting.register(() -> sInstanceForTesting = oldInstance);
    }
}
