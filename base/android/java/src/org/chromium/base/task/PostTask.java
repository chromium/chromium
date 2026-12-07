// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base.task;

import static org.chromium.build.NullUtil.assumeNonNull;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;

import org.chromium.base.JavaUtils;
import org.chromium.base.Log;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.build.BuildConfig;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.NullUnmarked;
import org.chromium.build.annotations.Nullable;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.Callable;
import java.util.concurrent.Executor;
import java.util.concurrent.FutureTask;
import java.util.concurrent.TimeUnit;

import javax.annotation.concurrent.GuardedBy;

/**
 * Java interface to the native chromium scheduler. Note tasks can be posted before native
 * initialization, but task prioritization is extremely limited. Once the native scheduler is ready,
 * tasks will be migrated over.
 */
@NullMarked
@JNINamespace("base")
public class PostTask {
    private static final String TAG = "PostTask";
    static final boolean ENABLE_TASK_ORIGINS = BuildConfig.ENABLE_ASSERTS;
    private static final Object sPreNativeTaskRunnerLock = new Object();

    @GuardedBy("sPreNativeTaskRunnerLock")
    private static @Nullable List<TaskRunnerImpl> sPreNativeTaskRunners = new ArrayList<>();

    // Volatile is sufficient for synchronization here since we never need to read-write. This is a
    // one-way switch (outside of testing) and volatile makes writes to it immediately visible to
    // other threads.
    private static volatile boolean sNativeInitialized;
    // Temporary boolean for an experiment crbug.com/489983480
    // shuts down the thread pool when its no longer needed
    // This variable is read by the main thread, but can be written from either
    // the main thread or the background thread depending on whether WebView has been
    // started asynchronously or not.
    private static volatile boolean sShutdownPostTaskPreNativeThreadPoolEnabled;
    private static volatile boolean sDisablePreNativeUiTasks;
    private static ChromeThreadPoolExecutor sPrenativeThreadPoolExecutor =
            new ChromeThreadPoolExecutor();
    private static volatile @Nullable Executor sPrenativeThreadPoolExecutorForTesting;
    private static volatile @Nullable DelayedExecutorForTesting
            sPrenativeThreadPoolDelayedExecutorForTesting;
    private static final @Nullable ThreadLocal<TaskOriginException> sTaskOrigin =
            ENABLE_TASK_ORIGINS ? new ThreadLocal<>() : null;
    private static final TaskRunner[] sTraitsToRunnerMap =
            new TaskRunner[TaskTraits.UI_TRAITS_END + 1];

    static {
        resetTaskRunner();
    }

    // Used by AsyncTask / ChainedTask to auto-cancel tasks from prior tests.
    static int sTestIterationForTesting;

    private static class TaskOriginRunnable implements Runnable {
        private final @Nullable TaskOriginException mTaskOrigin;
        private final Runnable mWrappedRunnable;

        TaskOriginRunnable(@Nullable TaskOriginException taskOrigin, Runnable wrappedRunnable) {
            this.mTaskOrigin = taskOrigin;
            this.mWrappedRunnable = wrappedRunnable;
        }

        @Override
        public void run() {
            var taskOrigin = assumeNonNull(sTaskOrigin);
            taskOrigin.set(mTaskOrigin);
            try {
                mWrappedRunnable.run();
            } catch (Throwable t) {
                JavaUtils.throwUnchecked(maybeAddTaskOrigin(t));
            } finally {
                taskOrigin.remove();
            }
        }
    }

    /** Schedules delayed tasks to run on an Executor after a delay. */
    public interface DelayedExecutorForTesting {
        void scheduleDelayedTask(Runnable task, long delay);
    }

    private static boolean isUiTaskTraits(@TaskTraits int taskTraits) {
        return taskTraits >= TaskTraits.UI_TRAITS_START;
    }

