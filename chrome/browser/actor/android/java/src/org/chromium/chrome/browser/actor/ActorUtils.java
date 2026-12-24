// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor;

import android.app.Activity;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.os.Build.VERSION;
import android.os.Build.VERSION_CODES;

import androidx.core.app.NotificationManagerCompat;

import org.jni_zero.CalledByNative;
import org.jni_zero.CalledByNativeForTesting;
import org.jni_zero.JNINamespace;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.Log;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.actor.foreground_service.ActorForegroundServiceController;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.notifications.channels.ChromeChannelDefinitions;
import org.chromium.chrome.browser.offscreen_rendering.OffscreenRenderingManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.browser_ui.notifications.NotificationManagerProxyImpl;
import org.chromium.components.browser_ui.notifications.NotificationProxyUtils;

/** Utility methods for Actor tasks. */
@JNINamespace("actor")
@NullMarked
public class ActorUtils {
    private static final String TAG = "ActorUtils";

    /**
     * Returns the task with the given ID, or null if the service or the task is not available.
     * Looks the task up on the original profile, so callers can pass an incognito profile.
     */
    public static @Nullable ActorTask getTask(Profile profile, @ActorTaskId int taskId) {
        ActorKeyedService service =
                ActorKeyedServiceFactory.getForProfile(profile.getOriginalProfile());
        return service != null ? service.getTask(taskId) : null;
    }

    /**
     * @return True if Android 16+ live notifications (promoted ongoing) are enabled.
     */
    public static boolean isLiveNotificationEnabled() {
        return VERSION.SDK_INT >= VERSION_CODES.BAKLAVA
                && ChromeFeatureList.sActorLiveNotification.isEnabled();
    }

    /**
     * Determines whether a notification should be ongoing. Ongoing status is used for live
     * notifications and is gated on {@link #isLiveNotificationEnabled()}.
     *
     * @param isLive Whether the notification is requested to be live.
     * @return True if the notification should be ongoing.
     */
    public static boolean isOngoingNotification(boolean isLive) {
        return isLive && isLiveNotificationEnabled();
    }

    /**
     * @param state The {@link ActorTaskState} to check.
     * @return True if the state is completed (finished, failed, or cancelled).
     */
    public static boolean isCompletedState(@ActorTaskState int state) {
        return state == ActorTaskState.FINISHED
                || state == ActorTaskState.FAILED
                || state == ActorTaskState.CANCELLED;
    }

    /**
     * @param state The {@link ActorTaskState} to check.
     * @return True if the state is a stopped terminal state (failed or cancelled).
     */
    public static boolean isStoppedState(@ActorTaskState int state) {
        return state == ActorTaskState.FAILED || state == ActorTaskState.CANCELLED;
    }

    /**
     * @param state The {@link ActorTaskState} to check.
     * @return True if the state is a running/working state (created, acting, or reflecting).
     */
    public static boolean isRunningState(@ActorTaskState int state) {
        return state == ActorTaskState.CREATED
                || state == ActorTaskState.ACTING
                || state == ActorTaskState.REFLECTING;
    }

    /**
     * @param state The {@link ActorTaskState} to check.
     * @return True if the state is a paused state (paused by actor, paused by user).
     */
    public static boolean isPausedState(@ActorTaskState int state) {
        return state == ActorTaskState.PAUSED_BY_ACTOR || state == ActorTaskState.PAUSED_BY_USER;
    }

    /**
     * @param prevTaskState The first {@link ActorTaskState} to compare.
     * @param newTaskState The second {@link ActorTaskState} to compare.
     * @return True if both states belong to the same logical group (Running, Paused, Waiting on
     *     User, or Completed).
     */
    public static boolean isSameLogicalGroup(
            @ActorTaskState int prevTaskState, @ActorTaskState int newTaskState) {
        if (prevTaskState == newTaskState) return true;
        if (isRunningState(prevTaskState) && isRunningState(newTaskState)) return true;
        if (isPausedState(prevTaskState) && isPausedState(newTaskState)) return true;
        if (isCompletedState(prevTaskState) && isCompletedState(newTaskState)) return true;
        return prevTaskState == ActorTaskState.WAITING_ON_USER
                && newTaskState == ActorTaskState.WAITING_ON_USER;
    }

    /**
     * Returns the current notification permission state for Actor notifications.
     *
     * @return The {@link ActorMetrics.ActorNotificationPermissionState}.
     */
    public static @ActorMetrics.ActorNotificationPermissionState int
            getActorNotificationPermissionState() {
        if (!NotificationProxyUtils.areNotificationsEnabled()) {
            return ActorMetrics.ActorNotificationPermissionState.OS_DISABLED;
        }
        NotificationChannel channel =
                NotificationManagerProxyImpl.getInstance()
                        .getNotificationChannel(ChromeChannelDefinitions.ChannelId.ACTOR);
        return getChannelPermissionState(channel);
    }

