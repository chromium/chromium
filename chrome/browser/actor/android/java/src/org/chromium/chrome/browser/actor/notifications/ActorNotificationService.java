// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor.notifications;

import android.app.Notification;
import android.content.Intent;
import android.os.Handler;
import android.os.Looper;
import android.text.TextUtils;
import android.util.SparseArray;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.ContextUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.TimeUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.actor.ActorKeyedService;
import org.chromium.chrome.browser.actor.ActorKeyedServiceFactory;
import org.chromium.chrome.browser.actor.ActorMetrics;
import org.chromium.chrome.browser.actor.ActorTask;
import org.chromium.chrome.browser.actor.ActorTaskState;
import org.chromium.chrome.browser.actor.ActorUtils;
import org.chromium.chrome.browser.actor.foreground_service.ActorForegroundServiceController;
import org.chromium.chrome.browser.actor.foreground_service.ActorForegroundServiceController.ActorRoutingSource;
import org.chromium.chrome.browser.actor.foreground_service.ActorForegroundServiceManager;
import org.chromium.chrome.browser.actor.notifications.ActorNotificationConfig.TaskSnapshot;
import org.chromium.chrome.browser.actor.notifications.ActorNotificationConfig.Trigger;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.notifications.NotificationConstants;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.browser_ui.notifications.BaseNotificationManagerProxy;
import org.chromium.components.browser_ui.notifications.BaseNotificationManagerProxyFactory;
import org.chromium.components.browser_ui.notifications.NotificationWrapper;

import java.util.ArrayDeque;
import java.util.LinkedHashMap;
import java.util.Map;
import java.util.Objects;
import java.util.Set;
import java.util.concurrent.TimeUnit;

/**
 * Manages the state and display of notifications for Actor tasks. When foreground service is
 * running, one notification is always pinned to it.
 */
@NullMarked
public class ActorNotificationService {
    private static final String TAG = "ActorNotification";
    private static final int INVALID_TASK_ID = -1;
    private static final int INVALID_TASK_STATE = -1;
    private static final long INVALID_WORKLOG_UPDATE_TIME = -1L;

    // Delay to demote terminal live notifications to regular dismissible notifications.
    // Matches the toolbar action chip collapse delay (30 seconds).
    public static final long LIVE_NOTIFICATION_DEMOTION_DELAY_MS = TimeUnit.SECONDS.toMillis(30);
    private static long sDemotionDelayMs = LIVE_NOTIFICATION_DEMOTION_DELAY_MS;

    /**
     * Tag for a notification that is no longer pinned to the foreground service (or is posted
     * unpinned while another notification holds the service). Android cancels the previously pinned
     * untagged key asynchronously and never treats a tagged notification as a foreground service
     * notification.
     */
    @VisibleForTesting public static final String UNPINNED_NOTIFICATION_TAG = "actor_unpinned";

    // Per-task notification state keyed by task ID, holding the last resolved config, cached
    // notification, and worklog timestamp.
    private final SparseArray<TaskEntry> mTasks = new SparseArray<>();
    // Insertion-ordered so that the oldest pending demotion is promoted first.
    private final Map<Integer, Runnable> mDemoteRunnables = new LinkedHashMap<>();
    // Ordered by the most recent notification category change. The last task is the live one.
    private final ArrayDeque<Integer> mLiveOrderTaskIds = new ArrayDeque<>();
    private final Handler mHandler = new Handler(Looper.getMainLooper());
    private final BaseNotificationManagerProxy mNotificationManager;
    private final ActorKeyedService mKeyedService;

    private static final class TaskEntry {
        @Nullable ActorNotificationConfig mConfig;
        @Nullable NotificationWrapper mNotification;
        long mLastWorklogUpdateTimeMs = INVALID_WORKLOG_UPDATE_TIME;
    }

