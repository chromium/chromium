// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base.task;

import android.os.Binder;
import android.os.Process;

import androidx.annotation.IntDef;
import androidx.annotation.MainThread;
import androidx.annotation.WorkerThread;

import org.chromium.base.Log;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TraceEvent;
import org.chromium.build.BuildConfig;
import org.chromium.build.annotations.DoNotInline;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.HashSet;
import java.util.Set;
import java.util.concurrent.Callable;
import java.util.concurrent.CancellationException;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.Executor;
import java.util.concurrent.FutureTask;
import java.util.concurrent.RejectedExecutionHandler;
import java.util.concurrent.ThreadPoolExecutor;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.TimeoutException;
import java.util.concurrent.atomic.AtomicBoolean;

/**
 * A Chromium version of android.os.AsyncTask.
 *
 * <p>The API is quite close to Android's Oreo version, but with a number of things removed.
 *
 * @param <Result> Return type of the background task.
 */
@NullMarked
public abstract class AsyncTask<Result extends @Nullable Object> {
    private static final String TAG = "AsyncTask";

    // Guarded by synchronized (sActiveTasksForTesting).
    private static final @Nullable Set<AsyncTask<?>> sActiveTasksForTesting =
            BuildConfig.IS_FOR_TEST ? new HashSet<>() : null;

    /**
     * An {@link Executor} that can be used to execute tasks in parallel. We use the lowest task
     * priority, and mayBlock = true since any user of this could block.
     */
    public static final LocationAwareExecutor THREAD_POOL_EXECUTOR =
            new LocationAwareExecutor() {
                @Override
                public void execute(Runnable r, @Nullable Location location) {
                    PostTask.postTask(TaskTraits.BEST_EFFORT_MAY_BLOCK, r, location);
                }
            };

    /**
     * An {@link Executor} that executes tasks one at a time in serial order. This serialization is
     * global to a particular process.
     */
    public static final LocationAwareExecutor SERIAL_EXECUTOR = new SerialExecutor();

    private static final StealRunnableHandler STEAL_RUNNABLE_HANDLER = new StealRunnableHandler();

    private final Callable<Result> mWorker;
    private final NamedFutureTask mFuture;

    private volatile @Status int mStatus = Status.PENDING;

    private final AtomicBoolean mCancelled = new AtomicBoolean();
    private final AtomicBoolean mTaskInvoked = new AtomicBoolean();
    private final int mIterationIdForTesting = PostTask.sTestIterationForTesting;
    // Guarded by synchronized (sActiveTasksForTesting).
    private boolean mIsRunningForTesting;

    private static class StealRunnableHandler implements RejectedExecutionHandler {
        @Override
        public void rejectedExecution(Runnable r, ThreadPoolExecutor executor) {
            THREAD_POOL_EXECUTOR.execute(
                    () -> {
                        // The Runnable may (and sometimes does) change the thread priority. Make
                        // sure that it doesn't persist beyond it. See crbug.com/374157901 for
                        // details.
                        int priority = Process.getThreadPriority(Process.myTid());
                        try {
                            r.run();
                        } finally {
                            Process.setThreadPriority(Process.myTid(), priority);
                        }
                    });
        }
    }

    /**
     * Indicates the current status of the task. Each status will be set only once during the
     * lifetime of a task.
     */
    @IntDef({Status.PENDING, Status.RUNNING, Status.FINISHED})
    @Retention(RetentionPolicy.SOURCE)
    public @interface Status {
        /** Indicates that the task has not been executed yet. */
        int PENDING = 0;

        /** Indicates that the task is running. */
        int RUNNING = 1;

        /** Indicates that {@link AsyncTask#onPostExecute} has finished. */
        int FINISHED = 2;
    }

    @SuppressWarnings("NoAndroidAsyncTaskCheck")
    public static void takeOverAndroidThreadPool() {
        ThreadPoolExecutor exec = (ThreadPoolExecutor) android.os.AsyncTask.THREAD_POOL_EXECUTOR;
        if (exec.isShutdown()) {
            assert exec.getRejectedExecutionHandler() == STEAL_RUNNABLE_HANDLER;
            return;
        }
        exec.setRejectedExecutionHandler(STEAL_RUNNABLE_HANDLER);
        exec.shutdown();
    }