    public static void setShutdownPostTaskPreNativeThreadPoolEnabled(boolean enabled) {
        sShutdownPostTaskPreNativeThreadPoolEnabled = enabled;
    }

    /**
     * Creates and returns a SequencedTaskRunner. SequencedTaskRunners automatically destroy
     * themselves, so the destroy() function is not required to be called.
     *
     * @param taskTraits The TaskTraits that describe the desired TaskRunner.
     * @return The TaskRunner for the specified TaskTraits.
     */
    public static SequencedTaskRunner createSequencedTaskRunner(@TaskTraits int taskTraits) {
        if (isUiTaskTraits(taskTraits)) {
            return (SequencedTaskRunner) sTraitsToRunnerMap[taskTraits];
        }
        return new SequencedTaskRunnerImpl(taskTraits);
    }

    /**
     * @param taskTraits The TaskTraits that describe the desired TaskRunner.
     * @param task The task to be run with the specified traits.
     */
    public static void postTask(@TaskTraits int taskTraits, Runnable task) {
        postDelayedTask(taskTraits, task, 0);
    }

    /**
     * Do not call this method directly unless forwarding a location object. Use {@link
     * #postTask(int, Runnable)} instead.
     *
     * <p>Overload of {@link #postTask(int, Runnable)} for the Java location rewriter.
     */
    public static void postTask(
            @TaskTraits int taskTraits, Runnable task, @Nullable Location location) {
        postDelayedTask(taskTraits, task, 0, location);
    }

    /**
     * @param taskTraits The TaskTraits that describe the desired TaskRunner.
     * @param task The task to be run with the specified traits.
     * @param delay The delay in milliseconds before the task can be run.
     */
    public static void postDelayedTask(@TaskTraits int taskTraits, Runnable task, long delay) {
        postDelayedTask(taskTraits, task, delay, null);
    }

    /**
     * Do not call this method directly unless forwarding a location object. Use {@link
     * #postDelayedTask(int, Runnable, long)} instead.
     *
     * <p>Overload of {@link #postDelayedTask(int, Runnable, long)} for the Java location rewriter.
     */
    public static void postDelayedTask(
            @TaskTraits int taskTraits, Runnable task, long delay, @Nullable Location location) {
        sTraitsToRunnerMap[taskTraits].postDelayedTask(task, delay, location);
    }

    /**
     * This function executes the task immediately if given UI task traits, and the current thread
     * is the UI thread.
     *
     * <p>Use this only for trivial tasks as it ignores task priorities.
     *
     * @param taskTraits The TaskTraits that describe the desired TaskRunner.
     * @param task The task to be run with the specified traits.
     */
    public static void runOrPostTask(@TaskTraits int taskTraits, Runnable task) {
        runOrPostTask(taskTraits, task, null);
    }

    /**
     * Do not call this method directly unless forwarding a location object. Use {@link
     * #runOrPostTask(int, Runnable)} instead.
     *
     * <p>Overload of {@link #runOrPostTask(int, Runnable)} for the Java location rewriter.
     */
    public static void runOrPostTask(
            @TaskTraits int taskTraits, Runnable task, @Nullable Location location) {
        if (canRunTaskImmediately(taskTraits)) {
            task.run();
        } else {
            postTask(taskTraits, task, location);
        }
    }

    /**
     * Returns true if the traits are UI traits, the current thread is the UI thread and running UI
     * tasks before native init is allowed.
     */
    public static boolean canRunTaskImmediately(@TaskTraits int taskTraits) {
        return isUiTaskTraits(taskTraits)
                && ThreadUtils.runningOnUiThread()
                && canRunUiTaskBeforeNativeInit(taskTraits);
    }

    /**
     * Executes the task immediately if the current thread is the UI thread, otherwise it posts it
     * and blocks until the task finishes.
     *
     * <p>Usage outside of testing contexts is discouraged. Prefer callbacks in order to avoid
     * blocking.
     *
     * @param taskTraits The TaskTraits that describe the desired TaskRunner.
     * @param c The task to be run with the specified traits.
     * @return The result of the callable
     */
    public static <T extends @Nullable Object> T runSynchronously(
            @TaskTraits int taskTraits, Callable<T> c) {
        return runSynchronously(taskTraits, c, null);
    }