    /**
     * Constructs an {@link ActorNotificationService} instance.
     *
     * @param keyedService The {@link ActorKeyedService} used to retrieve task information when
     *     creating or updating notifications.
     */
    public ActorNotificationService(ActorKeyedService keyedService) {
        mNotificationManager = BaseNotificationManagerProxyFactory.create();
        mKeyedService = keyedService;
    }

    public static long getDemotionDelayMs() {
        return sDemotionDelayMs;
    }

    public boolean hasPendingDemotions() {
        return !mDemoteRunnables.isEmpty();
    }

    /** Returns the IDs of the tasks whose live notification is still awaiting demotion. */
    public Set<Integer> getPendingDemotionTaskIds() {
        return mDemoteRunnables.keySet();
    }

    /**
     * Reposts a cached notification silently as a regular notification. Used when the foreground
     * service releases a notification that was removed along with the foreground state.
     *
     * @param taskId The ID of the task whose notification should be reposted.
     * @param isWarning Whether the task is in a warning state.
     */
    public void repostNotification(int taskId, boolean isWarning) {
        TaskEntry entry = mTasks.get(taskId);
        if (entry == null || entry.mNotification == null || entry.mConfig == null) return;
        ActorNotificationConfig config = entry.mConfig;
        boolean isLive = taskId == getLiveTaskId();
        TaskSnapshot snapshot = config.getTask();
        if (isWarning != config.isWarningMode()) {
            // Records the warning mode reported by the foreground service and rebuilds the cached
            // notification from it, without posting it; the repost below is resolved from it.
            // Resolving it with a visible tab keeps it from counting as a loud working
            // notification.
            config =
                    resolveForTrigger(
                            config,
                            snapshot,
                            getStateTrigger(isWarning),
                            isLive,
                            /* isTabVisible= */ true);
            rebuild(config);
        }
        // The cached notification may be loud, and the repost under the unpinned tag is a new
        // notification to Android, so it is rebuilt silently. The cache keeps the notification
        // that the foreground service may pin again.
        mNotificationManager.notify(
                ActorNotificationFactory.buildNotification(
                        resolveForTrigger(config, snapshot, Trigger.REPOST, isLive)));
    }

    /**
     * Marks a task's notification as no longer pinned to the foreground service and cancels its
     * untagged copy. Until {@link #onNotificationPinned} is called, the task's notifications are
     * posted under {@link #UNPINNED_NOTIFICATION_TAG}.
     *
     * @param taskId The ID of the task whose notification was unpinned.
     */
    public void onNotificationUnpinned(int taskId) {
        setUnpinnedNotificationTag(taskId);
        mNotificationManager.cancel(taskId);
    }

    /**
     * Marks a task's notification as pinned to the foreground service again and cancels its copy
     * posted under {@link #UNPINNED_NOTIFICATION_TAG}.
     *
     * @param taskId The ID of the task whose notification was pinned.
     */
    public void onNotificationPinned(int taskId) {
        TaskEntry entry = mTasks.get(taskId);
        if (entry == null || entry.mConfig == null || entry.mConfig.getNotificationTag() == null) {
            return;
        }
        entry.mConfig = entry.mConfig.withNotificationTag(null);
        mNotificationManager.cancel(UNPINNED_NOTIFICATION_TAG, taskId);
    }

    // Later notifications for the task are posted under the tag. The cached notification keeps
    // its metadata, since it is only posted again after a rebuild.
    private void setUnpinnedNotificationTag(int taskId) {
        TaskEntry entry = mTasks.get(taskId);
        // Only a task whose notification was resolved can be pinned to the foreground service.
        if (entry == null || entry.mConfig == null) return;
        entry.mConfig = entry.mConfig.withNotificationTag(UNPINNED_NOTIFICATION_TAG);
    }

