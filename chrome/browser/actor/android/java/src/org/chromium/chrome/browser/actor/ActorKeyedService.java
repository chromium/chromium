// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor;

import android.text.TextUtils;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.Callback;
import org.chromium.base.ObserverList;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.actor.foreground_service.ActorForegroundServiceController;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;

import java.util.Collections;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

/**
 * Java-side representation of the C++ ActorKeyedService. Manages the lifecycle and observation of
 * ActorTasks. This class combines the interface and implementation.
 */
@JNINamespace("actor")
@NullMarked
public class ActorKeyedService {
    private long mNativePtr;
    private final ObserverList<Observer> mObservers = new ObserverList<>();
    private final Set<Integer> mAcknowledgedCompletedTaskIds = new HashSet<>();

    /** Observer interface for ActorKeyedService events. */
    public interface Observer {
        /** Triggered when a task switches states (e.g., from ACTING to PAUSED). */
        void onTaskStateChanged(@ActorTaskId int taskId, @ActorTaskState int newState);

        /** Triggered when a task's intermediate step progress (worklog) is updated. */
        default void onTaskStepProgressUpdated(@ActorTaskId int taskId, String stepProgress) {}

        /** Triggered when a task is stopped or completed with a reason. */
        default void onTaskStopped(@ActorTaskId int taskId, @StoppedReason int stoppedReason) {}

        /** Triggered when the number of pending tasks changes. */
        default void onPendingTaskCountChanged(int pendingCount) {}

        /**
         * Triggered when a completed task has been acknowledged by the UI so other observers can
         * dismiss stale completion nudges.
         */
        default void onCompletedTaskAcknowledged(@ActorTaskId int taskId) {}
    }

    public static ActorKeyedService createForTesting() {
        return new ActorKeyedService(0);
    }

    @CalledByNative
    private static ActorKeyedService create(long nativePtr) {
        return new ActorKeyedService(nativePtr);
    }

    private ActorKeyedService(long nativePtr) {
        mNativePtr = nativePtr;
    }

    /**
     * Returns all tasks currently managed by the service by reading through the list. No caching on
     * Java side.
     */
    public List<ActorTask> getActiveTasks() {
        // Fast-path early out to avoid JNI array allocation overhead if there are no tasks,
        // effectively suppressing GC pressure for idle clients.
        if (mNativePtr == 0 || getActiveTasksCount() == 0) return Collections.emptyList();
        return ActorKeyedServiceJni.get().getActiveTasks(mNativePtr);
    }

    /** Returns the number of active tasks. */
    public int getActiveTasksCount() {
        if (mNativePtr == 0) return 0;
        return ActorKeyedServiceJni.get().getActiveTasksCount(mNativePtr);
    }

    /** Gets a specific task by its ID. */
    @Nullable
    public ActorTask getTask(@ActorTaskId int taskId) {
        if (mNativePtr == 0) return null;
        return ActorKeyedServiceJni.get().getTask(mNativePtr, taskId);
    }

    /** Returns the current active task if existing, null otherwise. */
    public @Nullable ActorTask getCurrentActiveTask() {
        if (mNativePtr == 0) return null;
        List<ActorTask> tasks = getActiveTasks();
        return !tasks.isEmpty() ? tasks.get(0) : null;
    }

    /** Allows the UI to stop a running task. */
    public void stopTask(@ActorTaskId int taskId, @StoppedReason int stopReason) {
        for (Observer obs : mObservers) {
            obs.onTaskStopped(taskId, stopReason);
        }
        if (mNativePtr == 0) return;
        ActorKeyedServiceJni.get().stopTask(mNativePtr, taskId, stopReason);
    }

    /** Allows Java UI components to listen for task creation, destruction, or state changes. */
    public void addObserver(Observer observer) {
        mObservers.addObserver(observer);
    }

    /** Removes an observer. */
    public void removeObserver(Observer observer) {
        mObservers.removeObserver(observer);
    }

    /** Marks a completed task as acknowledged by the UI and notifies observers. */
    public void acknowledgeCompletedTask(@ActorTaskId int taskId) {
        if (mAcknowledgedCompletedTaskIds.add(taskId)) {
            for (Observer obs : mObservers) {
                obs.onCompletedTaskAcknowledged(taskId);
            }
        }
    }

    /** Returns whether the given completed task has already been acknowledged. */
    public boolean isCompletedTaskAcknowledged(@ActorTaskId int taskId) {
        return mAcknowledgedCompletedTaskIds.contains(taskId);
    }

    /**
     * @param tabId The tab ID to get a task on.
     * @return the task ID that is currently acting on the given tab, or null if none.
     */
    public @Nullable @ActorTaskId Integer getActiveTaskIdOnTab(int tabId) {
        return getActiveTaskIdOnTab(tabId, /* includePaused= */ false);
    }

    /**
     * @param tabId The tab ID to get a task on.
     * @param includePaused Whether to include tasks that are paused.
     * @return the task ID that is currently acting on the given tab, or null if none.
     */
    public @Nullable @ActorTaskId Integer getActiveTaskIdOnTab(int tabId, boolean includePaused) {
        if (mNativePtr == 0) return null;
        int id = ActorKeyedServiceJni.get().getActiveTaskIdOnTab(mNativePtr, tabId, includePaused);
        return id != ActorTaskId.INVALID_TASK_ID ? id : null;
    }

    /**
     * @param conversationId The Glic conversation ID to look up.
     * @return The active task matching the given conversation ID, or null if none.
     */
    public @Nullable ActorTask getTaskByConversationId(@Nullable String conversationId) {
        if (mNativePtr == 0 || TextUtils.isEmpty(conversationId)) return null;
        List<ActorTask> tasks = getActiveTasks();
        for (ActorTask task : tasks) {
            if (conversationId.equals(task.getGlicConversationId())) {
                return task;
            }
        }
        return null;
    }