    /**
     * Asynchronously determines the current notification permission state for Actor notifications
     * without blocking the UI thread on Binder IPC calls.
     */
    public static void getActorNotificationPermissionState(
            Callback<@ActorMetrics.ActorNotificationPermissionState Integer> callback) {
        PostTask.postTask(
                TaskTraits.BEST_EFFORT_MAY_BLOCK,
                () -> {
                    NotificationManagerCompat notificationManager;
                    boolean notificationsEnabled;
                    try {
                        notificationManager =
                                NotificationManagerCompat.from(
                                        ContextUtils.getApplicationContext());
                        notificationsEnabled = notificationManager.areNotificationsEnabled();
                    } catch (Exception e) {
                        Log.w(TAG, "Failed to check notification enabled state.", e);
                        return;
                    }
                    @ActorMetrics.ActorNotificationPermissionState int state;
                    if (!notificationsEnabled) {
                        state = ActorMetrics.ActorNotificationPermissionState.OS_DISABLED;
                    } else {
                        NotificationChannel channel;
                        try {
                            channel =
                                    notificationManager.getNotificationChannel(
                                            ChromeChannelDefinitions.ChannelId.ACTOR);
                        } catch (Exception e) {
                            Log.w(TAG, "Failed to get Actor notification channel.", e);
                            return;
                        }
                        state = getChannelPermissionState(channel);
                    }
                    PostTask.postTask(TaskTraits.UI_DEFAULT, callback.bind(state));
                });
    }

    private static @ActorMetrics.ActorNotificationPermissionState int getChannelPermissionState(
            @Nullable NotificationChannel channel) {
        // IMPORTANCE_NONE indicates the user specifically disabled the Actor notification channel
        // in Chrome/Android notification settings even though app-wide notifications are enabled.
        if (channel != null && channel.getImportance() == NotificationManager.IMPORTANCE_NONE) {
            return ActorMetrics.ActorNotificationPermissionState.CHANNEL_DISABLED;
        }
        return ActorMetrics.ActorNotificationPermissionState.ENABLED;
    }

    /** Returns whether both app-level notifications and the Actor channel are enabled. */
    public static boolean areActorNotificationsEnabled() {
        return getActorNotificationPermissionState()
                == ActorMetrics.ActorNotificationPermissionState.ENABLED;
    }

    /**
     * Returns whether Actor picture-in-picture is available on this device. Desktop keeps tasks
     * running with offscreen rendering instead, so it never enters Actor picture-in-picture.
     */
    public static boolean isActorPipSupported() {
        return !DeviceInfo.isDesktop();
    }

    /**
     * Returns whether background actuation is supported and enabled as a feature. Desktop keeps
     * tasks running with offscreen rendering rather than background actuation.
     */
    public static boolean isBackgroundActuationFeatureEnabled() {
        if (DeviceInfo.isDesktop()) {
            return false;
        }
        return ChromeFeatureList.sGlicBackgroundActuation.isEnabled();
    }

    /**
     * Returns whether background actuation is enabled and allowed (i.e. the device is not a
     * desktop, the base GlicBackgroundActuation feature flag is enabled, and either notifications
     * are enabled or the feature param is configured not to require notifications).
     */
    @CalledByNative
    public static boolean isBackgroundActuationEnabled() {
        if (!isBackgroundActuationFeatureEnabled()) {
            return false;
        }
        return !ChromeFeatureList.sGlicBackgroundActuationRequireNotifications.getValue()
                || areActorNotificationsEnabled();
    }

    /**
     * Returns whether TabGroupSync coordination during background tab detachment and restoration is
     * enabled.
     */
    public static boolean isTabGroupSyncHandlingEnabled() {
        return ChromeFeatureList.sGlicBackgroundActuationTabGroupSync.isEnabled()
                && isBackgroundActuationEnabled();
    }

    // NotificationProxyUtils.setNotificationEnabledForTest(Boolean) lacks @Nullable.
    @SuppressWarnings("NullAway")
    @CalledByNativeForTesting
    private static void setActivitiesStoppedForTesting(boolean stopped) {
        if (stopped) {
            NotificationProxyUtils.setNotificationEnabledForTest(true); // IN-TEST
        }
        int targetState = stopped ? ActivityState.STOPPED : ActivityState.RESUMED;
        for (Activity activity : ApplicationStatus.getRunningActivities()) {
            if (!activity.isFinishing() && !activity.isDestroyed()) {
                ApplicationStatus.onStateChangeForTesting(activity, targetState); // IN-TEST
            }
        }
        if (!stopped) {
            NotificationProxyUtils.setNotificationEnabledForTest(null); // IN-TEST
            ActorForegroundServiceController.get().destroyBackgroundActuationManager();
            OffscreenRenderingManager.getInstance().resetForTesting(); // IN-TEST
        }
    }
}