    /** Creates a new asynchronous task. This constructor must be invoked on the UI thread. */
    public AsyncTask() {
        mWorker =
                () -> {
                    mTaskInvoked.set(true);
                    Result result = null;
                    try {
                        result = doInBackground();
                        Binder.flushPendingCommands();
                    } catch (Throwable tr) {
                        mCancelled.set(true);
                        throw tr;
                    } finally {
                        postResult(result);
                    }
                    return result;
                };

        mFuture = new NamedFutureTask(mWorker);
    }

    private void postResultIfNotInvoked(@Nullable Result result) {
        final boolean wasTaskInvoked = mTaskInvoked.get();
        if (!wasTaskInvoked) {
            postResult(result);
        }
    }

    private void postResult(@Nullable Result result) {
        // We check if this task is of a type which does not require post-execution.
        if (this instanceof BackgroundOnlyAsyncTask) {
            mStatus = Status.FINISHED;
            if (sActiveTasksForTesting != null) {
                synchronized (sActiveTasksForTesting) {
                    if (!mIsRunningForTesting) {
                        sActiveTasksForTesting.remove(this);
                    }
                }
            }
        } else if (mIterationIdForTesting == PostTask.sTestIterationForTesting) {
            ThreadUtils.postOnUiThread(
                    () -> {
                        finish(result);
                    });
        }
    }

    /**
     * Returns the current status of this task.
     *
     * @return The current status.
     */
    public final @Status int getStatus() {
        return mStatus;
    }

    /**
     * Override this method to perform a computation on a background thread.
     *
     * @return A result, defined by the subclass of this task.
     * @see #onPreExecute()
     * @see #onPostExecute
     */
    @WorkerThread
    protected abstract Result doInBackground();

    /**
     * Runs on the UI thread before {@link #doInBackground}.
     *
     * @see #onPostExecute
     * @see #doInBackground
     */
    @MainThread
    protected void onPreExecute() {}

    /**
     * Runs on the UI thread after {@link #doInBackground}. The specified result is the value
     * returned by {@link #doInBackground}.
     *
     * <p>This method won't be invoked if the task was cancelled.
     *
     * <p>Must be overridden by subclasses. If a subclass doesn't need post-execution, is should
     * extend BackgroundOnlyAsyncTask instead.
     *
     * @param result The result of the operation computed by {@link #doInBackground}.
     * @see #onPreExecute
     * @see #doInBackground
     * @see #onCancelled(Object)
     */
    @SuppressWarnings({"UnusedDeclaration"})
    @MainThread
    protected abstract void onPostExecute(Result result);

    /**
     * Runs on the UI thread after {@link #cancel(boolean)} is invoked and {@link #doInBackground()}
     * has finished.
     *
     * <p>The default implementation simply invokes {@link #onCancelled()} and ignores the result.
     * If you write your own implementation, do not call <code>super.onCancelled(result)</code>.
     *
     * @param result The result, if any, computed in {@link #doInBackground()}, can be null
     * @see #cancel(boolean)
     * @see #isCancelled()
     */
    @SuppressWarnings({"UnusedParameters"})
    @MainThread
    protected void onCancelled(@Nullable Result result) {
        onCancelled();
    }

    /**
     * <p>Applications should preferably override {@link #onCancelled(Object)}.
     * This method is invoked by the default implementation of
     * {@link #onCancelled(Object)}.</p>
     *
     * <p>Runs on the UI thread after {@link #cancel(boolean)} is invoked and
     * {@link #doInBackground()} has finished.</p>
     *
     * @see #onCancelled(Object)
     * @see #cancel(boolean)
     * @see #isCancelled()
     */
    @MainThread
    protected void onCancelled() {}

    /**
     * Returns <tt>true</tt> if this task was cancelled before it completed
     * normally. If you are calling {@link #cancel(boolean)} on the task,
     * the value returned by this method should be checked periodically from
     * {@link #doInBackground()} to end the task as soon as possible.
     *
     * @return <tt>true</tt> if task was cancelled before it completed
     *
     * @see #cancel(boolean)
     */
    public final boolean isCancelled() {
        return mCancelled.get();
    }