    /**
     * Posts an unpinned opt-in notification under {@link #UNPINNED_NOTIFICATION_TAG}, optionally
     * cancelling the pinned (untagged) notification.
     *
     * @param isSilent Whether the notification should be silent.
     * @param cancelPinned Whether to cancel the untagged pinned opt-in notification.
     * @return The built {@link NotificationWrapper}.
     */
    public NotificationWrapper postUnpinnedOptInNotification(
            boolean isSilent, boolean cancelPinned) {
        NotificationWrapper wrapper =
                ActorNotificationFactory.buildOptInNotification(/* isPinned= */ false, isSilent);
        mNotificationManager.notify(wrapper);
        if (cancelPinned) {
            mNotificationManager.cancel(ActorNotificationFactory.OPT_IN_NOTIFICATION_ID);
        }
        return wrapper;
    }

    /** Cancels the unpinned (tagged) opt-in notification. */
    public void cancelUnpinnedOptInNotification() {
        mNotificationManager.cancel(
                UNPINNED_NOTIFICATION_TAG, ActorNotificationFactory.OPT_IN_NOTIFICATION_ID);
    }

    /** Cancels both pinned (untagged) and unpinned (tagged) opt-in notifications. */
    public static void cancelOptInNotifications() {
        BaseNotificationManagerProxy notificationManager =
                BaseNotificationManagerProxyFactory.create();
        notificationManager.cancel(ActorNotificationFactory.OPT_IN_NOTIFICATION_ID);
        notificationManager.cancel(
                UNPINNED_NOTIFICATION_TAG, ActorNotificationFactory.OPT_IN_NOTIFICATION_ID);
    }

    /**
     * Demotes a task's live notification ahead of its scheduled demotion when another task becomes
     * live.
     *
     * @param taskId The ID of the task to demote.
     */
    @VisibleForTesting
    void demoteNow(int taskId) {
        Runnable runnable = mDemoteRunnables.get(taskId);
        if (runnable == null) return;
        mHandler.removeCallbacks(runnable);
        demoteToNonLiveNotification(taskId, /* notifyManager= */ false);
    }

    /**
     * Returns the notification that should be pinned to the {@link ActorForegroundService}.
     *
     * @param task The task to show the notification for.
     * @param isTabVisible Whether one of the task's tabs is visible to the user, which keeps the
     *     notification silent if it needs to be built.
     * @param isWarning Whether the notification is in a warning state.
     * @return The notification to be used for the foreground service, or null if the task is null.
     */
    public @Nullable Notification getForegroundNotification(
            @Nullable ActorTask task, boolean isTabVisible, boolean isWarning) {
        if (task == null) return null;

        // Currently, we only support pinning one task's notification.
        // In the future, this can be extended to return a grouped summary notification.
        return getCachedNotification(task.getId(), isTabVisible, isWarning);
    }

    /**
     * Updates the internal notification state for a specific task based on its new state.
     *
     * @param taskId The ID of the task that changed state.
     * @param newState The new state of the task.
     * @param isTabVisible Whether one of the task's tabs is visible to the user, which keeps the
     *     notification silent.
     * @param isWarning Whether the notification is in a warning state.
     */
    public void updateNotificationForTask(
            int taskId, @ActorTaskState int newState, boolean isTabVisible, boolean isWarning) {
        cancelDemoteRunnable(taskId);
        TaskEntry entry = mTasks.get(taskId);
        if (entry != null && !ActorUtils.isRunningState(newState)) {
            entry.mLastWorklogUpdateTimeMs = INVALID_WORKLOG_UPDATE_TIME;
        }
        ActorNotificationConfig previous = entry != null ? entry.mConfig : null;
        if (ActorUtils.isLiveNotificationEnabled()
                && (previous != null || getTask(taskId) != null)
                && (previous == null
                        || ActorNotificationConfig.isNotificationCategoryChange(
                                previous.getTaskState(), newState))) {
            makeLive(taskId);
        }
        NotificationWrapper old = entry != null ? entry.mNotification : null;
        NotificationWrapper current =
                resolveStateNotification(
                        taskId, newState, getStateTrigger(isWarning), isTabVisible);
        if (current == null) {
            cancelTaskNotifications(mNotificationManager, taskId);
            clearTaskData(taskId);
            return;
        }

        if (current != old) {
            mNotificationManager.notify(current);
        }

        if (getLiveTaskId() == taskId && ActorUtils.isCompletedState(newState)) {
            scheduleDemotion(taskId);
        }
    }

