// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.background_task_scheduler.internal;

import android.content.Context;

import org.chromium.base.CommandLine;
import org.chromium.base.ContextUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TraceEvent;
import org.chromium.base.task.AsyncTask;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.SequencedTaskRunner;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.background_task_scheduler.BackgroundTaskScheduler;
import org.chromium.components.background_task_scheduler.BackgroundTaskSchedulerFeatureMap;
import org.chromium.components.background_task_scheduler.TaskIds;
import org.chromium.components.background_task_scheduler.TaskInfo;

import java.util.function.BooleanSupplier;

/**
 * This {@link BackgroundTaskScheduler} is the only one used in production code, and it is used to
 * schedule jobs that run in the background.
 *
 * <p>To get an instance of this class, use {@link BackgroundTaskSchedulerFactory#getScheduler()}.
 */
@NullMarked
class BackgroundTaskSchedulerImpl implements BackgroundTaskScheduler {
    private static final String SWITCH_IGNORE_BACKGROUND_TASKS = "ignore-background-tasks";

    private final BackgroundTaskSchedulerDelegate mSchedulerDelegate;
    // Shared serial background sequence preserves FIFO ordering between cancel() and schedule()
    // Binder IPC calls for the same task ID.
    private final SequencedTaskRunner mSchedulingIpcRunner;
    private final BooleanSupplier mHasVisibleActivities;
    // UI-thread-only count of in-flight async scheduling/cancel tasks.
    private int mPendingSchedulingIpcCount;

    /** Constructor only for {@link BackgroundTaskSchedulerFactory} and internal component tests. */
    BackgroundTaskSchedulerImpl(BackgroundTaskSchedulerDelegate schedulerDelegate) {
        this(
                schedulerDelegate,
                PostTask.createSequencedTaskRunner(TaskTraits.BEST_EFFORT_MAY_BLOCK),
                BackgroundTaskSchedulerFactoryInternal::hasVisibleActivities);
    }

    BackgroundTaskSchedulerImpl(
            BackgroundTaskSchedulerDelegate schedulerDelegate,
            SequencedTaskRunner schedulingIpcRunner,
            BooleanSupplier hasVisibleActivities) {
        mSchedulerDelegate = schedulerDelegate;
        mSchedulingIpcRunner = schedulingIpcRunner;
        mHasVisibleActivities = hasVisibleActivities;
    }

    /**
     * Returns whether Binder IPC for {@code taskId} may run asynchronously off the UI thread. Only
     * explicitly audited fire-and-forget download tasks are listed so {@code TaskIds.TEST}, callers
     * that inspect {@link #schedule(Context, TaskInfo)}'s boolean return value, and unlisted task
     * IDs keep synchronous IPC for both {@code schedule()} and {@code cancel()}.
     */
    private static boolean isAsyncSchedulingIpcAllowed(int taskId) {
        return switch (taskId) {
            case TaskIds.DOWNLOAD_SERVICE_JOB_ID,
                    TaskIds.DOWNLOAD_CLEANUP_JOB_ID,
                    TaskIds.DOWNLOAD_AUTO_RESUMPTION_UNMETERED_JOB_ID,
                    TaskIds.DOWNLOAD_AUTO_RESUMPTION_ANY_NETWORK_JOB_ID ->
                    true;
            default -> false;
        };
    }

    private boolean shouldUseAsyncSchedulingIpc(int taskId) {
        if (!isAsyncSchedulingIpcAllowed(taskId)) {
            return false;
        }
        // Only offload IPC while Chrome has a visible activity: background-only wakeups (e.g.
        // JobService) can be frozen or killed right after returning, so they keep synchronous IPC
        // before releasing their job lease.
        // If an async IPC is already queued, keep routing follow-up calls to the serial runner
        // until it drains so a later synchronous call cannot overtake an earlier queued one.
        boolean canOffloadNow =
                mHasVisibleActivities.getAsBoolean() || mPendingSchedulingIpcCount > 0;
        return canOffloadNow
                && BackgroundTaskSchedulerFeatureMap.BACKGROUND_TASK_SCHEDULER_ASYNC_IPC_FLAG
                        .isEnabled();
    }

    private boolean scheduleOnDelegate(Context context, TaskInfo taskInfo) {
        SchedulingVisitor schedulingVisitor = new SchedulingVisitor(context, taskInfo);
        taskInfo.getTimingInfo().accept(schedulingVisitor);
        return schedulingVisitor.getSuccess();
    }