    @CalledByNative
    private void onMessageTriggerTaskStopped(@JniType("std::string") String glicTriggerMessageId) {
        ActorForegroundServiceController.get().onMessageTriggerTaskStopped(glicTriggerMessageId);
    }

    /**
     * Called when a tab (background or foreground) has been prepared and is ready for actuation.
     *
     * @param tab The prepared tab.
     * @param glicTriggerMessageId The GLIC trigger message ID associated with the request.
     */
    public void setTabReady(Tab tab, String glicTriggerMessageId) {
        if (mNativePtr == 0) return;
        ActorKeyedServiceJni.get().setTabReady(mNativePtr, tab, glicTriggerMessageId);
    }

    /**
     * Called when background setup fails.
     *
     * @param glicTriggerMessageId The GLIC trigger message ID associated with the request.
     */
    public void notifyBackgroundSetupFailed(String glicTriggerMessageId) {
        if (mNativePtr == 0) return;
        ActorKeyedServiceJni.get().notifyBackgroundSetupFailed(mNativePtr, glicTriggerMessageId);
    }

    @CalledByNative
    private void clearNativePtr() {
        mNativePtr = 0;
    }

    @CalledByNative
    private void onTaskStateChanged(@ActorTaskId int taskId, @ActorTaskState int newState) {
        for (Observer obs : mObservers) {
            obs.onTaskStateChanged(taskId, newState);
        }
    }

    @CalledByNative
    private void onTaskStepProgressChanged(
            @ActorTaskId int taskId, @JniType("std::string") String stepProgress) {
        for (Observer obs : mObservers) {
            obs.onTaskStepProgressUpdated(taskId, stepProgress);
        }
    }

    @CalledByNative
    private void onTaskStopped(@ActorTaskId int taskId, @StoppedReason int stoppedReason) {
        for (Observer obs : mObservers) {
            obs.onTaskStopped(taskId, stoppedReason);
        }
    }

    @CalledByNative
    private void onPendingTaskCountChanged(int pendingCount) {
        for (Observer obs : mObservers) {
            obs.onPendingTaskCountChanged(pendingCount);
        }
    }

    @CalledByNative
    private void onPendingTaskAdded(
            @JniType("Profile*") Profile profile,
            @JniType("std::string") String glicTriggerMessageId) {
        ActorForegroundServiceController.get()
                .startBackgroundActuation(profile, glicTriggerMessageId);
    }

    /** Returns the number of pending tasks currently preparing resources. */
    public int getPendingTasksCount() {
        if (mNativePtr == 0) return 0;
        return ActorKeyedServiceJni.get().getPendingTasksCount(mNativePtr);
    }

    /**
     * Adds a pending task for an external trigger initiated from an external app intent. Keeps the
     * pending task count non-zero until an FCM task trigger arrives or {@link
     * ActorTaskTimeoutParameters#getPreparingToStartTaskTimeoutMs()} elapses.
     */
    public void addExternalTriggerPendingTask() {
        if (mNativePtr == 0) return;
        ActorKeyedServiceJni.get()
                .addExternalTriggerPendingTask(
                        mNativePtr, ActorTaskTimeoutParameters.getPreparingToStartTaskTimeoutMs());
    }

    /** Registers a pending task for the given context ID. */
    public void addPendingTask(String contextId) {
        if (mNativePtr == 0) return;
        ActorKeyedServiceJni.get().addPendingTask(mNativePtr, contextId);
    }

    /** Removes a pending task for the given context ID. */
    public void removePendingTask(String contextId) {
        if (mNativePtr == 0) return;
        ActorKeyedServiceJni.get().removePendingTask(mNativePtr, contextId);
    }

    @NativeMethods
    interface Natives {
        int getPendingTasksCount(long nativeActorKeyedServiceAndroid);

        void addExternalTriggerPendingTask(long nativeActorKeyedServiceAndroid, long timeoutMs);

        void addPendingTask(
                long nativeActorKeyedServiceAndroid, @JniType("std::string") String contextId);

        void removePendingTask(
                long nativeActorKeyedServiceAndroid, @JniType("std::string") String contextId);

        @JniType("std::vector<jni_zero::ScopedJavaLocalRef<jobject>>")
        List<ActorTask> getActiveTasks(long nativeActorKeyedServiceAndroid);

        int getActiveTasksCount(long nativeActorKeyedServiceAndroid);

        ActorTask getTask(long nativeActorKeyedServiceAndroid, int taskId);

        int getActiveTaskIdOnTab(
                long nativeActorKeyedServiceAndroid, int tabId, boolean includePaused);

        void stopTask(long nativeActorKeyedServiceAndroid, int taskId, int stopReason);

        void setTabReady(
                long nativeActorKeyedServiceAndroid,
                @JniType("TabAndroid*") Tab tab,
                @JniType("std::string") String glicTriggerMessageId);

        void notifyBackgroundSetupFailed(
                long nativeActorKeyedServiceAndroid,
                @JniType("std::string") String glicTriggerMessageId);
    }

    @CalledByNative
    private void createBackgroundTabForTask(
            @JniType("Profile*") Profile profile,
            @ActorTaskId int taskId,
            Callback<@Nullable Tab> callback) {
        ActorForegroundServiceController.get()
                .provisionBackgroundTabForTask(profile, taskId, callback);
    }

    @CalledByNative
    private void discardBackgroundTabForTask(
            @JniType("Profile*") Profile profile,
            @ActorTaskId int taskId,
            @JniType("TabAndroid*") Tab tab) {
        ActorForegroundServiceController.get().discardBackgroundTabForTask(profile, taskId, tab);
    }
}