    private int getLiveTaskId() {
        Integer liveTaskId = mLiveOrderTaskIds.peekLast();
        return liveTaskId != null ? liveTaskId : INVALID_TASK_ID;
    }

    // The previous live task is reposted as non-live before the caller posts this task's live
    // notification, so that two notifications are never promoted at the same time.
    private void makeLive(int taskId) {
        int previousLiveTaskId = getLiveTaskId();
        mLiveOrderTaskIds.remove(taskId);
        mLiveOrderTaskIds.add(taskId);
        if (previousLiveTaskId == INVALID_TASK_ID || previousLiveTaskId == taskId) return;
        if (mDemoteRunnables.containsKey(previousLiveTaskId)) {
            demoteNow(previousLiveTaskId);
            return;
        }
        TaskEntry previousEntry = mTasks.get(previousLiveTaskId);
        ActorNotificationConfig config = previousEntry != null ? previousEntry.mConfig : null;
        if (config == null || ActorUtils.isCompletedState(config.getTaskState())) return;
        applyLiveHandoff(config, /* isLive= */ false);
    }

    private void removeFromLiveOrder(int taskId) {
        boolean wasLive = getLiveTaskId() == taskId;
        mLiveOrderTaskIds.remove(taskId);
        int liveTaskId = getLiveTaskId();
        if (!wasLive || liveTaskId == INVALID_TASK_ID) return;
        TaskEntry liveEntry = mTasks.get(liveTaskId);
        if (liveEntry == null || liveEntry.mConfig == null || liveEntry.mNotification == null) {
            return;
        }
        applyLiveHandoff(liveEntry.mConfig, /* isLive= */ true);
    }

    // Re-resolves and posts a task's notification after the live slot moved to or away from it.
    private void applyLiveHandoff(ActorNotificationConfig config, boolean isLive) {
        mNotificationManager.notify(
                rebuild(resolveForTrigger(config, config.getTask(), Trigger.REPOST, isLive)));
    }

    private void scheduleDemotion(int taskId) {
        Runnable runnable = () -> demoteToNonLiveNotification(taskId);
        mDemoteRunnables.put(taskId, runnable);
        mHandler.postDelayed(runnable, sDemotionDelayMs);
    }

    private void cancelDemoteRunnable(int taskId) {
        Runnable runnable = mDemoteRunnables.remove(taskId);
        if (runnable != null) {
            mHandler.removeCallbacks(runnable);
        }
    }

    @VisibleForTesting
    void demoteToNonLiveNotification(int taskId) {
        demoteToNonLiveNotification(taskId, /* notifyManager= */ true);
    }

    private void demoteToNonLiveNotification(int taskId, boolean notifyManager) {
        if (mDemoteRunnables.remove(taskId) == null) {
            return;
        }
        TaskEntry entry = mTasks.get(taskId);
        if (entry == null
                || entry.mConfig == null
                || !ActorUtils.isCompletedState(entry.mConfig.getTaskState())) {
            removeFromLiveOrder(taskId);
            return;
        }
        ActorNotificationConfig config = entry.mConfig;

        // Remove the live notification from the cache before notifying the manager so that if
        // maybeStopServiceNow() tears down the service, repostNotification() does not repost it
        // before we post the demoted replacement below.
        entry.mNotification = null;
        if (notifyManager) {
            ActorForegroundServiceManager manager = ActorForegroundServiceManager.getInstance();
            if (manager != null) {
                manager.maybeStopServiceNow();
            }
        }

        // maybeStopServiceNow() can mark the task unpinned via onNotificationUnpinned(), since
        // clearing entry.mNotification above makes repostNotification() return early.
        ActorNotificationConfig latest = entry.mConfig;
        applyLiveHandoff(latest != null ? latest : config, /* isLive= */ false);
        removeFromLiveOrder(taskId);
    }