    /**
     * <p>Attempts to cancel execution of this task.  This attempt will
     * fail if the task has already completed, already been cancelled,
     * or could not be cancelled for some other reason. If successful,
     * and this task has not started when <tt>cancel</tt> is called,
     * this task should never run. If the task has already started,
     * then the <tt>mayInterruptIfRunning</tt> parameter determines
     * whether the thread executing this task should be interrupted in
     * an attempt to stop the task.</p>
     *
     * <p>Calling this method will result in {@link #onCancelled(Object)} being
     * invoked on the UI thread after {@link #doInBackground()}
     * returns. Calling this method guarantees that {@link #onPostExecute(Object)}
     * is never invoked. After invoking this method, you should check the
     * value returned by {@link #isCancelled()} periodically from
     * {@link #doInBackground()} to finish the task as early as
     * possible.</p>
     *
     * @param mayInterruptIfRunning <tt>true</tt> if the thread executing this
     *        task should be interrupted; otherwise, in-progress tasks are allowed
     *        to complete.
     *
     * @return <tt>false</tt> if the task could not be cancelled,
     *         typically because it has already completed normally;
     *         <tt>true</tt> otherwise
     *
     * @see #isCancelled()
     * @see #onCancelled(Object)
     */
    public final boolean cancel(boolean mayInterruptIfRunning) {
        mCancelled.set(true);
        return mFuture.cancel(mayInterruptIfRunning);
    }

    /**
     * Waits if necessary for the computation to complete, and then retrieves its result.
     *
     * @return The computed result.
     * @throws CancellationException If the computation was cancelled.
     * @throws ExecutionException If the computation threw an exception.
     * @throws InterruptedException If the current thread was interrupted while waiting.
     */
    @DoNotInline
    // The string passed is safe since it is class and method name.
    @SuppressWarnings("NoDynamicStringsInTraceEventCheck")
    public final Result get() throws InterruptedException, ExecutionException {
        Result r;
        if (mStatus != Status.FINISHED && ThreadUtils.runningOnUiThread()) {
            StackTraceElement[] stackTrace = new Exception().getStackTrace();
            String caller = "";
            if (stackTrace.length > 1) {
                caller = stackTrace[1].getClassName() + '.' + stackTrace[1].getMethodName() + '.';
            }
            try (TraceEvent e = TraceEvent.scoped(caller + "AsyncTask.get")) {
                r = mFuture.get();
            }
        } else {
            r = mFuture.get();
        }
        return r;
    }

    /**
     * Waits if necessary for at most the given time for the computation to complete, and then
     * retrieves its result.
     *
     * @param timeout Time to wait before cancelling the operation.
     * @param unit The time unit for the timeout.
     * @return The computed result.
     * @throws CancellationException If the computation was cancelled.
     * @throws ExecutionException If the computation threw an exception.
     * @throws InterruptedException If the current thread was interrupted while waiting.
     * @throws TimeoutException If the wait timed out.
     */
    @DoNotInline
    // The string passed is safe since it is class and method name.
    @SuppressWarnings("NoDynamicStringsInTraceEventCheck")
    public final Result get(long timeout, TimeUnit unit)
            throws InterruptedException, ExecutionException, TimeoutException {
        Result r;
        if (mStatus != Status.FINISHED && ThreadUtils.runningOnUiThread()) {
            StackTraceElement[] stackTrace = new Exception().getStackTrace();
            String caller = "";
            if (stackTrace.length > 1) {
                caller = stackTrace[1].getClassName() + '.' + stackTrace[1].getMethodName() + '.';
            }
            try (TraceEvent e = TraceEvent.scoped(caller + "AsyncTask.get")) {
                r = mFuture.get(timeout, unit);
            }
        } else {
            r = mFuture.get(timeout, unit);
        }
        return r;
    }

    @SuppressWarnings({"MissingCasesInEnumSwitch"})
    private void executionPreamble() {
        if (mStatus != Status.PENDING) {
            switch (mStatus) {
                case Status.RUNNING:
                    throw new IllegalStateException(
                            "Cannot execute task:" + " the task is already running.");
                case Status.FINISHED:
                    throw new IllegalStateException(
                            "Cannot execute task:"
                                    + " the task has already been executed "
                                    + "(a task can be executed only once)");
            }
        }

        mStatus = Status.RUNNING;
        if (sActiveTasksForTesting != null) {
            synchronized (sActiveTasksForTesting) {
                sActiveTasksForTesting.add(this);
                sActiveTasksForTesting.notifyAll();
            }
        }

        onPreExecute();
    }

