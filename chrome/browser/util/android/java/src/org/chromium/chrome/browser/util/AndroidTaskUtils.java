// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.util;

import android.app.ActivityManager;
import android.app.ActivityManager.AppTask;
import android.app.ActivityManager.RecentTaskInfo;
import android.app.TaskLocation;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.graphics.Rect;
import android.net.Uri;
import android.os.Build;
import android.os.OutcomeReceiver;
import android.os.Process;
import android.text.TextUtils;
import android.util.Pair;
import android.view.Display;

import androidx.annotation.ChecksSdkIntAtLeast;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.ApiCompatibilityUtils;
import org.chromium.base.ContextUtils;
import org.chromium.base.Log;
import org.chromium.base.PackageManagerUtils;
import org.chromium.base.Promise;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.task.PostTask;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

/** Deals with Document-related API calls. */
@NullMarked
public class AndroidTaskUtils {
    public static final String TAG = "DocumentUtilities";

    // Typically the number of tasks returned by getRecentTasks will be around 3 or less - the
    // Chrome Launcher Activity, a Tabbed Activity task, and the home screen on older Android
    // versions. However, theoretically this task list could be unbounded, so limit it to a number
    // that won't cause Chrome to blow up in degenerate cases.
    private static final int MAX_NUM_TASKS = 100;

    /** Delegate interface for testing {@link #moveTaskTo} and {@link #moveTaskToWithPromise}. */
    @VisibleForTesting
    public interface MoveTaskDelegate {
        default void moveTaskTo(AppTask at, int displayId, Rect bounds) {
            moveTaskToWithPromise(at, displayId, bounds);
        }

        default Promise<Pair<Integer, Rect>> moveTaskToWithPromise(
                AppTask at, int displayId, Rect bounds) {
            return Promise.fulfilled(Pair.create(Display.INVALID_DISPLAY, new Rect()));
        }
    }

    private static @Nullable AppTask sAppTaskForTesting;
    private static @Nullable Map<AppTask, RecentTaskInfo> sTaskInfosForTesting;
    private static @Nullable MoveTaskDelegate sMoveTaskDelegateForTesting;
    private static @Nullable Boolean sCanRepositionSelfWindowsForTesting;

    /**
     * Checks whether Chrome holds the permission required to reposition/resize windows. On API 37+
     * (Cinnamon Bun), this permission is granted to the default browser role holder.
     */
    @ChecksSdkIntAtLeast(api = Build.VERSION_CODES.CINNAMON_BUN)
    public static boolean canRepositionSelfWindows() {
        if (sCanRepositionSelfWindowsForTesting != null) {
            return sCanRepositionSelfWindowsForTesting;
        }
        return Build.VERSION.SDK_INT >= Build.VERSION_CODES.CINNAMON_BUN
                && ApiCompatibilityUtils.checkPermission(
                                ContextUtils.getApplicationContext(),
                                android.Manifest.permission.REPOSITION_SELF_WINDOWS,
                                Process.myPid(),
                                Process.myUid())
                        == PackageManager.PERMISSION_GRANTED;
    }

    public static void setCanRepositionSelfWindowsForTesting(@Nullable Boolean canReposition) {
        sCanRepositionSelfWindowsForTesting = canReposition;
        ResettersForTesting.register(() -> sCanRepositionSelfWindowsForTesting = null);
    }

    /**
     * Finishes tasks other than the one with the given ID that were started with the given data in
     * the Intent, removing those tasks from Recents and leaving a unique task with the data.
     *
     * @param data Passed in as part of the Intent's data when starting the Activity.
     * @param canonicalTaskId ID of the task will be the only one left with the ID.
     * @return Intent of one of the tasks that were finished.
     */
    public static @Nullable Intent finishOtherTasksWithData(
            @Nullable Uri data, int canonicalTaskId) {
        if (data == null) return null;

        String dataString = data.toString();
        Context context = ContextUtils.getApplicationContext();

        ActivityManager manager =
                (ActivityManager) context.getSystemService(Context.ACTIVITY_SERVICE);
        List<ActivityManager.AppTask> tasksToFinish = new ArrayList<ActivityManager.AppTask>();
        for (ActivityManager.AppTask task : manager.getAppTasks()) {
            RecentTaskInfo taskInfo = getTaskInfoFromTask(task);
            if (taskInfo == null) continue;
            int taskId = taskInfo.id;

            Intent baseIntent = taskInfo.baseIntent;
            String taskData = baseIntent == null ? null : taskInfo.baseIntent.getDataString();

            if (TextUtils.equals(dataString, taskData)
                    && (taskId == -1 || taskId != canonicalTaskId)) {
                tasksToFinish.add(task);
            }
        }
        return finishAndRemoveTasks(tasksToFinish);
    }

    private static @Nullable Intent finishAndRemoveTasks(
            List<ActivityManager.AppTask> tasksToFinish) {
        Intent removedIntent = null;
        for (ActivityManager.AppTask task : tasksToFinish) {
            Log.d(TAG, "Removing task with duplicated data: %s", task);
            removedIntent = getBaseIntentFromTask(task);
            finishAndRemoveTask(task);
        }
        return removedIntent;
    }

