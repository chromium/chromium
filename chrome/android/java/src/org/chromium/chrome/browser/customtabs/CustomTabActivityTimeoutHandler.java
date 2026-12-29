// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.app.ActivityOptions;
import android.app.PendingIntent;
import android.content.Context;
import android.os.Bundle;
import android.os.PowerManager;

import org.chromium.base.ApiCompatibilityUtils;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.Log;
import org.chromium.base.SysUtils;
import org.chromium.base.TimeUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.customtabs.CustomTabsTimeoutOutcome.CustomTabsResetTimeoutOutcome;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatures;

import java.util.concurrent.TimeUnit;

/**
 * Handles the timeout logic for {@link CustomTabActivity}. When a timeout is specified in the
 * intent, this class will finish the activity if the user leaves the app and returns after the
 * timeout has elapsed.
 */
@NullMarked
class CustomTabActivityTimeoutHandler {

    private static final String TAG = "CustomTabTimeout";

    /**
     * An extra that can be used to provide a timeout in minutes. If the user leaves the app and
     * returns after the timeout has elapsed, the activity will be finished. This extra allows for
     * embedding apps to experiment with the timeout.
     */
    static final String EXTRA_TIMEOUT_MINUTES =
            "org.chromium.chrome.browser.customtabs.EXTRA_TIMEOUT_MINUTES_ENABLED";

    /**
     * An extra that can be used to provide a pending intent to be sent to the embedder when the
     * timeout is elapsed. If the pending intent is not specified, the activity will be finished
     * directly.
     */
    static final String EXTRA_TIMEOUT_PENDING_INTENT =
            "org.chromium.chrome.browser.customtabs.EXTRA_TIMEOUT_PENDING_INTENT";

    static final String KEY_LEAVE_TIMESTAMP = "CustomTabActivity.leave_timestamp";

    private final Runnable mFinishActivityRunnable;
    private final boolean mIsTimeoutEnabled;
    private final int mTimeoutMinutes;
    private boolean mOutcomeRecorded;

    @Nullable private final PendingIntent mEmbedderClosingIntent;
    @Nullable private final PowerManager mPowerManager;

    // Timestamp of when the user left the activity, used for timeout logic.
    private long mLeaveTimestamp = -1;
    // Whether the activity is launching an external activity.
    private boolean mIsLaunchingExternalActivity;

    CustomTabActivityTimeoutHandler(
            Context context,
            Runnable finishActivityRunnable,
            BrowserServicesIntentDataProvider intentDataProvider) {
        mIsTimeoutEnabled = isTimeoutEnabled(intentDataProvider);

        // Always set after mIsTimeoutEnabled
        mTimeoutMinutes = getTimeoutMinutes(intentDataProvider);
        mEmbedderClosingIntent = getEmbedderClosingIntent(intentDataProvider);
        mFinishActivityRunnable = finishActivityRunnable;

        if (mIsTimeoutEnabled && ChromeFeatureList.sCctEarlyInitPowerManager.isEnabled()) {
            mPowerManager = (PowerManager) context.getSystemService(Context.POWER_SERVICE);
        } else {
            mPowerManager = null;
        }
    }

    /** To be called from {@link Activity#onStart()}. */
    void onStart() {
        if (!mIsTimeoutEnabled) return;

        // Reset the flag when the activity is started.
        mIsLaunchingExternalActivity = false;
    }

    /** To be called from {@link Activity#onStop()}. */
    void onStop(Context context) {
        if (!mIsTimeoutEnabled) return;

        // Reset the outcome recorded flag for a new leave cycle. This ensures that an outcome
        // can be recorded when the user returns or the activity is destroyed.
        mOutcomeRecorded = false;

        PowerManager powerManager;
        if (ChromeFeatureList.sCctEarlyInitPowerManager.isEnabled()) {
            powerManager = mPowerManager;
        } else {
            powerManager = (PowerManager) context.getSystemService(Context.POWER_SERVICE);
        }
        boolean isLockingScreenAction = powerManager != null && !powerManager.isInteractive();

        if (isLockingScreenAction) {
            Log.d(TAG, "onStop: Locking screen, not starting timeout.");
            return;
        }

        if (mIsLaunchingExternalActivity) {
            Log.d(TAG, "onStop: Intenting to new activity, not starting timeout.");
            return;
        }

        if (isActivityChangingConfigurations(context)) {
            Log.d(TAG, "onStop: Changing configurations, not starting timeout.");
            return;
        }

        if (mLeaveTimestamp == -1) {
            mLeaveTimestamp = TimeUtils.elapsedRealtimeMillis();
            Log.d(TAG, "onStop: User leaving task, timeout timer started.");
        }
    }

    /** To be called from {@link Activity#onResume()}. */
    void onResume(Context context) {
        if (!mIsTimeoutEnabled) return;

        if (isApplicationInBackground()) {
            Log.d(TAG, "onResume: Application is in background, skipping timeout.");
            return;
        }

        Log.d(TAG, "onResume: Triggering timeout check, timeoutMinutes: %d", mTimeoutMinutes);
        handleTimeout(context);
    }

    /**
     * Sets a flag indicating whether the CustomTabActivity is launching an external activity. This
     * is used in {@link #onStop(Context)} to determine if the timeout timer should be started.
     */
    void setLaunchingExternalActivity(boolean isLaunchingExternalActivity) {
        if (!mIsTimeoutEnabled) return;

        Log.d(TAG, "setLaunchingExternalActivity: %s", isLaunchingExternalActivity);
        mIsLaunchingExternalActivity = isLaunchingExternalActivity;
    }