    /**
     * Executes the task with the specified parameters. The task returns
     * itself (this) so that the caller can keep a reference to it.
     *
     * <p>This method is typically used with {@link #THREAD_POOL_EXECUTOR} to
     * allow multiple tasks to run in parallel on a pool of threads managed by
     * AsyncTask, however you can also use your own {@link Executor} for custom
     * behavior.
     *
     * <p><em>Warning:</em> Allowing multiple tasks to run in parallel from
     * a thread pool is generally <em>not</em> what one wants, because the order
     * of their operation is not defined.  For example, if these tasks are used
     * to modify any state in common (such as writing a file due to a button click),
     * there are no guarantees on the order of the modifications.
     * Without careful work it is possible in rare cases for the newer version
     * of the data to be over-written by an older one, leading to obscure data
     * loss and stability issues.  Such changes are best
     * executed in serial; to guarantee such work is serialized regardless of
     * platform version you can use this function with {@link #SERIAL_EXECUTOR}.
     *
     * <p>This method must be invoked on the UI thread.
     *
     * @param exec The executor to use.  {@link #THREAD_POOL_EXECUTOR} is available as a
     *              convenient process-wide thread pool for tasks that are loosely coupled.
     *
     * @return This instance of AsyncTask.
     *
     * @throws IllegalStateException If {@link #getStatus()} returns either
     *         {@link AsyncTask.Status#RUNNING} or {@link AsyncTask.Status#FINISHED}.
     */
    @MainThread
    public final AsyncTask<Result> executeOnExecutor(Executor exec) {
        executionPreamble();
        exec.execute(mFuture);
        return this;
    }

    @MainThread
    public final AsyncTask<Result> executeOnExecutor(LocationAwareExecutor exec) {
        return executeOnExecutor(exec, null);
    }

    /**
     * Do not call this method directly unless forwarding a location object. Use {@link
     * #executeOnExecutor(LocationAwareExecutor)} instead.
     *
     * <p>Overload of {@link #executeOnExecutor(LocationAwareExecutor)} for the Java location
     * rewriter.
     */
    @MainThread
    public final AsyncTask<Result> executeOnExecutor(
            LocationAwareExecutor exec, @Nullable Location location) {
        executionPreamble();
        exec.execute(mFuture, location);
        return this;
    }

    /**
     * Executes an AsyncTask on the given TaskRunner.
     *
     * @param taskRunner taskRunner to run this AsyncTask on.
     * @return This instance of AsyncTask.
     */
    @MainThread
    public final AsyncTask<Result> executeOnTaskRunner(TaskRunner taskRunner) {
        return executeOnTaskRunner(taskRunner, null);
    }

    /**
     * Do not call this method directly unless forwarding a location object. Use {@link
     * #executeOnTaskRunner(TaskRunner)} instead.
     *
     * <p>Overload of {@link #executeOnTaskRunner(TaskRunner)} for the Java location rewriter.
     */
    @MainThread
    public final AsyncTask<Result> executeOnTaskRunner(
            TaskRunner taskRunner, @Nullable Location location) {
        return executeOnExecutor(taskRunner, location);
    }

    /**
     * Executes an AsyncTask with the given task traits. Provides no guarantees about sequencing or
     * which thread it runs on.
     *
     * @param taskTraits traits which describe this AsyncTask.
     * @return This instance of AsyncTask.
     */
    @MainThread
    public final AsyncTask<Result> executeWithTaskTraits(@TaskTraits int taskTraits) {
        return executeWithTaskTraits(taskTraits, null);
    }

    /**
     * Do not call this method directly unless forwarding a location object. Use {@link
     * #executeWithTaskTraits(int)} instead.
     *
     * <p>Overload of {@link #executeWithTaskTraits(int)} for the Java location rewriter.
     */
    @MainThread
    public final AsyncTask<Result> executeWithTaskTraits(
            @TaskTraits int taskTraits, @Nullable Location location) {
        executionPreamble();
        PostTask.postTask(taskTraits, mFuture, location);
        return this;
    }

