// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base.task;

import org.chromium.build.annotations.NullMarked;

import java.util.concurrent.atomic.AtomicBoolean;

/**
 * Coalesces bursts of requests into a single delayed run of a task.
 *
 * <p>Unlike a classic debounce, the timer is not reset by later requests: the first {@link
 * #schedule()} while no delayed run is pending starts it, so a steady stream of requests cannot
 * starve the task. This is the same policy that base::ImportantFileWriter uses for its commit
 * interval. A typical use is persisting state that changes often.
 *
 * <p>The task runs on a sequence created from the given {@link TaskTraits}, so runs never overlap.
 * To read state from the task, publish it in a thread-safe way (e.g. via an {@code
 * AtomicReference}).
 *
 * <p>Threading: All public methods may be called from any thread.
 */
@NullMarked
public final class DebouncedTask {
    private final SequencedTaskRunner mTaskRunner;
    private final long mDelayMs;
    private final Runnable mTask;
    private final AtomicBoolean mRunRequested = new AtomicBoolean();
    private final AtomicBoolean mDelayedRunPosted = new AtomicBoolean();
    private final AtomicBoolean mImmediateRunPosted = new AtomicBoolean();

    /**
     * @param taskTraits The traits to pass to {@link PostTask} for the sequence that runs {@code
     *     task}.
     * @param delayMs How long {@link #schedule()} waits before running.
     * @param task The task to run.
     */
    public DebouncedTask(@TaskTraits int taskTraits, long delayMs, Runnable task) {
        mTaskRunner = PostTask.createSequencedTaskRunner(taskTraits);
        mDelayMs = delayMs;
        mTask = task;
    }

    /**
     * Requests a run within the delay, unless a run is already pending.
     *
     * <p>Before native is loaded, delayed tasks run only for UI thread traits. For other traits,
     * use {@link #scheduleNow()} for requests that cannot wait for native.
     */
    public void schedule() {
        mRunRequested.set(true);
        // An already-posted run will pick up this request.
        if (!mDelayedRunPosted.compareAndSet(false, true)) return;
        mTaskRunner.postDelayedTask(
                () -> {
                    // Cleared before running so that schedule() calls made by the task post a new
                    // run.
                    mDelayedRunPosted.set(false);
                    runIfRequested();
                },
                mDelayMs);
    }

    /**
     * Requests a run as soon as possible. A pending delayed run then has nothing to do, so a {@link
     * #schedule()} call before it fires may run sooner than the delay.
     */
    public void scheduleNow() {
        mRunRequested.set(true);
        if (!mImmediateRunPosted.compareAndSet(false, true)) return;
        mTaskRunner.execute(
                () -> {
                    mImmediateRunPosted.set(false);
                    runIfRequested();
                });
    }

    private void runIfRequested() {
        if (mRunRequested.getAndSet(false)) mTask.run();
    }
}
