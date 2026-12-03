// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base.task;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.GarbageCollectionTestUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;

import java.lang.ref.WeakReference;
import java.util.concurrent.TimeUnit;

/** Unit tests for {@link DebouncedTask}. */
@RunWith(BaseRobolectricTestRunner.class)
public class DebouncedTaskTest {
    private static final long DELAY_MS = 1000;

    private DebouncedTask mTask;
    private int mRunCount;
    private boolean mTriggerDuringRun;

    @Before
    public void setUp() {
        mTask = new DebouncedTask(TaskTraits.USER_VISIBLE, DELAY_MS, this::onRun);
    }

    private void onRun() {
        mRunCount++;
        if (mTriggerDuringRun) {
            mTriggerDuringRun = false;
            mTask.trigger();
        }
    }

    @Test
    public void testTriggerIsDelayedAndCoalesced() {
        mTask.trigger();
        mTask.trigger();
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(0, mRunCount);

        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertEquals(1, mRunCount);

        // Nothing runs without a new request.
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertEquals(1, mRunCount);
    }

    @Test
    public void testLaterTriggerDoesNotResetTimer() {
        mTask.trigger();
        advanceTime(DELAY_MS / 2);
        assertEquals(0, mRunCount);

        mTask.trigger();
        advanceTime(DELAY_MS / 2);
        assertEquals(1, mRunCount);
    }

    @Test
    public void testTriggerAfterRun() {
        mTask.trigger();
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        mTask.trigger();
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertEquals(2, mRunCount);
    }

    @Test
    public void testTriggerDuringRun() {
        mTriggerDuringRun = true;
        mTask.trigger();
        advanceTime(DELAY_MS);
        assertEquals(1, mRunCount);

        // The request made by the task is delayed too.
        advanceTime(DELAY_MS);
        assertEquals(2, mRunCount);
    }

    @Test
    public void testTriggerWithImmediateDispatchSkipsPendingDelayedRun() {
        mTask.trigger();
        mTask.triggerWithImmediateDispatch();
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(1, mRunCount);

        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertEquals(1, mRunCount);
    }

    @Test
    public void testTriggerAfterImmediateDispatchJoinsPendingTimer() {
        mTask.trigger();
        advanceTime(DELAY_MS / 2);
        mTask.triggerWithImmediateDispatch();
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(1, mRunCount);

        // Joins the timer started by the first trigger().
        mTask.trigger();
        advanceTime(DELAY_MS / 2);
        assertEquals(2, mRunCount);
    }

    @Test
    public void testCancel() {
        mTask.trigger();
        mTask.triggerWithImmediateDispatch();
        mTask.cancel();
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertEquals(0, mRunCount);

        mTask.trigger();
        mTask.triggerWithImmediateDispatch();
        advanceTime(DELAY_MS / 2);
        assertEquals(1, mRunCount);

        mTask.trigger();
        mTask.cancel();
        // A new request starts a new timer rather than joining the cancelled one.
        mTask.trigger();
        advanceTime(DELAY_MS / 2);
        assertEquals(1, mRunCount);
        advanceTime(DELAY_MS / 2);
        assertEquals(2, mRunCount);
    }

    @Test
    public void testCancelReleasesTask() {
        DebouncedTask task = new DebouncedTask(TaskTraits.USER_VISIBLE, DELAY_MS, () -> {});
        task.trigger();
        task.triggerWithImmediateDispatch();
        task.cancel();
        WeakReference<DebouncedTask> taskRef = new WeakReference<>(task);
        task = null;
        // Both runs are still queued.
        assertTrue(GarbageCollectionTestUtils.canBeGarbageCollected(taskRef));
    }

    @Test
    public void testTriggerWithImmediateDispatchCoalesced() {
        mTask.triggerWithImmediateDispatch();
        mTask.triggerWithImmediateDispatch();
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(1, mRunCount);
    }

    private static void advanceTime(long ms) {
        ShadowLooper.idleMainLooper(ms, TimeUnit.MILLISECONDS);
        RobolectricUtil.runAllBackgroundAndUi();
    }
}
