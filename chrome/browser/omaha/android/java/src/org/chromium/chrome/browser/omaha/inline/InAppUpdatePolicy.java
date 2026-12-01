// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omaha.inline;

import android.app.ActivityManager;
import android.content.Context;
import android.text.TextUtils;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.CommandLine;
import org.chromium.base.DeviceInfo;
import org.chromium.base.Log;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.TimeUtils;
import org.chromium.base.version_info.VersionInfo;
import org.chromium.build.BuildConfig;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.gms.ChromiumPlayServicesAvailability;

import java.lang.annotation.ElementType;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.annotation.Target;
import java.util.concurrent.TimeUnit;

/**
 * Decides whether Chrome may offer a Play Core in-app update, and records the throttling state
 * those decisions depend on.
 *
 * <p>This class holds no Play Core state and shows no UI. It is the single place that reads the
 * feature flag, the device configuration and the persisted state (backoff timestamps, downloaded
 * flag), so that eligibility can be reasoned about, and tested, without depending on Play Core.
 *
 * <p>Three throttles are tracked independently, because they answer different questions:
 *
 * <ul>
 *   <li><b>Discovery</b>: the discovery prompt was shown, or the user declined to download an
 *       available update.
 *   <li><b>Restart</b>: the user declined to relaunch into an update already staged on the device.
 *   <li><b>Failure</b>: a download failed for reasons outside the user's control.
 * </ul>
 *
 * <p>Seeing the discovery prompt or declining a download says nothing about whether the user wants
 * to relaunch into an update that is already downloaded, so the discovery throttle deliberately
 * does not suppress the restart prompt.
 */
@NullMarked
public final class InAppUpdatePolicy {
    private static final String TAG = "InAppUpdateFlow";

    /** Command line switch that bypasses every eligibility guard and every backoff. */
    public static final String FORCE_IN_APP_UPDATE = "force-in-app-update";

    /**
     * Strategy used to prompt the user on deferred startup when a flexible update is available.
     * Both modes share the same eligibility, staleness, backoff, and startup-promo gates.
     */
    @IntDef({DiscoveryMode.MESSAGE, DiscoveryMode.PLAY_DIALOG})
    @Retention(RetentionPolicy.SOURCE)
    @Target(ElementType.TYPE_USE)
    public @interface DiscoveryMode {
        /** Default: enqueue a Chrome Message banner; tapping "Update" opens the Play dialog. */
        int MESSAGE = 0;

        /** Launch Google Play's flexible update consent dialog directly when Chrome UI is clear. */
        int PLAY_DIALOG = 1;
    }

    /**
     * Strategy used to install a downloaded update. The two modes are mutually exclusive: the
     * restart snackbar exists only because nothing else would install a staged update, so once the
     * background restart is on, the snackbar is off. The app menu "Update Chrome" item remains the
     * manual path in both modes.
     */
    @IntDef({RestartMode.SNACKBAR, RestartMode.BACKGROUND})
    @Retention(RetentionPolicy.SOURCE)
    public @interface RestartMode {
        /** Default: show the restart snackbar and wait for the user to tap Restart. */
        int SNACKBAR = 0;

        /** Install silently from a background job after the user leaves Chrome; no snackbar. */
        int BACKGROUND = 1;
    }

    @VisibleForTesting
    static final String PREF_KEY_DISCOVERY_BACKOFF =
            ChromePreferenceKeys.IN_APP_UPDATE_DISCOVERY_BACKOFF_TIMESTAMP;

    @VisibleForTesting
    static final String PREF_KEY_RESTART_BACKOFF =
            ChromePreferenceKeys.IN_APP_UPDATE_RESTART_BACKOFF_TIMESTAMP;

    @VisibleForTesting
    static final String PREF_KEY_FAILURE_BACKOFF =
            ChromePreferenceKeys.IN_APP_UPDATE_FAILURE_BACKOFF_TIMESTAMP;

    @VisibleForTesting
    static final String PREF_KEY_DOWNLOADED = ChromePreferenceKeys.IN_APP_UPDATE_DOWNLOADED;

    @VisibleForTesting
    static final String PREF_KEY_RESTART_TASK_SCHEDULED =
            ChromePreferenceKeys.IN_APP_UPDATE_RESTART_TASK_SCHEDULED;