    /**
     * Do not call this method directly unless forwarding a location object. Use {@link
     * #runSynchronously(int, Callable)} instead.
     *
     * <p>Overload of {@link #runSynchronously(int, Callable)} for the Java location rewriter.
     */
    public static <T extends @Nullable Object> T runSynchronously(
            @TaskTraits int taskTraits, Callable<T> c, @Nullable Location location) {
        return runSynchronouslyInternal(taskTraits, new FutureTask<T>(c), location);
    }

    /**
     * This function executes the task immediately if the current thread is the UI thread, otherwise
     * it posts it and blocks until the task finishes.
     *
     * <p>Usage outside of testing contexts is discouraged. Prefer callbacks in order to avoid
     * blocking.
     *
     * @param taskTraits The TaskTraits that describe the desired TaskRunner.
     * @param r The task to be run with the specified traits.
     */
    public static void runSynchronously(@TaskTraits int taskTraits, Runnable r) {
        runSynchronously(taskTraits, r, null);
    }

    /**
     * Do not call this method directly unless forwarding a location object. Use {@link
     * #runSynchronously(int, Runnable)} instead.
     *
     * <p>Overload of {@link #runSynchronously(int, Runnable)} for the Java location rewriter.
     */
    public static void runSynchronously(
            @TaskTraits int taskTraits, Runnable r, @Nullable Location location) {
        runSynchronouslyInternal(taskTraits, new FutureTask<@Nullable Void>(r, null), location);
    }

    @NullUnmarked // https://github.com/uber/NullAway/issues/1075
    private static <T extends @Nullable Object> T runSynchronouslyInternal(
            @TaskTraits int taskTraits, FutureTask<T> task, @Nullable Location location) {
        // Ensure no task origin "caused by" is added, since we are wrapping in a RuntimeException
        // anyways.
        Runnable r = ENABLE_TASK_ORIGINS ? populateTaskOrigin(null, task) : task;
        runOrPostTask(taskTraits, r, location);
        try {
            return task.get();
        } catch (Exception e) {
            // Use a RuntimeException rather than ExecutionException so that callers are not forced
            // to add try/catch.
            // Wrap the "caused by" rather than the ExecutionException to avoid excessive wrapping.
            throw new RuntimeException(e.getCause());
        }
    }

    /**
     * Lets a test override the pre-native thread pool executor.
     *
     * @param executor The Executor to use for pre-native thread pool tasks.
     */
    public static void setPrenativeThreadPoolExecutorForTesting(Executor executor) {
        sPrenativeThreadPoolExecutorForTesting = executor;
        ResettersForTesting.register(() -> sPrenativeThreadPoolExecutorForTesting = null);
    }

    /**
     * @return The current Executor that PrenativeThreadPool tasks should run on.
     */
    static Executor getPrenativeThreadPoolExecutor() {
        if (sPrenativeThreadPoolExecutorForTesting != null) {
            return sPrenativeThreadPoolExecutorForTesting;
        }
        return sPrenativeThreadPoolExecutor;
    }

    /**
     * Lets a test override _delayed_ task execution with a thread pool executor.
     *
     * <p>Outside of tests, non-UI delayed tasks always wait for native Post Task to execute them.
     *
     * @param executor The DelayedExecutorForTesting to post pre-native delayed thread pool tasks.
     */
    public static void setPrenativeThreadPoolDelayedExecutorForTesting(
            DelayedExecutorForTesting executor) {
        sPrenativeThreadPoolDelayedExecutorForTesting = executor;
        ResettersForTesting.register(() -> sPrenativeThreadPoolDelayedExecutorForTesting = null);
    }

