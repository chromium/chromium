// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base.task;

import static org.junit.Assert.assertEquals;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;

import java.util.concurrent.TimeUnit;

/** Unit tests for {@link DebouncedTask}. */
@RunWith(BaseRobolectricTestRunner.class)
public class DebouncedTaskTest {
    private static final long DELAY_MS = 1000;

    private DebouncedTask mTask;
    private int mRunCount;
    private boolean mScheduleDuringRun;

    @Before
    public void setUp() {
        mTask = new DebouncedTask(TaskTraits.USER_VISIBLE, DELAY_MS, this::onRun);
    }

    private void onRun() {
        mRunCount++;
        if (mScheduleDuringRun) {
            mScheduleDuringRun = false;
            mTask.schedule();
        }
    }

    @Test
    public void testScheduleIsDelayedAndCoalesced() {
        mTask.schedule();
        mTask.schedule();
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(0, mRunCount);

        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertEquals(1, mRunCount);

        // Nothing runs without a new request.
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertEquals(1, mRunCount);
    }

    @Test
    public void testLaterScheduleDoesNotResetTimer() {
        mTask.schedule();
        advanceTime(DELAY_MS / 2);
        assertEquals(0, mRunCount);

        mTask.schedule();
        advanceTime(DELAY_MS / 2);
        assertEquals(1, mRunCount);
    }

    @Test
    public void testScheduleAfterRun() {
        mTask.schedule();
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        mTask.schedule();
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertEquals(2, mRunCount);
    }

    @Test
    public void testScheduleDuringRun() {
        mScheduleDuringRun = true;
        mTask.schedule();
        advanceTime(DELAY_MS);
        assertEquals(1, mRunCount);

        // The request made by the task is delayed too.
        advanceTime(DELAY_MS);
        assertEquals(2, mRunCount);
    }

    @Test
    public void testScheduleNowSkipsPendingDelayedRun() {
        mTask.schedule();
        mTask.scheduleNow();
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(1, mRunCount);

        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertEquals(1, mRunCount);
    }

    @Test
    public void testScheduleAfterScheduleNowJoinsPendingTimer() {
        mTask.schedule();
        advanceTime(DELAY_MS / 2);
        mTask.scheduleNow();
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(1, mRunCount);

        // Joins the timer started by the first schedule().
        mTask.schedule();
        advanceTime(DELAY_MS / 2);
        assertEquals(2, mRunCount);
    }

    @Test
    public void testScheduleNowCoalesced() {
        mTask.scheduleNow();
        mTask.scheduleNow();
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(1, mRunCount);
    }

    private static void advanceTime(long ms) {
        ShadowLooper.idleMainLooper(ms, TimeUnit.MILLISECONDS);
        RobolectricUtil.runAllBackgroundAndUi();
    }
}