    @VisibleForTesting static final String PARAM_DISCOVERY_MODE = "discovery_mode";

    @VisibleForTesting static final String DISCOVERY_MODE_MESSAGE = "message";

    @VisibleForTesting static final String DISCOVERY_MODE_PLAY_DIALOG = "play_dialog";

    @VisibleForTesting static final String PARAM_DISCOVERY_BACKOFF_HOURS = "prompt_backoff_hours";

    @VisibleForTesting
    static final String PARAM_RESTART_BACKOFF_HOURS = "restart_prompt_backoff_hours";

    @VisibleForTesting static final String PARAM_FAILURE_BACKOFF_HOURS = "failure_backoff_hours";

    @VisibleForTesting
    static final String PARAM_DISCOVERY_MIN_STALENESS_DAYS = "prompt_min_staleness_days";

    @VisibleForTesting
    static final String PARAM_BACKGROUND_RESTART_DELAY_MINUTES = "background_restart_delay_minutes";

    @VisibleForTesting
    static final String PARAM_BACKGROUND_RESTART_WINDOW_MINUTES =
            "background_restart_window_minutes";

    /**
     * Grace period after the user leaves Chrome before the background restart may run. Long enough
     * that a short detour to another app does not cost the user a cold start, short enough to keep
     * the patch gap small.
     */
    @VisibleForTesting static final int DEFAULT_BACKGROUND_RESTART_DELAY_MINUTES = 3;

    /**
     * Length of the window after the delay in which JobScheduler may run the task. When Chrome has
     * no live process, JobScheduler tends to wait for the end of the window, so this bounds the
     * latency in the dismiss-from-Recents case; it is kept short while still allowing batching.
     */
    @VisibleForTesting static final int DEFAULT_BACKGROUND_RESTART_WINDOW_MINUTES = 2;

    /**
     * How long to wait before offering a download again after the discovery prompt was shown or the
     * user declined the download.
     */
    @VisibleForTesting static final int DEFAULT_DISCOVERY_BACKOFF_HOURS = 24;

    /** How long to wait before re-offering a relaunch the user declined. */
    @VisibleForTesting static final int DEFAULT_RESTART_BACKOFF_HOURS = 24;

    /**
     * How long to wait before retrying after a failed download. Shorter than the discovery and
     * restart backoffs, because a failure is a transient system condition rather than a stated
     * preference. A failure does not shorten a discovery backoff that is already running because
     * the prompt was shown, so that backoff can outlast this one.
     */
    @VisibleForTesting static final int DEFAULT_FAILURE_BACKOFF_HOURS = 6;

    /**
     * Minimum number of days an update must have been available before Chrome offers it. Zero keeps
     * the prompt eligible as soon as Play reports an update, which preserves the behavior from
     * before this threshold existed.
     */
    @VisibleForTesting static final int DEFAULT_DISCOVERY_MIN_STALENESS_DAYS = 0;

    private static @Nullable Boolean sIsOfficialBuildForTesting;
    private static @Nullable Integer sProcessImportanceForTesting;

    private InAppUpdatePolicy() {}

    /** Overrides the branded official build guard in unit tests. */
    public static void setIsOfficialBuildForTesting(boolean isOfficial) {
        sIsOfficialBuildForTesting = isOfficial;
        ResettersForTesting.register(() -> sIsOfficialBuildForTesting = null);
    }

    /** Overrides the process memory importance reported to {@link #isForegroundServiceActive()}. */
    static void setProcessImportanceForTesting(int importance) {
        sProcessImportanceForTesting = importance;
        ResettersForTesting.register(() -> sProcessImportanceForTesting = null);
    }

    /**
     * Returns whether {@code --force-in-app-update} was passed. This bypasses every eligibility
     * guard and every backoff, and exists so the flow can be exercised on builds and devices that
     * would otherwise be ineligible.
     */
    public static boolean isForceUpdate() {
        return CommandLine.isInitialized()
                && CommandLine.getInstance().hasSwitch(FORCE_IN_APP_UPDATE);
    }