    /**
     * Updates the notification for a task when its step progress changes.
     *
     * @param taskId The ID of the task whose step progress updated.
     */
    public void updateNotificationForStepProgress(int taskId) {
        if (!ChromeFeatureList.sActorStepProgressNotification.isEnabled()) {
            return;
        }
        ActorTask task = getTask(taskId);
        if (task == null) {
            return;
        }
        @ActorTaskState int state = getEffectiveState(taskId, task);
        // Step progress must never revive the notification of a task that already finished.
        if (ActorUtils.isCompletedState(state)) {
            return;
        }
        TaskEntry entry = mTasks.get(taskId);
        ActorNotificationConfig previous = entry != null ? entry.mConfig : null;
        TaskSnapshot snapshot = snapshotOf(task, state);
        // The config keeps the task's warning mode, so later refreshes, demotions and reposts still
        // show the warning, while step progress and loud resends show the plain task state, as
        // before.
        ActorNotificationConfig config =
                resolveForTrigger(
                        previous,
                        snapshot,
                        Trigger.STEP_PROGRESS,
                        /* isLive= */ taskId == getLiveTaskId());
        if (previous == null) {
            // Without an observed state, the task's state is still read from the task, so the
            // config is not stored.
            NotificationWrapper current = ActorNotificationFactory.buildNotification(config);
            getOrCreateTaskEntry(taskId).mNotification = current;
            mNotificationManager.notify(current);
        } else if (Objects.requireNonNull(entry).mNotification == null
                || config.shouldRebuild(previous)) {
            mNotificationManager.notify(rebuild(config));
        } else {
            entry.mConfig = previous.withTaskStateFrom(config);
        }

        if (ActorUtils.isRunningState(state) && !TextUtils.isEmpty(task.getCurrentActionName())) {
            long now = TimeUtils.elapsedRealtimeMillis();
            TaskEntry worklogEntry = getOrCreateTaskEntry(taskId);
            long lastTime = worklogEntry.mLastWorklogUpdateTimeMs;
            worklogEntry.mLastWorklogUpdateTimeMs = now;
            if (lastTime != INVALID_WORKLOG_UPDATE_TIME) {
                ActorMetrics.recordTimeBetweenWorklogUpdates(now - lastTime);
            }
        }
    }

    /**
     * Resends the notification for a running task as loud (e.g. when moving to background or PiP).
     *
     * @param taskId The ID of the task to resend notification for.
     */
    public void resendWorkingNotificationLoudly(int taskId) {
        ActorTask task = getTask(taskId);
        if (task == null || !ActorUtils.isRunningState(task.getState())) {
            return;
        }
        TaskEntry entry = mTasks.get(taskId);
        ActorNotificationConfig previous = entry != null ? entry.mConfig : null;
        // Like step progress, a loud resend keeps the warning mode but shows the plain task state.
        ActorNotificationConfig config =
                resolveForTrigger(
                        previous,
                        snapshotOf(task, task.getState()),
                        Trigger.RESEND_LOUD,
                        /* isLive= */ taskId == getLiveTaskId());
        // Skips a resend that is forced silent, since it has nothing to re-alert.
        if (!config.shouldRebuild(previous)) {
            return;
        }
        mNotificationManager.notify(rebuild(config));
    }

    /**
     * Cancels the notification for an actor task if the task is in a completed state.
     *
     * @param intent The intent received when the notification or its action button was clicked.
     * @param profile The current user {@link Profile}.
     */
    public static void maybeDismissNotificationFromIntent(
            @Nullable Intent intent, @Nullable Profile profile) {
        if (ActorForegroundServiceController.getActorRoutingSource(intent)
                != ActorRoutingSource.NOTIFICATION) {
            return;
        }
        if (intent == null || !intent.hasExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID)) return;

