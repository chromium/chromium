// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertThrows;

import android.content.Context;
import android.view.LayoutInflater;
import android.view.View;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.RuntimeEnvironment;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.build.annotations.NullMarked;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.atomic.AtomicInteger;

/** Tests logic in the AsyncViewBatch class. */
@RunWith(BaseRobolectricTestRunner.class)
@NullMarked
public class AsyncViewBatchTest {
    private Context mContext;
    private final AtomicInteger mBuiltCount = new AtomicInteger();

    @Before
    public void setUp() {
        mContext = RuntimeEnvironment.getApplication();
    }

    private AsyncViewBatch<Integer> createBatch(int count) {
        return AsyncViewBatch.of(mContext, count, _ -> mBuiltCount.getAndIncrement());
    }

    @Test
    public void testOfLayoutBuildsViewsWithoutParent() {
        AsyncViewBatch<View> batch = AsyncViewBatch.ofLayout(mContext, R.layout.inflated_view, 2);
        batch.inflate();
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        View first = batch.take();
        View second = batch.take();

        assertNotSame(first, second);
        assertNull(first.getParent());
    }

    @Test
    public void testTakeBeforeBackgroundTaskRunsBuildsNowAndStopsBatch() {
        AsyncViewBatch<Integer> batch = createBatch(3);
        batch.inflate();

        // Nothing has run in the background yet, so this is a miss built on the UI thread.
        assertEquals(0, (int) batch.take());
        assertEquals(0, batch.getHitCount());
        assertEquals(1, batch.getMissCount());

        // The miss set the stop flag, so the producer's first run builds nothing.
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertEquals(1, mBuiltCount.get());
    }

    @Test
    public void testTakeUsesReadyItemsInOrderThenBuildsTheRest() {
        AsyncViewBatch<Integer> batch = createBatch(2);
        batch.inflate();
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertEquals(2, mBuiltCount.get());

        assertEquals(0, (int) batch.take());
        assertEquals(1, (int) batch.take());
        assertEquals(2, (int) batch.take()); // Miss: built on the UI thread.

        assertEquals(2, batch.getHitCount());
        assertEquals(1, batch.getMissCount());
    }

    @Test
    public void testInflateTwiceBuildsOnce() {
        AsyncViewBatch<Integer> batch = createBatch(2);
        batch.inflate();
        batch.inflate();
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        assertEquals(2, mBuiltCount.get());
    }

    @Test
    public void testNonPositiveCountAsserts() {
        assertThrows(AssertionError.class, () -> createBatch(0));
        assertThrows(AssertionError.class, () -> createBatch(-1));
    }

    @Test
    public void testEachThreadUsesItsOwnInflater() {
        List<LayoutInflater> inflaters = Collections.synchronizedList(new ArrayList<>());
        AsyncViewBatch<Integer> batch =
                AsyncViewBatch.of(
                        mContext,
                        1,
                        inflater -> {
                            inflaters.add(inflater);
                            return 0;
                        });
        batch.inflate();
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        batch.take(); // Built in the background.
        batch.take(); // Built on the UI thread.
        batch.take(); // Built on the UI thread, reusing its inflater.

        assertEquals(3, inflaters.size());
        assertNotSame(inflaters.get(0), inflaters.get(1));
        assertSame(inflaters.get(1), inflaters.get(2));
    }

    @Test
    public void testTakeWithoutInflateBuildsOnUiThread() {
        AsyncViewBatch<Integer> batch = createBatch(3);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertEquals(0, mBuiltCount.get());

        assertEquals(0, (int) batch.take());
        assertEquals(1, batch.getMissCount());
    }

    @Test
    public void testDestroyCanRepeatAndTakeAfterItAsserts() {
        AsyncViewBatch<Integer> batch = createBatch(3);
        batch.inflate();
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        batch.destroy();
        batch.destroy();

        assertThrows(AssertionError.class, batch::take);
    }

    @Test
    public void testDestroyBeforeBackgroundTaskRunsBuildsNothing() {
        AsyncViewBatch<Integer> batch = createBatch(3);
        batch.inflate();

        batch.destroy();
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        assertEquals(0, mBuiltCount.get());
    }

    @Test
    public void testInflateAfterDestroyBuildsNothing() {
        AsyncViewBatch<Integer> batch = createBatch(3);
        batch.destroy();
        batch.inflate();
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        assertEquals(0, mBuiltCount.get());
    }

    @Test
    public void testBatchesInterleaveOneItemPerTask() {
        List<String> order = Collections.synchronizedList(new ArrayList<>());
        AsyncViewBatch<Boolean> first = AsyncViewBatch.of(mContext, 2, _ -> order.add("first"));
        AsyncViewBatch<Boolean> second = AsyncViewBatch.of(mContext, 1, _ -> order.add("second"));
        first.inflate();
        second.inflate();
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        // The second item of the first batch waited behind the second batch.
        assertEquals(List.of("first", "second", "first"), order);
    }

    @Test
    public void testMissStopsBatchBetweenTasks() {
        AsyncViewBatch<Integer> batch = createBatch(3);
        batch.inflate();
        RobolectricUtil.runOneBackgroundTask();
        assertEquals(1, mBuiltCount.get());

        assertEquals(0, (int) batch.take());
        assertEquals(1, (int) batch.take()); // Miss: built on the UI thread, and the batch stops.
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        // The producer built nothing further.
        assertEquals(2, mBuiltCount.get());
    }
}