    /**
     * Returns whether the build, the device and the feature flag permit in-app updates at all.
     *
     * <p>This ignores throttling. Callers offering a prompt want {@link #isDiscoveryPromptAllowed}
     * or {@link #isRestartPromptAllowed} instead; this bare form is for user-initiated entry points
     * such as the app menu, which are never throttled.
     */
    public static boolean isEligible(Context context) {
        if (isForceUpdate()) {
            return true;
        }
        if (!isBrandedOfficialBuild()) {
            return false;
        }
        if (DeviceInfo.isAutomotive()) {
            return false;
        }
        // Check the flag first before calling {@link #isGooglePlayServicesAvailable}
        // to eliminate the unnecessary UI-thread IPC that may cause if the feature is disabled.
        if (!ChromeFeatureList.isEnabled(ChromeFeatureList.IN_APP_UPDATE_FLOW)) {
            return false;
        }
        return ChromiumPlayServicesAvailability.isGooglePlayServicesAvailable(context);
    }

    /**
     * Returns whether Chrome may offer to download an available update. False if the discovery
     * prompt was shown recently, the user recently declined an offer, or a download recently
     * failed.
     */
    public static boolean isDiscoveryPromptAllowed(Context context) {
        if (!isEligible(context)) {
            return false;
        }
        if (isBackoffActive(
                PREF_KEY_DISCOVERY_BACKOFF,
                PARAM_DISCOVERY_BACKOFF_HOURS,
                DEFAULT_DISCOVERY_BACKOFF_HOURS)) {
            Log.i(TAG, "Discovery prompt suppressed: recently shown or declined.");
            return false;
        }
        if (isBackoffActive(
                PREF_KEY_FAILURE_BACKOFF,
                PARAM_FAILURE_BACKOFF_HOURS,
                DEFAULT_FAILURE_BACKOFF_HOURS)) {
            Log.i(TAG, "Discovery prompt suppressed: a recent download failed.");
            return false;
        }
        return true;
    }

    /**
     * Returns whether Chrome may offer to relaunch into an update that is already downloaded and
     * staged. False only if the user recently declined such an offer; a declined or failed
     * <em>download</em> does not suppress this, because the payload is already on the device.
     */
    public static boolean isRestartPromptAllowed(Context context) {
        if (!isEligible(context)) {
            return false;
        }
        if (isBackoffActive(
                PREF_KEY_RESTART_BACKOFF,
                PARAM_RESTART_BACKOFF_HOURS,
                DEFAULT_RESTART_BACKOFF_HOURS)) {
            Log.i(TAG, "Restart prompt suppressed: user recently declined a relaunch.");
            return false;
        }
        return true;
    }

    /**
     * Returns whether an available update has been available long enough for Chrome to offer it.
     *
     * <p>Users with Play auto-update enabled usually receive an update within a few days, so
     * prompting them adds friction without closing the patch gap. Requiring a minimum age keeps the
     * discovery prompt focused on devices that would otherwise stay on the old version.
     *
     * <p>When the threshold is positive and Play does not report a staleness value, the prompt is
     * skipped, because the update's age cannot be shown to meet the threshold. This only gates the
     * automatic discovery prompt; the restart prompt and the app menu entry point are unaffected.
     *
     * @param stalenessDays Days since Play first reported the update to this device, as returned by
     *     {@code AppUpdateInfo#clientVersionStalenessDays()}, or null if Play did not report it.
     */
    public static boolean isStalenessThresholdMet(@Nullable Integer stalenessDays) {
        if (isForceUpdate()) {
            return true;
        }
        int minStalenessDays =
                ChromeFeatureList.getFieldTrialParamByFeatureAsInt(
                        ChromeFeatureList.IN_APP_UPDATE_FLOW,
                        PARAM_DISCOVERY_MIN_STALENESS_DAYS,
                        DEFAULT_DISCOVERY_MIN_STALENESS_DAYS);
        if (minStalenessDays <= 0) {
            return true;
        }
        if (stalenessDays == null) {
            Log.i(TAG, "Discovery prompt suppressed: update staleness unknown.");
            return false;
        }
        if (stalenessDays < minStalenessDays) {
            Log.i(
                    TAG,
                    "Discovery prompt suppressed: update available for %d of %d days.",
                    stalenessDays,
                    minStalenessDays);
            return false;
        }
        return true;
    }

    /**
     * Records that the discovery prompt was visible to the user. The prompt is not offered again
     * until the discovery backoff has passed, whether or not the user acted on it.
     */
    static void recordDiscoveryPromptShown() {
        writeTimestamp(PREF_KEY_DISCOVERY_BACKOFF);
    }