        int taskId = intent.getIntExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, INVALID_TASK_ID);
        if (taskId == INVALID_TASK_ID) return;

        int state = INVALID_TASK_STATE;
        if (profile != null) {
            ActorKeyedService service =
                    ActorKeyedServiceFactory.getForProfile(profile.getOriginalProfile());
            if (service != null) {
                ActorTask task = service.getTask(taskId);
                if (task != null) {
                    state = task.getState();
                }
            }
        }

        if (state == INVALID_TASK_STATE) {
            state =
                    intent.getIntExtra(
                            NotificationConstants.EXTRA_ACTOR_TASK_STATE, INVALID_TASK_STATE);
        }

        if (state != INVALID_TASK_STATE && ActorUtils.isCompletedState(state)) {
            ActorForegroundServiceManager manager = ActorForegroundServiceManager.getInstance();
            if (manager != null) {
                manager.onNotificationDismissed(taskId);
            }
            cancelTaskNotifications(BaseNotificationManagerProxyFactory.create(), taskId);
        }
    }

    /**
     * Retrieves the cached notification for a task, or creates a new one if it doesn't exist.
     *
     * @param taskId The ID of the task.
     * @param isTabVisible Whether one of the task's tabs is visible to the user, which keeps the
     *     notification silent if it needs to be built.
     * @param isWarning Whether the notification is in a warning state.
     * @return The {@link Notification} object, or null if the task cannot be found.
     */
    @Nullable
    public Notification getCachedNotification(int taskId, boolean isTabVisible, boolean isWarning) {
        NotificationWrapper wrapper =
                resolveStateNotification(
                        taskId, /* newState= */ null, getStateTrigger(isWarning), isTabVisible);
        return wrapper != null ? wrapper.getNotification() : null;
    }

    /**
     * Returns the authoritative state for a task.
     *
     * <p>Prefers the last state delivered through {@link ActorKeyedService.Observer}, which this
     * service records in {@link #mTasks}. {@link ActorTask#getState()} is only consulted for a task
     * we have not observed a transition for yet, where CREATED is the truthful answer.
     */
    private @ActorTaskState int getEffectiveState(int taskId, ActorTask task) {
        TaskEntry entry = mTasks.get(taskId);
        ActorNotificationConfig observed = entry != null ? entry.mConfig : null;
        return observed != null ? observed.getTaskState() : task.getState();
    }

    // Resolves the task's notification for a state update or a foreground service refresh, and
    // rebuilds the cached notification only when the config requires it. Does not post.
    private @Nullable NotificationWrapper resolveStateNotification(
            int taskId, @Nullable Integer newState, @Trigger int trigger, boolean isTabVisible) {
        ActorTask task = getTask(taskId);
        TaskEntry entry = mTasks.get(taskId);
        ActorNotificationConfig previous = entry != null ? entry.mConfig : null;
        @ActorTaskState int state;
        TaskSnapshot snapshot;
        if (task != null) {
            state = newState != null ? newState : getEffectiveState(taskId, task);
            snapshot = snapshotOf(task, state);
        } else {
            // Terminal transitions can arrive after the task is removed from ActorKeyedService.
            if (previous == null) return null;
            state = newState != null ? newState : previous.getTaskState();
            snapshot = previous.getTask().withTaskState(state);
        }
        ActorNotificationConfig config =
                resolveForTrigger(
                        previous,
                        snapshot,
                        trigger,
                        /* isLive= */ taskId == getLiveTaskId(),
                        isTabVisible);
        NotificationWrapper cachedNotification = entry != null ? entry.mNotification : null;
        if (entry != null
                && cachedNotification != null
                && previous != null
                && !config.shouldRebuild(previous)) {
            entry.mConfig = previous.withTaskStateFrom(config);
            return cachedNotification;
        }
        return rebuild(config);
    }

    private TaskEntry getOrCreateTaskEntry(int taskId) {
        TaskEntry entry = mTasks.get(taskId);
        if (entry == null) {
            entry = new TaskEntry();
            mTasks.put(taskId, entry);
        }
        return entry;
    }

    // Stores the config and caches the notification built from it.
    private NotificationWrapper rebuild(ActorNotificationConfig config) {
        NotificationWrapper wrapper = ActorNotificationFactory.buildNotification(config);
        TaskEntry entry = getOrCreateTaskEntry(config.getNotificationId());
        entry.mConfig = config;
        entry.mNotification = wrapper;
        return wrapper;
    }

    private static ActorNotificationConfig resolveForTrigger(
            @Nullable ActorNotificationConfig previous,
            TaskSnapshot snapshot,
            @Trigger int trigger,
            boolean isLive) {
        return resolveForTrigger(previous, snapshot, trigger, isLive, /* isTabVisible= */ false);
    }

    private static ActorNotificationConfig resolveForTrigger(
            @Nullable ActorNotificationConfig previous,
            TaskSnapshot snapshot,
            @Trigger int trigger,
            boolean isLive,
            boolean isTabVisible) {
        return ActorNotificationConfig.forTask(
                ContextUtils.getApplicationContext(),
                previous,
                snapshot,
                trigger,
                isLive,
                ActorUtils.isLiveNotificationEnabled(),
                isTabVisible);
    }

    private static TaskSnapshot snapshotOf(ActorTask task, @ActorTaskState int taskState) {
        return TaskSnapshot.of(
                task,
                taskState,
                ChromeFeatureList.sActorStepProgressNotification.isEnabled()
                                && ActorUtils.isRunningState(taskState)
                        ? task.getCurrentActionName()
                        : null,
                ChromeFeatureList.sActorSilenceNotificationsAfterFirstWorking.isEnabled()
                        && task.isExperimentalTriggering());
    }

    private static @Trigger int getStateTrigger(boolean isWarning) {
        return isWarning ? Trigger.TIMEOUT_WARNING : Trigger.TASK_STATE_CHANGED;
    }

    private static void cancelTaskNotifications(
            BaseNotificationManagerProxy notificationManager, int taskId) {
        notificationManager.cancel(taskId);
        notificationManager.cancel(UNPINNED_NOTIFICATION_TAG, taskId);
    }

    /**
     * Returns the task with the given ID from {@link ActorKeyedService}.
     *
     * @param taskId The ID of the task.
     * @return The {@link ActorTask} if found, null otherwise.
     */
    public @Nullable ActorTask getTask(int taskId) {
        return mKeyedService.getTask(taskId);
    }

    /**
     * Returns whether the task with the given ID was experimentally triggered according to its
     * cached notification config, or null if no config exists for the task.
     */
    public @Nullable Boolean isExperimentalTriggeringForTask(int taskId) {
        TaskEntry entry = mTasks.get(taskId);
        return (entry != null && entry.mConfig != null)
                ? entry.mConfig.isExperimentalTriggering()
                : null;
    }

    /** Clears local cache for all actor notifications. */
    public void clearAll() {
        for (Runnable runnable : mDemoteRunnables.values()) {
            mHandler.removeCallbacks(runnable);
        }
        mDemoteRunnables.clear();
        mLiveOrderTaskIds.clear();
        mTasks.clear();
    }

    public void clearTaskData(int taskId) {
        cancelDemoteRunnable(taskId);
        removeFromLiveOrder(taskId);
        mTasks.delete(taskId);
    }

    public static void setDemotionDelayMsForTesting(long delayMs) {
        sDemotionDelayMs = delayMs;
        ResettersForTesting.register(() -> sDemotionDelayMs = LIVE_NOTIFICATION_DEMOTION_DELAY_MS);
    }

    boolean hasPendingDemotionForTesting(int taskId) {
        return mDemoteRunnables.containsKey(taskId);
    }

    @Nullable NotificationWrapper getCachedNotificationWrapperForTesting(int taskId) {
        TaskEntry entry = mTasks.get(taskId);
        return entry != null ? entry.mNotification : null;
    }
}