    /**
     * Finishes and removes the given {@link AppTask}, ignoring {@link IllegalArgumentException} if
     * Android has already removed the task before the IPC executes.
     *
     * @param task AppTask to finish and remove.
     */
    public static void finishAndRemoveTask(AppTask task) {
        try {
            task.finishAndRemoveTask();
        } catch (IllegalArgumentException e) {
            Log.w(TAG, "Failed to finish and remove task: ", e);
        }
    }

    /**
     * Returns the RecentTaskInfo for the task, if the ActivityManager succeeds in finding the task.
     *
     * @param task AppTask containing information about a task.
     * @return The RecentTaskInfo associated with the task, or null if it couldn't be found.
     */
    public static @Nullable RecentTaskInfo getTaskInfoFromTask(AppTask task) {
        if (sTaskInfosForTesting != null) {
            return sTaskInfosForTesting.get(task);
        }

        RecentTaskInfo info = null;
        try {
            info = task.getTaskInfo();
        } catch (IllegalArgumentException e) {
            Log.e(TAG, "Failed to retrieve task info: ", e);
        }
        return info;
    }

    public static void setTaskInfosForTesting(Map<AppTask, RecentTaskInfo> map) {
        sTaskInfosForTesting = map;
        ResettersForTesting.register(() -> sTaskInfosForTesting = null);
    }

    /**
     * Returns the baseIntent of the RecentTaskInfo associated with the given task.
     *
     * @param task Task to get the baseIntent for.
     * @return The baseIntent, or null if it couldn't be retrieved.
     */
    public static @Nullable Intent getBaseIntentFromTask(AppTask task) {
        RecentTaskInfo info = getTaskInfoFromTask(task);
        return info == null ? null : info.baseIntent;
    }

    /**
     * Get all recent tasks with component name matching any of the given names.
     *
     * @param context the Android Context
     * @param componentsAccepted the set of names accepted
     * @return all matching recent {@link AppTask} and their respective {@link RecentTaskInfo}
     */
    public static Set<Pair<AppTask, RecentTaskInfo>> getRecentAppTasksMatchingComponentNames(
            Context context, Set<String> componentsAccepted) {
        return getRecentAppTasksMatchingComponentNames(
                context, componentsAccepted, /* matchTopAndBaseActivities= */ false);
    }

    /**
     * Get all recent tasks with component name matching any of the given names.
     *
     * @param context the Android Context
     * @param componentsAccepted the set of names accepted
     * @param matchTopAndBaseActivities whether to also match top and base activity class names
     * @return all matching recent {@link AppTask} and their respective {@link RecentTaskInfo}
     */
    public static Set<Pair<AppTask, RecentTaskInfo>> getRecentAppTasksMatchingComponentNames(
            Context context, Set<String> componentsAccepted, boolean matchTopAndBaseActivities) {
        HashSet<Pair<AppTask, RecentTaskInfo>> matchingTasks = new HashSet<>();

        ActivityManager manager =
                (ActivityManager) context.getSystemService(Context.ACTIVITY_SERVICE);

        for (AppTask task : manager.getAppTasks()) {
            RecentTaskInfo info = getTaskInfoFromTask(task);
            if (info == null) continue;
            String componentName = getTaskComponentName(info);

            boolean matches = componentName != null && componentsAccepted.contains(componentName);
            if (matchTopAndBaseActivities) {
                matches =
                        matches
                                || (info.topActivity != null
                                        && componentsAccepted.contains(
                                                info.topActivity.getClassName()))
                                || (info.baseActivity != null
                                        && componentsAccepted.contains(
                                                info.baseActivity.getClassName()));
            }

            if (matches) {
                matchingTasks.add(Pair.create(task, info));
            }
        }
        return matchingTasks;
    }

    /**
     * Given a RecentTaskInfo retrieves the task component name.
     *
     * @param info The RecentTaskInfo to use.
     * @return Fully qualified component name or null if we were not able to determine it.
     */
    private static @Nullable String getTaskComponentName(RecentTaskInfo info) {
        Intent baseIntent = info.baseIntent;
        if (baseIntent == null) {
            return null;
        } else if (baseIntent.getComponent() != null) {
            return baseIntent.getComponent().getClassName();
        } else {
            ResolveInfo resolveInfo = PackageManagerUtils.resolveActivity(baseIntent, 0);
            if (resolveInfo == null) return null;
            return resolveInfo.activityInfo.name;
        }
    }