    /**
     * Checks if the timeout has elapsed since the user left the activity and finishes it if it has.
     */
    private void handleTimeout(Context context) {
        // If a timeout is specified and the user had previously left the activity.
        if (mLeaveTimestamp != -1) {
            long timeoutMillis = TimeUnit.MINUTES.toMillis(mTimeoutMinutes);
            long elapsedTime = TimeUtils.elapsedRealtimeMillis() - mLeaveTimestamp;

            long elapsedTimeInMinutes = TimeUnit.MILLISECONDS.toMinutes(elapsedTime);
            RecordHistogram.recordExactLinearHistogram(
                    "CustomTabs.ResetTimeout.ElapsedTimeInMinutesOnReturn",
                    (int) elapsedTimeInMinutes,
                    180);

            if (elapsedTime >= timeoutMillis) {
                mLeaveTimestamp = -1;
                // Finish the activity if the timeout has elapsed. If an embedder closing intent is
                // specified, send it, otherwise finish the activity.
                if (mEmbedderClosingIntent != null) {
                    try {
                        ActivityOptions options = ActivityOptions.makeBasic();
                        ApiCompatibilityUtils.setActivityOptionsBackgroundActivityStartAllowAlways(
                                options);
                        mEmbedderClosingIntent.send(
                                context,
                                /* code= */ 0,
                                /* intent= */ null,
                                /* onFinished= */ null,
                                /* handler= */ null,
                                /* requiredPermissions= */ null,
                                /* options= */ options.toBundle());
                        record(CustomTabsResetTimeoutOutcome.RESET_TRIGGERED_INTENT);
                    } catch (PendingIntent.CanceledException e) {
                        Log.e(TAG, "Failed to send embedder intent: %s", e);
                        mFinishActivityRunnable.run();
                        record(CustomTabsResetTimeoutOutcome.RESET_TRIGGERED_FALLBACK);
                    }
                    return;
                } else {
                    mFinishActivityRunnable.run();
                    record(CustomTabsResetTimeoutOutcome.RESET_TRIGGERED_FALLBACK);
                }
            } else {
                record(CustomTabsResetTimeoutOutcome.RETURNED_BEFORE_TIMEOUT);
            }
        }
        // Reset the timestamp after checking to ensure the timeout logic only runs once per leave.
        mLeaveTimestamp = -1;
    }

    /** To be called from {@link Activity#onSaveInstanceState(Bundle)}. */
    void onSaveInstanceState(Bundle outState) {
        if (mIsTimeoutEnabled && mLeaveTimestamp != -1) {
            outState.putLong(KEY_LEAVE_TIMESTAMP, mLeaveTimestamp);
        }
    }

    /** To be called from {@link Activity#onCreate(Bundle)} or similar. */
    void restoreInstanceState(@Nullable Bundle savedInstanceState) {
        if (mIsTimeoutEnabled && savedInstanceState != null) {
            mLeaveTimestamp = savedInstanceState.getLong(KEY_LEAVE_TIMESTAMP, -1);
        }
    }

    /** To be called from {@link Activity#onDestroy()}. */
    void onDestroy(Context context) {
        // If the activity is destroyed without the timeout being triggered, record it as a manual
        // close.
        if (mIsTimeoutEnabled && !isActivityChangingConfigurations(context)) {
            record(CustomTabsResetTimeoutOutcome.SESSION_CLOSED_MANUALLY);
        }
    }

    private void record(@CustomTabsResetTimeoutOutcome int outcome) {
        if (mOutcomeRecorded) return;

        CustomTabsTimeoutOutcome.record(outcome);
        mOutcomeRecorded = true;
    }

    private boolean isTimeoutEnabled(BrowserServicesIntentDataProvider intentDataProvider) {
        return intentDataProvider.getTimeoutMinutes() != null
                && ChromeFeatures.CCTResetTimeoutAllowed.isEnabled();
    }

    private int getTimeoutMinutes(BrowserServicesIntentDataProvider intentDataProvider) {
        if (!mIsTimeoutEnabled) {
            return 0;
        }

        // If the override timeout is set to a positive value, use that instead of the embedder
        // value.
        // CCTResetTimeoutMinutesOverride should only be set to a positive value in Chrome for
        // override/testing purposes.
        if (ChromeFeatures.CCTResetTimeoutMinutesOverride.getValue() > 0) {
            return ChromeFeatures.CCTResetTimeoutMinutesOverride.getValue();
        }

        // Otherwise, use the embedder value if it is set. The minimum timeout allowed for Chrome is
        // 30 minutes.
        return Math.max(
                assumeNonNull(intentDataProvider.getTimeoutMinutes()),
                ChromeFeatures.CCTResetMinimumTimeoutMinutesAllowed.getValue());
    }

    private @Nullable PendingIntent getEmbedderClosingIntent(
            BrowserServicesIntentDataProvider intentDataProvider) {
        return mIsTimeoutEnabled ? intentDataProvider.getTimeoutPendingIntent() : null;
    }

    private static boolean isSkipConfigurationChangesEnabled() {
        return ChromeFeatureList.sCctResetTimeoutSkipConfigurationChanges.isEnabled();
    }

    private static boolean isActivityChangingConfigurations(Context context) {
        if (!isSkipConfigurationChangesEnabled()) {
            return false;
        }
        return context instanceof Activity activity && activity.isChangingConfigurations();
    }

    private static boolean isApplicationInBackground() {
        if (!isSkipConfigurationChangesEnabled()) {
            return false;
        }
        return !ApplicationStatus.hasVisibleActivities() || SysUtils.isProcessInBackground();
    }
}
