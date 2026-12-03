// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base.task;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;

/**
 * Coalesces bursts of requests into a single delayed run of a task.
 *
 * <p>Unlike a classic debounce, the timer is not reset by later requests: the first {@link
 * #trigger()} while no delayed run is pending starts it, so a steady stream of requests cannot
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
    /** A posted run that {@link #cancel()} can detach, so the task queue stops retaining it. */
    private static final class PostedRun implements Runnable {
        // Volatile because cancel() may detach from a different thread than the one that runs
        // this, and the runner must then see null so that it neither runs nor retains the owner.
        private volatile @Nullable DebouncedTask mOwner;

        PostedRun(DebouncedTask owner) {
            mOwner = owner;
        }

        void detach() {
            mOwner = null;
        }

        @Override
        public void run() {
            DebouncedTask owner = mOwner;
            mOwner = null;
            if (owner != null) owner.onPostedRun(this);
        }
    }

    private final SequencedTaskRunner mTaskRunner;
    private final long mDelayMs;
    private final Runnable mTask;
    private final AtomicBoolean mRunRequested = new AtomicBoolean();
    // The posted, not-yet-run delayed and immediate runs. Atomic because requests and cancel() may
    // come from any thread, while runs clear them on the task's sequence.
    private final AtomicReference<@Nullable PostedRun> mDelayedRun = new AtomicReference<>();
    private final AtomicReference<@Nullable PostedRun> mImmediateRun = new AtomicReference<>();

    /**
     * @param taskTraits The traits to pass to {@link PostTask} for the sequence that runs {@code
     *     task}.
     * @param delayMs How long after {@link #trigger()} the task runs.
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
     * use {@link #triggerWithImmediateDispatch()} for requests that cannot wait for native.
     */
    public void trigger() {
        mRunRequested.set(true);
        // An already-posted run will pick up this request.
        if (mDelayedRun.get() != null) return;
        PostedRun run = new PostedRun(this);
        if (!mDelayedRun.compareAndSet(null, run)) return;
        mTaskRunner.postDelayedTask(run, mDelayMs);
    }

    /**
     * Like {@link #trigger()}, but runs as soon as possible rather than after the delay. A pending
     * delayed run then has nothing to do, so a {@link #trigger()} call before it fires may run
     * sooner than the delay.
     */
    public void triggerWithImmediateDispatch() {
        mRunRequested.set(true);
        if (mImmediateRun.get() != null) return;
        PostedRun run = new PostedRun(this);
        if (!mImmediateRun.compareAndSet(null, run)) return;
        mTaskRunner.execute(run);
    }

    /**
     * Cancels requested runs that have not started. Posted tasks no longer reference this object,
     * so it can be garbage collected even if they are still queued. Later requests work as usual.
     */
    public void cancel() {
        detach(mDelayedRun);
        detach(mImmediateRun);
        // Cleared last so that a concurrent request either posts a new run or is cancelled.
        mRunRequested.set(false);
    }

    private void onPostedRun(PostedRun run) {
        // Cleared before running so that requests made by the task post a new run.
        if (!mDelayedRun.compareAndSet(run, null)) mImmediateRun.compareAndSet(run, null);
        if (mRunRequested.getAndSet(false)) mTask.run();
    }

    private static void detach(AtomicReference<@Nullable PostedRun> ref) {
        PostedRun run = ref.getAndSet(null);
        if (run != null) run.detach();
    }
}