    /**
     * @return The DelayedExecutorForTesting that PrenativeThreadPool delayed tasks should run on.
     *     Returns null in production, as delayed tasks are only run on native PostTask.
     */
    static @Nullable DelayedExecutorForTesting getPrenativeThreadPoolDelayedExecutor() {
        if (sPrenativeThreadPoolDelayedExecutorForTesting != null) {
            return sPrenativeThreadPoolDelayedExecutorForTesting;
        }
        return null;
    }

    public static @Nullable Exception getTaskOrigin() {
        if (ENABLE_TASK_ORIGINS) {
            assumeNonNull(sTaskOrigin);
            return sTaskOrigin.get();
        }
        return null;
    }

    /**
     * Adds the active TaskOriginException (if applicable) as the last "Caused By" to the given
     * exception.
     */
    public static <T extends Throwable> T maybeAddTaskOrigin(T exception) {
        Exception taskOrigin = getTaskOrigin();
        if (taskOrigin != null) {
            Throwable t = exception;
            while (t.getCause() != null) {
                t = t.getCause();
                assert !(t instanceof TaskOriginException)
                        : "Already wrapped: " + Log.getStackTraceString(exception);
            }
            try {
                t.initCause(taskOrigin);
            } catch (Exception e) {
                // Can happen if the cause of the exception was explicitly set to "null", which most
                // commonly happens for exceptions that have been deserialized.
            }
        }
        return exception;
    }

    /**
     * @param taskOrigin If null, ensures no origin will be added.
     */
    static Runnable populateTaskOrigin(
            @Nullable TaskOriginException taskOrigin, Runnable origTask) {
        // If runnable was wrapped higher up in the stack, then do not add another origin.
        if (origTask instanceof TaskOriginRunnable) {
            return origTask;
        }
        return new TaskOriginRunnable(taskOrigin, origTask);
    }

    /**
     * Called by every TaskRunnerImpl on its creation, attempts to register this TaskRunner as
     * pre-native, unless the native scheduler has been initialized already, and informs the caller
     * about the outcome.
     *
     * @param taskRunner The TaskRunnerImpl to be registered.
     * @return If the taskRunner got registered as pre-native.
     */
    static boolean registerPreNativeTaskRunner(TaskRunnerImpl taskRunner) {
        synchronized (sPreNativeTaskRunnerLock) {
            if (sPreNativeTaskRunners == null) return false;
            sPreNativeTaskRunners.add(taskRunner);
            return true;
        }
    }

    /** Returns whether the native scheduler is ready, i.e. tasks run on the native ThreadPool. */
    static boolean isNativeSchedulerReady() {
        return sNativeInitialized;
    }

    @CalledByNative
    private static void onNativeSchedulerReady() {
        // Unit tests call this multiple times.
        if (sNativeInitialized) return;
        sNativeInitialized = true;
        List<TaskRunnerImpl> preNativeTaskRunners;
        synchronized (sPreNativeTaskRunnerLock) {
            assert sPreNativeTaskRunners != null;
            preNativeTaskRunners = sPreNativeTaskRunners;
            sPreNativeTaskRunners = null;
        }
        for (TaskRunnerImpl taskRunner : preNativeTaskRunners) {
            taskRunner.initNativeTaskRunner();
        }
        if (sShutdownPostTaskPreNativeThreadPoolEnabled) {
            PostTask.postTask(
                    TaskTraits.BEST_EFFORT,
                    () -> {
                        sPrenativeThreadPoolExecutor.shutdown();
                    });
        }
    }