    /**
     * Get all recent tasks infos with component name matching any of the given names.
     * @param context the Android Context
     * @param componentsAccepted the set of names accepted
     * @return all matching {@link RecentTaskInfo}s
     */
    public static Set<RecentTaskInfo> getRecentTaskInfosMatchingComponentNames(
            Context context, Set<String> componentsAccepted) throws SecurityException {
        HashSet<RecentTaskInfo> matchingInfos = new HashSet<>();

        final ActivityManager activityManager =
                (ActivityManager) context.getSystemService(Context.ACTIVITY_SERVICE);

        // getRecentTasks is deprecated, but still returns your app's tasks, and does so
        // without needing an extra IPC for each task you want to get the info for. It also
        // includes some known-safe tasks like the home screen on older Android versions, but
        // that's fine for this purpose.
        List<ActivityManager.RecentTaskInfo> tasks = null;
        try {
            tasks = activityManager.getRecentTasks(MAX_NUM_TASKS, 0);
        } catch (Exception e) {
            // Mitigate OEM-sepcific crash: b/362825812
            Log.w(TAG, e);
        }
        if (tasks != null) {
            for (ActivityManager.RecentTaskInfo task : tasks) {
                // Note that Android documentation lies, and TaskInfo#origActivity does not
                // actually return the target of an alias, so we have to explicitly check
                // for the target component of the base intent, which will have been set to
                // the Activity that launched, in order to make this check more robust.
                ComponentName component = task.baseIntent.getComponent();
                if (component == null) continue;
                if (componentsAccepted.contains(component.getClassName())
                        && component.getPackageName().equals(context.getPackageName())) {
                    matchingInfos.add(task);
                }
            }
        }
        return matchingInfos;
    }

    /**
     * Get the {@link AppTask} for a given taskId.
     *
     * @param context The activity context.
     * @param taskId The id of the task whose AppTask will be returned.
     * @return The {@link AppTask} for a given taskId if found, {@code null} otherwise.
     */
    public static @Nullable AppTask getAppTaskFromId(Context context, int taskId) {
        if (sAppTaskForTesting != null) {
            return sAppTaskForTesting;
        }

        ActivityManager am = (ActivityManager) context.getSystemService(Context.ACTIVITY_SERVICE);
        if (am == null) return null;

        for (var appTask : am.getAppTasks()) {
            var taskInfo = getTaskInfoFromTask(appTask);
            if (taskInfo == null) continue;
            int taskInfoId = taskInfo.taskId;
            if (taskInfoId == taskId) {
                return appTask;
            }
        }
        return null;
    }

    public static void setAppTaskForTesting(@Nullable AppTask task) {
        sAppTaskForTesting = task;
        ResettersForTesting.register(() -> sAppTaskForTesting = null);
    }

    public static void setMoveTaskDelegateForTesting(@Nullable MoveTaskDelegate delegate) {
        sMoveTaskDelegateForTesting = delegate;
        ResettersForTesting.register(() -> sMoveTaskDelegateForTesting = null);
    }

    /**
     * Calls the {@link android.app.ActivityManager.AppTask#moveTaskTo} method if supported,
     * otherwise no-op.
     *
     * @param at {@link android.app.ActivityManager.AppTask} on which the method should be called.
     * @param displayId identifier of the target display.
     * @param bounds pixel-based target coordinates relative to the top-left corner of the target
     *     display.
     */
    public static void moveTaskTo(AppTask at, int displayId, Rect bounds) {
        if (sMoveTaskDelegateForTesting != null) {
            sMoveTaskDelegateForTesting.moveTaskTo(at, displayId, bounds);
            return;
        }
        moveTaskToWithPromise(at, displayId, bounds);
    }

    /**
     * Calls the {@link android.app.ActivityManager.AppTask#moveTaskTo} method if supported,
     * otherwise no-op. Trigger callback when this succeeds or fails.
     *
     * @param at {@link android.app.ActivityManager.AppTask} on which the method should be called.
     * @param displayId identifier of the target display.
     * @param bounds pixel-based target coordinates relative to the top-left corner of the target
     *     display.
     * @return A promise fulfilled with a pair of the actual target display id and actual updated
     *     bounds.
     */
    public static Promise<Pair<Integer, Rect>> moveTaskToWithPromise(
            AppTask at, int displayId, Rect bounds) {
        if (sMoveTaskDelegateForTesting != null) {
            return sMoveTaskDelegateForTesting.moveTaskToWithPromise(at, displayId, bounds);
        }
        final Promise<Pair<Integer, Rect>> result = new Promise<>();
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.CINNAMON_BUN) {
            return result;
        }
        final OutcomeReceiver<TaskLocation, Exception> listener =
                new OutcomeReceiver<>() {
                    @Override
                    public void onError(Exception e) {
                        Log.w(TAG, e);
                        result.reject(e);
                    }

                    @Override
                    public void onResult(TaskLocation tl) {
                        Log.d(
                                TAG,
                                "moveTaskTo call returned new task location {displayId: "
                                        + tl.getDisplayId()
                                        + ", bounds: "
                                        + tl.getBounds()
                                        + "}");
                        result.fulfill(Pair.create(tl.getDisplayId(), tl.getBounds()));
                    }
                };
        try {
            // Use a UI thread executor so that the Promise is fulfilled on the thread that
            // created it.
            at.moveTaskTo(
                    new TaskLocation(displayId, bounds),
                    PostTask.getUiUserVisibleExecutor(),
                    listener);
        } catch (Exception e) {
            Log.w(TAG, e);
        }
        return result;
    }
}
