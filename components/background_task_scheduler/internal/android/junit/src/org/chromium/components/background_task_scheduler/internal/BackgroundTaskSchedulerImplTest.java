// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.background_task_scheduler.internal;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doNothing;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.ContextUtils;
import org.chromium.base.task.Location;
import org.chromium.base.task.SequencedTaskRunner;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.background_task_scheduler.BackgroundTask;
import org.chromium.components.background_task_scheduler.BackgroundTaskFactory;
import org.chromium.components.background_task_scheduler.BackgroundTaskScheduler;
import org.chromium.components.background_task_scheduler.BackgroundTaskSchedulerFeatureMap;
import org.chromium.components.background_task_scheduler.TaskIds;
import org.chromium.components.background_task_scheduler.TaskInfo;

import java.util.ArrayDeque;
import java.util.concurrent.TimeUnit;

/** Unit tests for {@link BackgroundTaskScheduler}. */
@RunWith(BaseRobolectricTestRunner.class)
public class BackgroundTaskSchedulerImplTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private BackgroundTaskSchedulerDelegate mDelegate;
    @Mock private BackgroundTaskSchedulerUma mBackgroundTaskSchedulerUma;

    private TaskInfo mTask;
    private boolean mAppVisible;

    @Before
    public void setUp() {
        mAppVisible = false;
        BackgroundTaskSchedulerFactoryInternal.setSchedulerForTesting(
                new BackgroundTaskSchedulerImpl(mDelegate));
        BackgroundTaskSchedulerUma.setInstanceForTesting(mBackgroundTaskSchedulerUma);

        TaskInfo.TimingInfo timingInfo =
                TaskInfo.OneOffInfo.create().setWindowEndTimeMs(TimeUnit.DAYS.toMillis(1)).build();
        mTask = TaskInfo.createTask(TaskIds.TEST, timingInfo).build();

        BackgroundTaskSchedulerFactoryInternal.setBackgroundTaskFactory(
                new TestBackgroundTaskFactory());
    }

    private BackgroundTaskSchedulerImpl createScheduler(FakeSequencedTaskRunner fakeRunner) {
        return new BackgroundTaskSchedulerImpl(mDelegate, fakeRunner, () -> mAppVisible);
    }

    @Test
    @Feature({"BackgroundTaskScheduler"})
    public void testScheduleTaskSuccessful() {
        doReturn(true).when(mDelegate).schedule(eq(RuntimeEnvironment.getApplication()), eq(mTask));
        BackgroundTaskSchedulerFactoryInternal.getScheduler()
                .schedule(RuntimeEnvironment.getApplication(), mTask);
        verify(mDelegate, times(1)).schedule(eq(RuntimeEnvironment.getApplication()), eq(mTask));
        verify(mBackgroundTaskSchedulerUma, times(1))
                .reportTaskScheduled(eq(TaskIds.TEST), eq(true));
    }

    @Test
    @Feature({"BackgroundTaskScheduler"})
    public void testScheduleTaskFailed() {
        doReturn(false)
                .when(mDelegate)
                .schedule(eq(RuntimeEnvironment.getApplication()), eq(mTask));
        BackgroundTaskSchedulerFactoryInternal.getScheduler()
                .schedule(RuntimeEnvironment.getApplication(), mTask);
        verify(mDelegate, times(1)).schedule(eq(RuntimeEnvironment.getApplication()), eq(mTask));
    }

    @Test
    @Feature({"BackgroundTaskScheduler"})
    public void testCancel() {
        doNothing()
                .when(mDelegate)
                .cancel(eq(RuntimeEnvironment.getApplication()), eq(TaskIds.TEST));
        BackgroundTaskSchedulerFactoryInternal.getScheduler()
                .cancel(RuntimeEnvironment.getApplication(), TaskIds.TEST);
        verify(mDelegate, times(1))
                .cancel(eq(RuntimeEnvironment.getApplication()), eq(TaskIds.TEST));
    }

    // Verifies that passing null to `setSchedulerForTesting` clears the test override
    // so `getScheduler` recreates the default `BackgroundTaskSchedulerImpl`.
    @Test
    @Feature({"BackgroundTaskScheduler"})
    public void testSetSchedulerForTestingNullRestoresDefaultScheduler() {
        BackgroundTaskScheduler customScheduler = mock(BackgroundTaskScheduler.class);
        BackgroundTaskSchedulerFactoryInternal.setSchedulerForTesting(customScheduler);

        BackgroundTaskSchedulerFactoryInternal.setSchedulerForTesting(null);
        BackgroundTaskScheduler restoredScheduler =
                BackgroundTaskSchedulerFactoryInternal.getScheduler();

        assertNotSame(customScheduler, restoredScheduler);
        assertTrue(restoredScheduler instanceof BackgroundTaskSchedulerImpl);
    }

    private static class FakeSequencedTaskRunner implements SequencedTaskRunner {
        private final ArrayDeque<Runnable> mTasks = new ArrayDeque<>();

        @Override
        public void execute(Runnable r, @Nullable Location location) {
            mTasks.addLast(r);
        }

        @Override
        public void postDelayedTask(Runnable task, long delay, @Nullable Location location) {
            mTasks.addLast(task);
        }

        int pendingCount() {
            return mTasks.size();
        }

        void runAll() {
            while (!mTasks.isEmpty()) {
                mTasks.removeFirst().run();
            }
        }
    }

    private static TaskInfo createTaskInfo(int taskId) {
        return TaskInfo.createTask(
                        taskId,
                        TaskInfo.OneOffInfo.create()
                                .setWindowEndTimeMs(TimeUnit.DAYS.toMillis(1))
                                .build())
                .build();
    }

    @Test
    @Feature({"BackgroundTaskScheduler"})
    @EnableFeatures(BackgroundTaskSchedulerFeatureMap.BACKGROUND_TASK_SCHEDULER_ASYNC_IPC)
    public void testAsyncCancelThenScheduleRunsInOrderAndReportsUma() {
        mAppVisible = true;
        FakeSequencedTaskRunner fakeRunner = new FakeSequencedTaskRunner();
        BackgroundTaskSchedulerImpl scheduler = createScheduler(fakeRunner);
        TaskInfo task = createTaskInfo(TaskIds.DOWNLOAD_SERVICE_JOB_ID);
        doNothing()
                .when(mDelegate)
                .cancel(
                        eq(ContextUtils.getApplicationContext()),
                        eq(TaskIds.DOWNLOAD_SERVICE_JOB_ID));
        doReturn(true).when(mDelegate).schedule(eq(ContextUtils.getApplicationContext()), eq(task));

        scheduler.cancel(ContextUtils.getApplicationContext(), TaskIds.DOWNLOAD_SERVICE_JOB_ID);
        boolean scheduled = scheduler.schedule(ContextUtils.getApplicationContext(), task);
        assertTrue(scheduled);
        assertEquals(2, fakeRunner.pendingCount());
        verify(mDelegate, never()).schedule(any(), any());
        fakeRunner.runAll();
        ShadowLooper.runUiThreadTasks();

        InOrder order = inOrder(mDelegate);
        order.verify(mDelegate)
                .cancel(
                        eq(ContextUtils.getApplicationContext()),
                        eq(TaskIds.DOWNLOAD_SERVICE_JOB_ID));
        order.verify(mDelegate).schedule(eq(ContextUtils.getApplicationContext()), eq(task));
        verify(mBackgroundTaskSchedulerUma, times(1))
                .reportTaskCanceled(eq(TaskIds.DOWNLOAD_SERVICE_JOB_ID));
        verify(mBackgroundTaskSchedulerUma, times(1))
                .reportTaskScheduled(eq(TaskIds.DOWNLOAD_SERVICE_JOB_ID), eq(true));
    }

    @Test
    @Feature({"BackgroundTaskScheduler"})
    @EnableFeatures(BackgroundTaskSchedulerFeatureMap.BACKGROUND_TASK_SCHEDULER_ASYNC_IPC)
    public void testBackgroundTransitionDrainsPendingAsyncBeforeRunningSync() {
        mAppVisible = true;
        FakeSequencedTaskRunner fakeRunner = new FakeSequencedTaskRunner();
        BackgroundTaskSchedulerImpl scheduler = createScheduler(fakeRunner);
        TaskInfo task = createTaskInfo(TaskIds.DOWNLOAD_SERVICE_JOB_ID);
        doReturn(true).when(mDelegate).schedule(eq(ContextUtils.getApplicationContext()), eq(task));
        doNothing()
                .when(mDelegate)
                .cancel(
                        eq(ContextUtils.getApplicationContext()),
                        eq(TaskIds.DOWNLOAD_SERVICE_JOB_ID));

        scheduler.schedule(ContextUtils.getApplicationContext(), task);
        mAppVisible = false;
        scheduler.cancel(ContextUtils.getApplicationContext(), TaskIds.DOWNLOAD_SERVICE_JOB_ID);
        assertEquals(2, fakeRunner.pendingCount());
        fakeRunner.runAll();
        ShadowLooper.runUiThreadTasks();
        scheduler.schedule(ContextUtils.getApplicationContext(), task);

        InOrder order = inOrder(mDelegate);
        order.verify(mDelegate).schedule(eq(ContextUtils.getApplicationContext()), eq(task));
        order.verify(mDelegate)
                .cancel(
                        eq(ContextUtils.getApplicationContext()),
                        eq(TaskIds.DOWNLOAD_SERVICE_JOB_ID));
        order.verify(mDelegate).schedule(eq(ContextUtils.getApplicationContext()), eq(task));
        assertEquals(0, fakeRunner.pendingCount());
    }

    @Test
    @Feature({"BackgroundTaskScheduler"})
    @EnableFeatures(BackgroundTaskSchedulerFeatureMap.BACKGROUND_TASK_SCHEDULER_ASYNC_IPC)
    public void testUnlistedTaskRemainsSynchronousWhenEnabled() {
        mAppVisible = true;
        FakeSequencedTaskRunner fakeRunner = new FakeSequencedTaskRunner();
        BackgroundTaskSchedulerImpl scheduler = createScheduler(fakeRunner);
        doReturn(false)
                .when(mDelegate)
                .schedule(eq(RuntimeEnvironment.getApplication()), eq(mTask));

        boolean scheduled = scheduler.schedule(RuntimeEnvironment.getApplication(), mTask);

        assertFalse(scheduled);
        assertEquals(0, fakeRunner.pendingCount());
        verify(mDelegate, times(1)).schedule(eq(RuntimeEnvironment.getApplication()), eq(mTask));
        verify(mBackgroundTaskSchedulerUma, times(1))
                .reportTaskScheduled(eq(TaskIds.TEST), eq(false));
    }

    @Test
    @Feature({"BackgroundTaskScheduler"})
    @DisableFeatures(BackgroundTaskSchedulerFeatureMap.BACKGROUND_TASK_SCHEDULER_ASYNC_IPC)
    public void testScheduleRemainsSynchronousWhenFeatureDisabled() {
        mAppVisible = true;
        FakeSequencedTaskRunner fakeRunner = new FakeSequencedTaskRunner();
        BackgroundTaskSchedulerImpl scheduler = createScheduler(fakeRunner);
        TaskInfo task = createTaskInfo(TaskIds.DOWNLOAD_SERVICE_JOB_ID);
        doReturn(true).when(mDelegate).schedule(eq(RuntimeEnvironment.getApplication()), eq(task));

        boolean scheduled = scheduler.schedule(RuntimeEnvironment.getApplication(), task);

        assertTrue(scheduled);
        assertEquals(0, fakeRunner.pendingCount());
        verify(mDelegate, times(1)).schedule(eq(RuntimeEnvironment.getApplication()), eq(task));
        verify(mBackgroundTaskSchedulerUma, times(1))
                .reportTaskScheduled(eq(TaskIds.DOWNLOAD_SERVICE_JOB_ID), eq(true));
    }

    @Test
    @Feature({"BackgroundTaskScheduler"})
    public void testFactoryHasVisibleActivitiesDelegatesToRegisteredFactory() {
        BackgroundTaskFactory visibleFactory =
                new BackgroundTaskFactory() {
                    @Override
                    public BackgroundTask getBackgroundTaskFromTaskId(int taskId) {
                        return new TestBackgroundTask();
                    }

                    @Override
                    public boolean hasVisibleActivities() {
                        return true;
                    }
                };

        assertFalse(BackgroundTaskSchedulerFactoryInternal.hasVisibleActivities());
        BackgroundTaskSchedulerFactoryInternal.setBackgroundTaskFactory(visibleFactory);

        assertTrue(BackgroundTaskSchedulerFactoryInternal.hasVisibleActivities());
    }
}