    @SuppressWarnings("NullAway") // onPostExecute is non-null when <Result> is non-null.
    private void finish(@Nullable Result result) {
        if (isCancelled()) {
            onCancelled(result);
        } else {
            onPostExecute(result);
        }
        mStatus = Status.FINISHED;
        if (sActiveTasksForTesting != null) {
            synchronized (sActiveTasksForTesting) {
                if (!mIsRunningForTesting) {
                    sActiveTasksForTesting.remove(this);
                }
            }
        }
    }

    class NamedFutureTask extends FutureTask<Result> {
        NamedFutureTask(Callable<Result> c) {
            super(c);
        }

        Class getBlamedClass() {
            return AsyncTask.this.getClass();
        }

        @Override
        @SuppressWarnings("NoDynamicStringsInTraceEventCheck")
        public void run() {
            if (sActiveTasksForTesting != null) {
                synchronized (sActiveTasksForTesting) {
                    mIsRunningForTesting = true;
                }
            }
            try (TraceEvent e =
                    TraceEvent.scoped("AsyncTask.run: " + mFuture.getBlamedClass().getName())) {
                super.run();
            } finally {
                // Clear the interrupt on this background thread, if there is one, as it likely
                // came from cancelling the FutureTask. It is possible this was already cleared
                // in run() if something was listening for an interrupt; however, if it wasn't
                // then the interrupt may still be around. By clearing it here the thread is in
                // a clean state for the next task. See: crbug/1473731.

                // This is safe and prevents future leaks because the state of the FutureTask
                // should now be >= COMPLETING. Any future calls to cancel() will not trigger
                // an interrupt.
                Thread.interrupted();
                if (sActiveTasksForTesting != null) {
                    synchronized (sActiveTasksForTesting) {
                        mIsRunningForTesting = false;
                        if (mStatus == Status.FINISHED
                                || mIterationIdForTesting != PostTask.sTestIterationForTesting) {
                            sActiveTasksForTesting.remove(AsyncTask.this);
                        }
                        sActiveTasksForTesting.notifyAll();
                    }
                }
            }
        }

        @Override
        protected void done() {
            try {
                postResultIfNotInvoked(get());
            } catch (InterruptedException e) {
                Log.w(TAG, e.toString());
            } catch (ExecutionException e) {
                throw new RuntimeException(
                        "An error occurred while executing doInBackground()", e.getCause());
            } catch (CancellationException e) {
                postResultIfNotInvoked(null);
            }
        }
    }

    public static void cancelAllTasksForTesting() {
        cancelAllTasksForTesting(/* timeoutMs= */ 5000); // IN-TEST
    }

    static boolean cancelAllTasksForTesting(long timeoutMs) {
        if (sActiveTasksForTesting == null) return true;
        long deadlineNanos = System.nanoTime() + TimeUnit.MILLISECONDS.toNanos(timeoutMs);
        while (true) {
            AsyncTask<?>[] tasks;
            synchronized (sActiveTasksForTesting) {
                if (sActiveTasksForTesting.isEmpty()) {
                    return true;
                }
                tasks = sActiveTasksForTesting.toArray(new AsyncTask<?>[0]);
            }
            for (AsyncTask<?> task : tasks) {
                task.cancel(/* mayInterruptIfRunning= */ true);
            }
            synchronized (sActiveTasksForTesting) {
                int runningCount = 0;
                for (AsyncTask<?> task : tasks) {
                    if (!task.mIsRunningForTesting) {
                        sActiveTasksForTesting.remove(task);
                    } else if (sActiveTasksForTesting.contains(task)) {
                        runningCount++;
                    }
                }
                if (sActiveTasksForTesting.isEmpty()) {
                    return true;
                }
                if (sActiveTasksForTesting.size() > runningCount) {
                    continue;
                }
                long remainingNanos = deadlineNanos - System.nanoTime();
                if (remainingNanos <= 0) {
                    for (AsyncTask<?> task : sActiveTasksForTesting) {
                        Log.w(
                                TAG,
                                "Timed out waiting for cancelled AsyncTask to finish: %s",
                                task.getClass().getName());
                    }
                    sActiveTasksForTesting.clear();
                    return false;
                }
                try {
                    TimeUnit.NANOSECONDS.timedWait(sActiveTasksForTesting, remainingNanos);
                } catch (InterruptedException e) {
                    Thread.currentThread().interrupt();
                    sActiveTasksForTesting.clear();
                    return false;
                }
            }
        }
    }
}