    /** Drops all queued pre-native tasks. */
    public static void flushJobsAndResetForTesting() throws InterruptedException {
        ChromeThreadPoolExecutor executor = sPrenativeThreadPoolExecutor;
        // Potential race condition, but by checking queue size first we overcount if anything.
        int taskCount = executor.getQueue().size() + executor.getActiveCount();
        if (taskCount > 0) {
            executor.shutdownNow();
            executor.awaitTermination(1, TimeUnit.SECONDS);
            sPrenativeThreadPoolExecutor = new ChromeThreadPoolExecutor();
        }
        synchronized (sPreNativeTaskRunnerLock) {
            // Clear rather than rely on sTestIterationForTesting in case there are task runners
            // that are stored in static fields (re-used between tests).
            if (sPreNativeTaskRunners != null) {
                for (TaskRunnerImpl taskRunner : sPreNativeTaskRunners) {
                    // Clearing would not reliably work in non-robolectric environments since
                    // a currently running background task could post a new task after the queue
                    // is cleared. However, Robolectric controls executors to prevent actual
                    // concurrency, so this approach should work fine.
                    taskCount += taskRunner.clearTaskQueueForTesting();
                }
            }
            sTestIterationForTesting++;
        }
        sPrenativeThreadPoolExecutorForTesting = null;
        sPrenativeThreadPoolDelayedExecutorForTesting = null;
        if (taskCount > 0) {
            Log.w(TAG, "%d background task(s) existed after test finished.", taskCount);
        }
    }

    /**
     * If set to true, prevents directly running or forwarding pre-native non-startup UI tasks to
     * the Android UI thread handler. Instead, those tasks are left in the pre-native queue and thus
     * handled by the native task runner.
     */
    public static void disablePreNativeUiTasks(boolean disable) {
        sDisablePreNativeUiTasks = disable;
    }

    static boolean canRunUiTaskBeforeNativeInit(@TaskTraits int taskTraits) {
        return taskTraits == TaskTraits.UI_STARTUP || !sDisablePreNativeUiTasks;
    }

    public static void resetUiThreadForTesting() {
        // UI Thread cannot be reset cleanly after native initialization.
        assert !sNativeInitialized;
    }

    @CalledByNative
    private static void resetTaskRunner() {
        for (@TaskTraits int i = 0; i <= TaskTraits.THREAD_POOL_TRAITS_END; i++) {
            sTraitsToRunnerMap[i] = new TaskRunnerImpl(i);
        }
        for (@TaskTraits int i = TaskTraits.UI_TRAITS_START; i <= TaskTraits.UI_TRAITS_END; i++) {
            sTraitsToRunnerMap[i] = new UiThreadTaskRunnerImpl(i);
        }
    }

    public static TaskRunner getTaskRunner(@TaskTraits int taskTraits) {
        return sTraitsToRunnerMap[taskTraits];
    }

    public static TaskRunner getUiBestEffortExecutor() {
        return sTraitsToRunnerMap[TaskTraits.UI_BEST_EFFORT];
    }

    public static TaskRunner getUiUserVisibleExecutor() {
        return sTraitsToRunnerMap[TaskTraits.UI_USER_VISIBLE];
    }

    public static TaskRunner getUiUserBlockingExecutor() {
        return sTraitsToRunnerMap[TaskTraits.UI_USER_BLOCKING];
    }

    public static TaskRunner getBackgroundBestEffortExecutor() {
        return sTraitsToRunnerMap[TaskTraits.BEST_EFFORT];
    }

    public static TaskRunner getBackgroundBestEffortMayBlockExecutor() {
        return sTraitsToRunnerMap[TaskTraits.BEST_EFFORT_MAY_BLOCK];
    }

    public static TaskRunner getBackgroundUserVisibleExecutor() {
        return sTraitsToRunnerMap[TaskTraits.USER_VISIBLE];
    }

    public static TaskRunner getBackgroundUserBlockingExecutor() {
        return sTraitsToRunnerMap[TaskTraits.USER_BLOCKING];
    }

    public static TaskRunner getBackgroundUserBlockingMayBlockExecutor() {
        return sTraitsToRunnerMap[TaskTraits.USER_BLOCKING_MAY_BLOCK];
    }
}