    /**
     * Records that the user declined to download an update by cancelling Play's consent dialog or
     * cancelling an in-progress download.
     */
    public static void recordUpdateDeclined() {
        writeTimestamp(PREF_KEY_DISCOVERY_BACKOFF);
    }

    /** Records that a download failed for reasons outside the user's control. */
    public static void recordDownloadFailed() {
        writeTimestamp(PREF_KEY_FAILURE_BACKOFF);
    }

    /** Records that the user declined to relaunch into a staged update. */
    public static void recordRestartDeclined() {
        writeTimestamp(PREF_KEY_RESTART_BACKOFF);
    }

    /**
     * Clears the restart throttle, so that a freshly completed download always gets one unthrottled
     * relaunch prompt.
     */
    public static void clearRestartBackoff() {
        ChromeSharedPreferences.getInstance().removeKey(PREF_KEY_RESTART_BACKOFF);
    }

    /**
     * Returns the configured {@link DiscoveryMode} from the feature flag parameter. Defaults to
     * {@link DiscoveryMode#MESSAGE} when the feature is disabled or the parameter is unset or
     * unrecognized.
     */
    public static @DiscoveryMode int getDiscoveryMode() {
        if (!ChromeFeatureList.isEnabled(ChromeFeatureList.IN_APP_UPDATE_FLOW)) {
            return DiscoveryMode.MESSAGE;
        }
        String mode =
                ChromeFeatureList.getFieldTrialParamByFeature(
                        ChromeFeatureList.IN_APP_UPDATE_FLOW, PARAM_DISCOVERY_MODE);
        if (TextUtils.isEmpty(mode) || DISCOVERY_MODE_MESSAGE.equalsIgnoreCase(mode)) {
            return DiscoveryMode.MESSAGE;
        }
        if (DISCOVERY_MODE_PLAY_DIALOG.equalsIgnoreCase(mode)) {
            return DiscoveryMode.PLAY_DIALOG;
        }
        Log.w(TAG, "Unknown discovery_mode '%s'; defaulting to message.", mode);
        return DiscoveryMode.MESSAGE;
    }

    /**
     * Returns the configured {@link RestartMode} from cached flags/params. Safe to call without
     * native initialized (uses {@code CachedFlag} and {@code StringCachedFeatureParam}).
     */
    public static @RestartMode int getRestartMode() {
        if (!ChromeFeatureList.sInAppUpdateFlow.isEnabled()) {
            return RestartMode.SNACKBAR;
        }
        if ("background".equalsIgnoreCase(ChromeFeatureList.sInAppUpdateRestartMode.getValue())) {
            return RestartMode.BACKGROUND;
        }
        return RestartMode.SNACKBAR;
    }

    /** Returns the delay in minutes before running the background restart task. */
    public static int getBackgroundRestartDelayMinutes() {
        // A misconfigured Finch value must not produce an invalid JobScheduler window.
        int delay =
                ChromeFeatureList.getFieldTrialParamByFeatureAsInt(
                        ChromeFeatureList.IN_APP_UPDATE_FLOW,
                        PARAM_BACKGROUND_RESTART_DELAY_MINUTES,
                        DEFAULT_BACKGROUND_RESTART_DELAY_MINUTES);
        return Math.max(0, delay);
    }

    /**
     * Returns the length in minutes of the window, starting after the delay, in which the
     * background restart task may run.
     */
    public static int getBackgroundRestartWindowMinutes() {
        // A misconfigured Finch value must not produce an invalid JobScheduler window.
        int window =
                ChromeFeatureList.getFieldTrialParamByFeatureAsInt(
                        ChromeFeatureList.IN_APP_UPDATE_FLOW,
                        PARAM_BACKGROUND_RESTART_WINDOW_MINUTES,
                        DEFAULT_BACKGROUND_RESTART_WINDOW_MINUTES);
        return Math.max(1, window);
    }

    /**
     * Returns whether an in-app update is currently downloaded and staged on disk awaiting install.
     */
    public static boolean isUpdateDownloaded() {
        return ChromeSharedPreferences.getInstance().readBoolean(PREF_KEY_DOWNLOADED, false);
    }