    private void scheduleAsync(TaskInfo taskInfo) {
        mPendingSchedulingIpcCount++;
        new AsyncTask<Boolean>() {
            @Override
            protected Boolean doInBackground() {
                try (TraceEvent bgTe =
                        TraceEvent.scoped(
                                "BackgroundTaskScheduler.scheduleAsync",
                                Integer.toString(taskInfo.getTaskId()))) {
                    return scheduleOnDelegate(ContextUtils.getApplicationContext(), taskInfo);
                }
            }

            @Override
            protected void onPostExecute(Boolean success) {
                mPendingSchedulingIpcCount--;
                BackgroundTaskSchedulerUma.getInstance()
                        .reportTaskScheduled(taskInfo.getTaskId(), success);
            }

            @Override
            protected void onCancelled() {
                mPendingSchedulingIpcCount--;
            }
        }.executeOnTaskRunner(mSchedulingIpcRunner);
    }

    private void cancelAsync(int taskId) {
        mPendingSchedulingIpcCount++;
        new AsyncTask<@Nullable Void>() {
            @Override
            protected @Nullable Void doInBackground() {
                try (TraceEvent bgTe =
                        TraceEvent.scoped(
                                "BackgroundTaskScheduler.cancelAsync", Integer.toString(taskId))) {
                    mSchedulerDelegate.cancel(ContextUtils.getApplicationContext(), taskId);
                }
                return null;
            }

            @Override
            protected void onPostExecute(@Nullable Void unused) {
                mPendingSchedulingIpcCount--;
                BackgroundTaskSchedulerUma.getInstance().reportTaskCanceled(taskId);
            }

            @Override
            protected void onCancelled() {
                mPendingSchedulingIpcCount--;
            }
        }.executeOnTaskRunner(mSchedulingIpcRunner);
    }

    @Override
    public boolean schedule(Context context, TaskInfo taskInfo) {
        if (CommandLine.getInstance().hasSwitch(SWITCH_IGNORE_BACKGROUND_TASKS)) {
            // When background tasks finish executing, they leave a cached process, which
            // artificially inflates startup metrics that are based on events near to process
            // creation.
            return true;
        }
        try (TraceEvent te =
                TraceEvent.scoped(
                        "BackgroundTaskScheduler.schedule",
                        Integer.toString(taskInfo.getTaskId()))) {
            ThreadUtils.assertOnUiThread();

            if (shouldUseAsyncSchedulingIpc(taskInfo.getTaskId())) {
                scheduleAsync(taskInfo);
                // Async callers ignore the return value; UMA still records the delegate outcome.
                return true;
            }

            boolean success = scheduleOnDelegate(context, taskInfo);
            BackgroundTaskSchedulerUma.getInstance()
                    .reportTaskScheduled(taskInfo.getTaskId(), success);
            return success;
        }
    }

    private class SchedulingVisitor implements TaskInfo.TimingInfoVisitor {
        private final Context mContext;
        private final TaskInfo mTaskInfo;
        private boolean mSuccess;

        SchedulingVisitor(Context context, TaskInfo taskInfo) {
            mContext = context;
            mTaskInfo = taskInfo;
        }

        // Only valid after a TimingInfo object was visited.
        boolean getSuccess() {
            return mSuccess;
        }

        @Override
        public void visit(TaskInfo.OneOffInfo oneOffInfo) {
            mSuccess = mSchedulerDelegate.schedule(mContext, mTaskInfo);
        }

        @Override
        public void visit(TaskInfo.PeriodicInfo periodicInfo) {
            mSuccess = mSchedulerDelegate.schedule(mContext, mTaskInfo);
        }
    }

    @Override
    public void cancel(Context context, int taskId) {
        try (TraceEvent te =
                TraceEvent.scoped("BackgroundTaskScheduler.cancel", Integer.toString(taskId))) {
            ThreadUtils.assertOnUiThread();
            if (shouldUseAsyncSchedulingIpc(taskId)) {
                cancelAsync(taskId);
                return;
            }
            BackgroundTaskSchedulerUma.getInstance().reportTaskCanceled(taskId);

            mSchedulerDelegate.cancel(context, taskId);
        }
    }

    @Override
    public void doMaintenance() {
        try (TraceEvent te = TraceEvent.scoped("BackgroundTaskScheduler.checkForOSUpgrade")) {
            ThreadUtils.assertOnUiThread();

            BackgroundTaskSchedulerUma.getInstance().flushStats();
        }
    }
}