    /**
     * Sets whether an in-app update is currently downloaded and staged on disk awaiting install.
     */
    public static void setUpdateDownloaded(boolean downloaded) {
        ChromeSharedPreferences.getInstance().writeBoolean(PREF_KEY_DOWNLOADED, downloaded);
    }

    /** Returns whether a background restart task is currently scheduled. */
    static boolean isRestartTaskScheduled() {
        return ChromeSharedPreferences.getInstance()
                .readBoolean(PREF_KEY_RESTART_TASK_SCHEDULED, false);
    }

    /** Sets whether a background restart task is currently scheduled. */
    static void setRestartTaskScheduled(boolean scheduled) {
        ChromeSharedPreferences.getInstance()
                .writeBoolean(PREF_KEY_RESTART_TASK_SCHEDULED, scheduled);
    }

    /**
     * Returns whether Chrome currently holds an active foreground service (or higher process
     * importance such as a foreground activity).
     *
     * <p>Unlike {@link org.chromium.base.SysUtils#isProcessInBackground()}, which checks {@code >=
     * IMPORTANCE_CACHED} and is therefore false while a {@code JobScheduler} task runs ({@code
     * IMPORTANCE_PERCEPTIBLE}), this checks {@code <= IMPORTANCE_FOREGROUND_SERVICE}. Fails safe
     * (returns {@code true}) if querying {@link ActivityManager} throws.
     */
    static boolean isForegroundServiceActive() {
        int importance;
        if (sProcessImportanceForTesting != null) {
            importance = sProcessImportanceForTesting;
        } else {
            ActivityManager.RunningAppProcessInfo info =
                    new ActivityManager.RunningAppProcessInfo();
            try {
                ActivityManager.getMyMemoryState(info);
            } catch (RuntimeException e) {
                Log.w(TAG, "Failed to query process memory state", e);
                return true;
            }
            importance = info.importance;
        }
        return importance <= ActivityManager.RunningAppProcessInfo.IMPORTANCE_FOREGROUND_SERVICE;
    }

    static void resetForTesting() {
        ChromeSharedPreferences.getInstance().removeKey(PREF_KEY_DISCOVERY_BACKOFF);
        ChromeSharedPreferences.getInstance().removeKey(PREF_KEY_RESTART_BACKOFF);
        ChromeSharedPreferences.getInstance().removeKey(PREF_KEY_FAILURE_BACKOFF);
        ChromeSharedPreferences.getInstance().removeKey(PREF_KEY_DOWNLOADED);
        ChromeSharedPreferences.getInstance().removeKey(PREF_KEY_RESTART_TASK_SCHEDULED);
    }

    private static boolean isBrandedOfficialBuild() {
        if (sIsOfficialBuildForTesting != null) {
            return sIsOfficialBuildForTesting;
        }
        return BuildConfig.IS_CHROME_BRANDED && VersionInfo.isOfficialBuild();
    }

    /**
     * Returns whether the throttle recorded at {@code prefKey} is still inside its window, that is,
     * whether the corresponding prompt is currently <em>blocked</em>.
     *
     * <p>A timestamp in the future, which can happen if the device clock moves backwards, fails
     * open (unthrottled) rather than indefinitely blocking the prompt. The stored timestamp is
     * intentionally retained rather than pruned on read to preserve pure query semantics and avoid
     * prematurely erasing a valid backoff during transient boot-time NTP desynchronization.
     */
    private static boolean isBackoffActive(String prefKey, String paramName, int defaultHours) {
        if (isForceUpdate()) {
            return false;
        }
        long lastTimestampMs = ChromeSharedPreferences.getInstance().readLong(prefKey);
        if (lastTimestampMs <= 0) {
            return false;
        }
        int backoffHours =
                ChromeFeatureList.getFieldTrialParamByFeatureAsInt(
                        ChromeFeatureList.IN_APP_UPDATE_FLOW, paramName, defaultHours);
        long elapsedMs = TimeUtils.currentTimeMillis() - lastTimestampMs;
        return elapsedMs >= 0 && elapsedMs < TimeUnit.HOURS.toMillis(backoffHours);
    }

    private static void writeTimestamp(String prefKey) {
        ChromeSharedPreferences.getInstance().writeLong(prefKey, TimeUtils.currentTimeMillis());
    }
}
