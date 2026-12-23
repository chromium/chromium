// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.when;

import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.Intent;
import android.os.Build;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowNotificationManager;
import org.robolectric.shadows.ShadowSystemClock;

import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.actor.ActorMetrics.ActorFetchConversationIdStatus;
import org.chromium.chrome.browser.actor.ActorMetrics.ActorNotificationPermissionGrantSource;
import org.chromium.chrome.browser.actor.ActorMetrics.ActorNotificationPermissionState;
import org.chromium.chrome.browser.actor.foreground_service.ActorForegroundServiceController;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicIntentConstants;
import org.chromium.chrome.browser.notifications.NotificationConstants;
import org.chromium.chrome.browser.notifications.channels.ChromeChannelDefinitions;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.components.browser_ui.notifications.BaseNotificationManagerProxyFactory;
import org.chromium.components.browser_ui.notifications.NotificationManagerProxy;
import org.chromium.components.browser_ui.notifications.NotificationProxyUtils;

import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;

/** Unit tests for {@link ActorMetrics}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(shadows = {ShadowSystemClock.class})
public class ActorMetricsTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    private static final int TAB_ID = 77;

    @Mock private Tab mTab;
    @Mock private Profile mProfile;
    @Mock private Profile mOriginalProfile;
    @Mock private ActorKeyedService mActorService;
    @Mock private NotificationManagerProxy mNotificationManagerProxy;
    @Mock private ActorForegroundServiceController mServiceController;

    private ActorMetrics mActorMetrics;

    @Before
    public void setUp() {
        when(mTab.getId()).thenReturn(TAB_ID);
        when(mTab.getProfile()).thenReturn(mProfile);
        when(mProfile.getOriginalProfile()).thenReturn(mOriginalProfile);
        ActorKeyedServiceFactory.setForTesting(mActorService);
        BaseNotificationManagerProxyFactory.setInstanceForTesting(mNotificationManagerProxy);
        NotificationProxyUtils.setNotificationEnabledForTest(true);
        ActorForegroundServiceController.setInstanceForTesting(mServiceController);
        ActorMetrics.resetForTesting();
        mActorMetrics = ActorMetrics.getInstance();
    }

    @After
    public void tearDown() {
        ActorMetrics.resetForTesting();
        NotificationProxyUtils.setNotificationEnabledForTest(null);
    }

    @Test
    public void testRecordBackgroundActuationTrigger() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Actor.BackgroundActuation.Trigger",
                                ActorMetrics.ActorBackgroundActuationTrigger.TASK_INIT_BY_CHROME)
                        .expectIntRecord(
                                "Actor.BackgroundActuation.Trigger",
                                ActorMetrics.ActorBackgroundActuationTrigger.TASK_INIT_BY_FCM)
                        .build();

        ActorMetrics.recordBackgroundActuationTrigger(
                ActorMetrics.ActorBackgroundActuationTrigger.TASK_INIT_BY_CHROME);
        ActorMetrics.recordBackgroundActuationTrigger(
                ActorMetrics.ActorBackgroundActuationTrigger.TASK_INIT_BY_FCM);

        watcher.assertExpected();
    }

    @Test
    public void testRecordTabCreatedInBackground() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                ActorMetrics.ACTOR_BACKGROUND_ACTUATION_TAB_CREATED_IN_BACKGROUND,
                                ActorMetrics.ActorBackgroundTabCreationStatus
                                        .TASK_INIT_BY_CHROME_SUCCESS,
                                ActorMetrics.ActorBackgroundTabCreationStatus
                                        .TASK_INIT_BY_CHROME_FAILURE,
                                ActorMetrics.ActorBackgroundTabCreationStatus
                                        .TASK_INIT_BY_FCM_SUCCESS,
                                ActorMetrics.ActorBackgroundTabCreationStatus
                                        .TASK_INIT_BY_FCM_FAILURE)
                        .build();

        ActorMetrics.recordTabCreatedInBackground(
                ActorMetrics.ActorBackgroundTabCreationStatus.TASK_INIT_BY_CHROME_SUCCESS);
        ActorMetrics.recordTabCreatedInBackground(
                ActorMetrics.ActorBackgroundTabCreationStatus.TASK_INIT_BY_CHROME_FAILURE);
        ActorMetrics.recordTabCreatedInBackground(
                ActorMetrics.ActorBackgroundTabCreationStatus.TASK_INIT_BY_FCM_SUCCESS);
        ActorMetrics.recordTabCreatedInBackground(
                ActorMetrics.ActorBackgroundTabCreationStatus.TASK_INIT_BY_FCM_FAILURE);

        watcher.assertExpected();
    }

    @Test
    public void testMaybeRecordBackgroundActuationTrigger_Deduplicates() {
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Actor.BackgroundActuation.Trigger",
                        ActorMetrics.ActorBackgroundActuationTrigger.TASK_INIT_BY_CHROME);

        int taskId = 100;
        ActorMetrics.maybeRecordBackgroundActuationTrigger(
                taskId, ActorMetrics.ActorBackgroundActuationTrigger.TASK_INIT_BY_CHROME);
        // Second call with same taskId should not record again.
        ActorMetrics.maybeRecordBackgroundActuationTrigger(
                taskId, ActorMetrics.ActorBackgroundActuationTrigger.TASK_INIT_BY_CHROME);

        watcher.assertExpected();
    }

    @Test
    public void testMaybeRecordBackgroundActuationTrigger_ResetOnTaskCompleted() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Actor.BackgroundActuation.Trigger",
                                ActorMetrics.ActorBackgroundActuationTrigger.TASK_INIT_BY_CHROME,
                                ActorMetrics.ActorBackgroundActuationTrigger.TASK_INIT_BY_CHROME)
                        .build();

        int taskId = 100;
        ActorMetrics.maybeRecordBackgroundActuationTrigger(
                taskId, ActorMetrics.ActorBackgroundActuationTrigger.TASK_INIT_BY_CHROME);

        // Mark task completed so the recorded task ID is cleared.
        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.FINISHED);

        ActorMetrics.maybeRecordBackgroundActuationTrigger(
                taskId, ActorMetrics.ActorBackgroundActuationTrigger.TASK_INIT_BY_CHROME);

        watcher.assertExpected();
    }

    @Test
    public void testMarkBackgroundActuationTriggerRecorded_PreventsRecording() {
        int taskId = 100;
        ActorMetrics.markBackgroundActuationTriggerRecorded(taskId);

        var noRecordWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Actor.BackgroundActuation.Trigger")
                        .build();
        ActorMetrics.maybeRecordBackgroundActuationTrigger(
                taskId, ActorMetrics.ActorBackgroundActuationTrigger.TASK_INIT_BY_CHROME);
        noRecordWatcher.assertExpected();

        // After task finishes, the taskId is cleared and can record again if reused.
        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.FINISHED);
        var recordWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Actor.BackgroundActuation.Trigger",
                        ActorMetrics.ActorBackgroundActuationTrigger.TASK_INIT_BY_CHROME);
        ActorMetrics.maybeRecordBackgroundActuationTrigger(
                taskId, ActorMetrics.ActorBackgroundActuationTrigger.TASK_INIT_BY_CHROME);
        recordWatcher.assertExpected();
    }

    @Test
    public void testMaybeRecordMetricsFromIntent_PrioritizeService() {
        int taskId = 123;
        int intentState = ActorTaskState.ACTING;
        int serviceState = ActorTaskState.REFLECTING;

        ActorTask mockTask = mock(ActorTask.class);
        when(mockTask.getState()).thenReturn(serviceState);
        when(mActorService.getTask(taskId)).thenReturn(mockTask);

        Intent intent = new Intent();
        intent.setPackage(ContextUtils.getApplicationContext().getPackageName());
        IntentUtils.addTrustedIntentExtras(intent);
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, taskId);
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_STATE, intentState);
        intent.putExtra(
                NotificationConstants.EXTRA_ACTOR_ROUTING_SOURCE,
                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION);

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Actor.Notification.ClickTaskState", serviceState);

        ActorMetrics.maybeRecordMetricsFromIntent(intent, mProfile);

        watcher.assertExpected();
        // Extras must NOT be stripped, so downstream consumers can still read them.
        assertTrue(intent.hasExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID));
        assertTrue(intent.hasExtra(NotificationConstants.EXTRA_ACTOR_TASK_STATE));

        // Re-invoking with the same intent instance must be deduplicated and not record again.
        var duplicateWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Actor.Notification.ClickTaskState")
                        .build();
        ActorMetrics.maybeRecordMetricsFromIntent(intent, mProfile);
        duplicateWatcher.assertExpected();
    }

    @Test
    public void testMaybeRecordMetricsFromIntent_FallbackToIntent() {
        int taskId = 456;
        int intentState = ActorTaskState.WAITING_ON_USER;

        // Service does not have the task.
        when(mActorService.getTask(taskId)).thenReturn(null);

        Intent intent = new Intent();
        intent.setPackage(ContextUtils.getApplicationContext().getPackageName());
        IntentUtils.addTrustedIntentExtras(intent);
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, taskId);
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_STATE, intentState);
        intent.putExtra(
                NotificationConstants.EXTRA_ACTOR_ROUTING_SOURCE,
                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION);

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Actor.Notification.ClickTaskState", intentState);

        ActorMetrics.maybeRecordMetricsFromIntent(intent, mProfile);

        watcher.assertExpected();
    }

    @Test
    public void testMaybeRecordMetricsFromIntent_MultipleTasksInService() {
        int taskId1 = 101;
        int state1 = ActorTaskState.ACTING;
        int taskId2 = 102;
        int state2 = ActorTaskState.WAITING_ON_USER;

        ActorTask mockTask1 = mock(ActorTask.class);
        when(mockTask1.getState()).thenReturn(state1);
        when(mActorService.getTask(taskId1)).thenReturn(mockTask1);

        ActorTask mockTask2 = mock(ActorTask.class);
        when(mockTask2.getState()).thenReturn(state2);
        when(mActorService.getTask(taskId2)).thenReturn(mockTask2);

        // Click on Task 2's notification.
        Intent intent = new Intent();
        intent.setPackage(ContextUtils.getApplicationContext().getPackageName());
        IntentUtils.addTrustedIntentExtras(intent);
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, taskId2);
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_STATE, ActorTaskState.CREATED);
        intent.putExtra(
                NotificationConstants.EXTRA_ACTOR_ROUTING_SOURCE,
                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION);

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Actor.Notification.ClickTaskState", state2);

        ActorMetrics.maybeRecordMetricsFromIntent(intent, mProfile);

        watcher.assertExpected();
    }

    @Test
    public void testTaskStateTransitionsInForeground() {
        int taskId = 123;
        String histogramForegroundActing = "Actor.Tools.ExecutionDuration.Foreground.Acting";
        String histogramForegroundReflecting =
                "Actor.Tools.ExecutionDuration.Foreground.Reflecting";

        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.ACTING);
        ShadowSystemClock.advanceBy(500, TimeUnit.MILLISECONDS);

        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.REFLECTING);
        ShadowSystemClock.advanceBy(300, TimeUnit.MILLISECONDS);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(histogramForegroundActing, 500)
                        .expectIntRecord(histogramForegroundReflecting, 300)
                        .build();

        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.FINISHED);
        watcher.assertExpected();
    }

    @Test
    public void testPiPTransitions() {
        int taskId = 456;
        String histogramForegroundActing = "Actor.Tools.ExecutionDuration.Foreground.Acting";
        String histogramPipActing = "Actor.Tools.ExecutionDuration.Pip.Acting";

        // Start in Foreground
        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.ACTING);
        ShadowSystemClock.advanceBy(400, TimeUnit.MILLISECONDS);

        // Transition to PiP while still ACTING
        mActorMetrics.setIsInPip(true);
        ShadowSystemClock.advanceBy(600, TimeUnit.MILLISECONDS);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(histogramForegroundActing, 400)
                        .expectIntRecord(histogramPipActing, 600)
                        .build();

        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.FINISHED);
        watcher.assertExpected();
    }

    @Test
    public void testMultipleTasks() {
        int taskId1 = 1;
        int taskId2 = 2;
        String histogramForegroundActing = "Actor.Tools.ExecutionDuration.Foreground.Acting";

        mActorMetrics.onTaskStateChangedForTesting(taskId1, ActorTaskState.ACTING);
        ShadowSystemClock.advanceBy(100, TimeUnit.MILLISECONDS);

        mActorMetrics.onTaskStateChangedForTesting(taskId2, ActorTaskState.ACTING);
        ShadowSystemClock.advanceBy(200, TimeUnit.MILLISECONDS);

        // taskId1: 100ms (alone) + 200ms (while taskId2 is also ACTING) = 300ms
        // taskId2: 200ms

        var watcher1 = HistogramWatcher.newSingleRecordWatcher(histogramForegroundActing, 300);
        mActorMetrics.onTaskStateChangedForTesting(taskId1, ActorTaskState.FINISHED);
        watcher1.assertExpected();

        var watcher2 = HistogramWatcher.newSingleRecordWatcher(histogramForegroundActing, 200);
        mActorMetrics.onTaskStateChangedForTesting(taskId2, ActorTaskState.FINISHED);
        watcher2.assertExpected();
    }

    @Test
    public void testAccumulateMultipleTimesSameState() {
        int taskId = 789;
        String histogramForegroundActing = "Actor.Tools.ExecutionDuration.Foreground.Acting";

        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.ACTING);
        ShadowSystemClock.advanceBy(100, TimeUnit.MILLISECONDS);

        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.PAUSED_BY_USER);
        ShadowSystemClock.advanceBy(500, TimeUnit.MILLISECONDS);

        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.ACTING);
        ShadowSystemClock.advanceBy(200, TimeUnit.MILLISECONDS);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(histogramForegroundActing, 300)
                        .expectIntRecord(
                                "Actor.Tools.ExecutionDuration.Foreground.PausedByUser", 500)
                        .build();

        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.FINISHED);
        watcher.assertExpected();
    }

    @Test
    public void testRecordOmniboxFocus_withActiveTaskOnTab() {
        int taskId = 101;
        ActorTask mockTask = mock(ActorTask.class);
        when(mockTask.getState()).thenReturn(ActorTaskState.ACTING);
        when(mActorService.getActiveTasksCount()).thenReturn(1);
        when(mActorService.getActiveTaskIdOnTab(TAB_ID, /* includePaused= */ true))
                .thenReturn(taskId);
        when(mActorService.getTask(taskId)).thenReturn(mockTask);

        var focusWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Actor.Ui.OmniboxClick.TaskState", ActorTaskState.ACTING);

        ActorMetrics.recordOmniboxFocus(mTab);
        focusWatcher.assertExpected();

        assertEquals(1, mActorMetrics.getOmniboxClickCountForTesting(taskId));

        // Focus a second time in REFLECTING state.
        when(mockTask.getState()).thenReturn(ActorTaskState.REFLECTING);
        var focusWatcher2 =
                HistogramWatcher.newSingleRecordWatcher(
                        "Actor.Ui.OmniboxClick.TaskState", ActorTaskState.REFLECTING);

        ActorMetrics.recordOmniboxFocus(mTab);
        focusWatcher2.assertExpected();
        assertEquals(2, mActorMetrics.getOmniboxClickCountForTesting(taskId));

        // Finish the task and assert OmniboxClickCount.Completed is emitted with 2.
        var completionWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Actor.Task.OmniboxClickCount.Completed", 2);

        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.FINISHED);
        completionWatcher.assertExpected();
        assertEquals(0, mActorMetrics.getOmniboxClickCountForTesting(taskId));
    }

    @Test
    public void testRecordOmniboxFocus_taskBoundToOtherTabIgnored() {
        when(mActorService.getActiveTasksCount()).thenReturn(1);
        when(mActorService.getActiveTaskIdOnTab(TAB_ID, /* includePaused= */ true))
                .thenReturn(null);

        var focusWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Actor.Ui.OmniboxClick.TaskState")
                        .build();

        ActorMetrics.recordOmniboxFocus(mTab);
        focusWatcher.assertExpected();
    }

    @Test
    public void testRecordOmniboxFocus_noActiveTask() {
        when(mActorService.getActiveTasksCount()).thenReturn(0);

        var focusWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Actor.Ui.OmniboxClick.TaskState")
                        .build();

        ActorMetrics.recordOmniboxFocus(mTab);
        focusWatcher.assertExpected();
    }

    @Test
    public void testRecordOmniboxFocus_nullTab() {
        var focusWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Actor.Ui.OmniboxClick.TaskState")
                        .build();

        ActorMetrics.recordOmniboxFocus(null);
        focusWatcher.assertExpected();
    }

    @Test
    public void testOnTaskStopped_stoppedReasonRecorded() {
        int taskId = 202;
        ActorTask mockTask = mock(ActorTask.class);
        when(mockTask.getState()).thenReturn(ActorTaskState.ACTING);
        when(mActorService.getActiveTasksCount()).thenReturn(1);
        when(mActorService.getActiveTaskIdOnTab(TAB_ID, /* includePaused= */ true))
                .thenReturn(taskId);
        when(mActorService.getTask(taskId)).thenReturn(mockTask);

        ActorMetrics.recordOmniboxFocus(mTab);
        ActorMetrics.recordOmniboxFocus(mTab);
        ActorMetrics.recordOmniboxFocus(mTab);
        assertEquals(3, mActorMetrics.getOmniboxClickCountForTesting(taskId));

        var timeoutWatcher =
                HistogramWatcher.newSingleRecordWatcher("Actor.Task.OmniboxClickCount.Timeout", 3);

        mActorMetrics.onTaskStoppedForTesting(taskId, StoppedReason.TIMEOUT);
        timeoutWatcher.assertExpected();

        // Ensure that subsequent completed state change does not double-record.
        var cancelledWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Actor.Task.OmniboxClickCount.Cancelled")
                        .build();
        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.CANCELLED);
        cancelledWatcher.assertExpected();
    }

    @Test
    public void testOnTaskStopped_userNavigatedAway() {
        int taskId = 404;
        ActorTask mockTask = mock(ActorTask.class);
        when(mockTask.getState()).thenReturn(ActorTaskState.ACTING);
        when(mActorService.getActiveTasksCount()).thenReturn(1);
        when(mActorService.getActiveTaskIdOnTab(TAB_ID, /* includePaused= */ true))
                .thenReturn(taskId);
        when(mActorService.getTask(taskId)).thenReturn(mockTask);

        ActorMetrics.recordOmniboxFocus(mTab);

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Actor.Task.OmniboxClickCount.UserNavigatedAway", 1);
        mActorMetrics.onTaskStoppedForTesting(taskId, StoppedReason.USER_NAVIGATED_AWAY);
        watcher.assertExpected();
    }

    @Test
    public void testTaskCompletedWithZeroClicks() {
        int taskId = 303;
        var completionWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Actor.Task.OmniboxClickCount.Completed", 0);

        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.FINISHED);
        completionWatcher.assertExpected();
    }

    @Test
    public void testOnTaskStateChangedFollowedByOnTaskStopped_noDuplicateRecord() {
        int taskId = 505;
        ActorTask mockTask = mock(ActorTask.class);
        when(mockTask.getState()).thenReturn(ActorTaskState.ACTING);
        when(mActorService.getActiveTasksCount()).thenReturn(1);
        when(mActorService.getActiveTaskIdOnTab(TAB_ID, /* includePaused= */ true))
                .thenReturn(taskId);
        when(mActorService.getTask(taskId)).thenReturn(mockTask);

        ActorMetrics.recordOmniboxFocus(mTab);
        assertEquals(1, mActorMetrics.getOmniboxClickCountForTesting(taskId));

        var cancelledWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Actor.Task.OmniboxClickCount.Cancelled", 1);
        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.CANCELLED);
        cancelledWatcher.assertExpected();

        // Subsequent onTaskStopped (e.g. from JNI or observer dispatch) must not record again.
        var duplicateWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Actor.Task.OmniboxClickCount.Cancelled")
                        .expectNoRecords("Actor.Task.OmniboxClickCount.Timeout")
                        .build();
        mActorMetrics.onTaskStoppedForTesting(taskId, StoppedReason.TIMEOUT);
        duplicateWatcher.assertExpected();
    }

    @Test
    public void testRecordOmniboxFocus_tabDestroyedIgnored() {
        Tab destroyedTab = mock(Tab.class);
        when(destroyedTab.isDestroyed()).thenReturn(true);

        var focusWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Actor.Ui.OmniboxClick.TaskState")
                        .build();

        ActorMetrics.recordOmniboxFocus(destroyedTab);
        focusWatcher.assertExpected();
    }

    @Test
    public void testRecordOmniboxFocus_offTheRecordIgnored() {
        Profile otrProfile = mock(Profile.class);
        when(otrProfile.isOffTheRecord()).thenReturn(true);
        Tab otrTab = mock(Tab.class);
        when(otrTab.isDestroyed()).thenReturn(false);
        when(otrTab.getProfile()).thenReturn(otrProfile);

        var focusWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Actor.Ui.OmniboxClick.TaskState")
                        .build();

        ActorMetrics.recordOmniboxFocus(otrTab);
        focusWatcher.assertExpected();
    }

    @Test
    public void testRecordNotificationPermissionState() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Actor.Notification.PermissionState",
                                ActorNotificationPermissionState.ENABLED,
                                ActorNotificationPermissionState.CHANNEL_DISABLED,
                                ActorNotificationPermissionState.OS_DISABLED)
                        .build();

        ActorMetrics.recordNotificationPermissionState(ActorNotificationPermissionState.ENABLED);
        ActorMetrics.recordNotificationPermissionState(
                ActorNotificationPermissionState.CHANNEL_DISABLED);
        ActorMetrics.recordNotificationPermissionState(
                ActorNotificationPermissionState.OS_DISABLED);

        watcher.assertExpected();
    }

    @Test
    public void testRecordNotificationPermissionGrantedDuringTask() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                ActorMetrics
                                        .ACTOR_NOTIFICATION_PERMISSION_GRANTED_DURING_TASK_SOURCE,
                                ActorNotificationPermissionGrantSource.UNKNOWN,
                                ActorNotificationPermissionGrantSource.ENABLING_MESSAGE)
                        .build();

        ActorMetrics.recordNotificationPermissionGrantedDuringTask(
                ActorNotificationPermissionGrantSource.UNKNOWN);
        ActorMetrics.recordNotificationPermissionGrantedDuringTask(
                ActorNotificationPermissionGrantSource.ENABLING_MESSAGE);

        watcher.assertExpected();
    }

    private static NotificationManager getNotificationManager() {
        return (NotificationManager)
                ContextUtils.getApplicationContext().getSystemService(Context.NOTIFICATION_SERVICE);
    }

    private static ShadowNotificationManager getShadowNotificationManager() {
        return Shadows.shadowOf(getNotificationManager());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.TIRAMISU)
    public void testRecordStartupNotificationPermissionStateOnce_RecordsOnlyOnce() {
        getShadowNotificationManager().setNotificationsEnabled(true);
        getNotificationManager()
                .createNotificationChannel(
                        new NotificationChannel(
                                ChromeChannelDefinitions.ChannelId.ACTOR,
                                "Actor",
                                NotificationManager.IMPORTANCE_DEFAULT));

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                ActorMetrics.ACTOR_NOTIFICATION_PERMISSION_STATE_STARTUP,
                                ActorNotificationPermissionState.ENABLED)
                        .expectNoRecords(
                                ActorMetrics.ACTOR_NOTIFICATION_PERMISSION_REQUEST_COUNT_STARTUP)
                        .build();

        ActorMetrics.recordStartupNotificationPermissionStateOnce();
        RobolectricUtil.runAllBackgroundAndUi();
        getShadowNotificationManager().setNotificationsEnabled(false);
        ActorMetrics.recordStartupNotificationPermissionStateOnce();
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.TIRAMISU)
    public void testRecordStartupNotificationPermissionStateOnce_NullChannel_RecordsEnabled() {
        getShadowNotificationManager().setNotificationsEnabled(true);
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                ActorMetrics.ACTOR_NOTIFICATION_PERMISSION_STATE_STARTUP,
                                ActorNotificationPermissionState.ENABLED)
                        .expectNoRecords(
                                ActorMetrics.ACTOR_NOTIFICATION_PERMISSION_REQUEST_COUNT_STARTUP)
                        .build();

        ActorMetrics.recordStartupNotificationPermissionStateOnce();
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S_V2)
    public void testRecordStartupNotificationPermissionStateOnce_PreTiramisu_SkipsRequestCount() {
        getShadowNotificationManager().setNotificationsEnabled(false);
        ChromeSharedPreferences.getInstance()
                .writeInt(ChromePreferenceKeys.NOTIFICATION_PERMISSION_REQUEST_COUNT, 2);
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                ActorMetrics.ACTOR_NOTIFICATION_PERMISSION_STATE_STARTUP,
                                ActorNotificationPermissionState.OS_DISABLED)
                        .expectNoRecords(
                                ActorMetrics.ACTOR_NOTIFICATION_PERMISSION_REQUEST_COUNT_STARTUP)
                        .build();

        ActorMetrics.recordStartupNotificationPermissionStateOnce();
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.TIRAMISU)
    public void testRecordStartupNotificationPermissionRequestCount_OsDisabled_RecordedOnce() {
        getShadowNotificationManager().setNotificationsEnabled(false);
        ChromeSharedPreferences.getInstance()
                .writeInt(ChromePreferenceKeys.NOTIFICATION_PERMISSION_REQUEST_COUNT, 2);
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                ActorMetrics.ACTOR_NOTIFICATION_PERMISSION_STATE_STARTUP,
                                ActorNotificationPermissionState.OS_DISABLED)
                        .expectIntRecord(
                                ActorMetrics.ACTOR_NOTIFICATION_PERMISSION_REQUEST_COUNT_STARTUP, 2)
                        .build();

        ActorMetrics.recordStartupNotificationPermissionStateOnce();
        RobolectricUtil.runAllBackgroundAndUi();
        ChromeSharedPreferences.getInstance()
                .writeInt(ChromePreferenceKeys.NOTIFICATION_PERMISSION_REQUEST_COUNT, 3);
        ActorMetrics.recordStartupNotificationPermissionStateOnce();
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.TIRAMISU)
    public void testRecordStartupNotificationPermissionRequestCount_ChannelDisabled_NotRecorded() {
        getShadowNotificationManager().setNotificationsEnabled(true);
        getNotificationManager()
                .createNotificationChannel(
                        new NotificationChannel(
                                ChromeChannelDefinitions.ChannelId.ACTOR,
                                "Actor",
                                NotificationManager.IMPORTANCE_NONE));
        ChromeSharedPreferences.getInstance()
                .writeInt(ChromePreferenceKeys.NOTIFICATION_PERMISSION_REQUEST_COUNT, 2);
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                ActorMetrics.ACTOR_NOTIFICATION_PERMISSION_STATE_STARTUP,
                                ActorNotificationPermissionState.CHANNEL_DISABLED)
                        .expectNoRecords(
                                ActorMetrics.ACTOR_NOTIFICATION_PERMISSION_REQUEST_COUNT_STARTUP)
                        .build();

        ActorMetrics.recordStartupNotificationPermissionStateOnce();
        RobolectricUtil.runAllBackgroundAndUi();

        watcher.assertExpected();
    }

    @Test
    public void testOnTaskStarted_RecordsNotificationPermissionStateOnce_Enabled() {
        NotificationProxyUtils.setNotificationEnabledForTest(true);
        NotificationChannel enabledChannel =
                new NotificationChannel(
                        ChromeChannelDefinitions.ChannelId.ACTOR,
                        "Actor",
                        NotificationManager.IMPORTANCE_DEFAULT);
        when(mNotificationManagerProxy.getNotificationChannel(
                        ChromeChannelDefinitions.ChannelId.ACTOR))
                .thenReturn(enabledChannel);

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Actor.Notification.PermissionState",
                        ActorNotificationPermissionState.ENABLED);

        int taskId = 601;
        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.CREATED);
        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.ACTING);
        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.REFLECTING);
        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.FINISHED);

        watcher.assertExpected();
    }

    @Test
    public void testOnTaskStarted_RecordsNotificationPermissionStateOnce_OsDisabled() {
        NotificationProxyUtils.setNotificationEnabledForTest(false);

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Actor.Notification.PermissionState",
                        ActorNotificationPermissionState.OS_DISABLED);

        int taskId = 602;
        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.CREATED);
        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.ACTING);
        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.FINISHED);

        watcher.assertExpected();
    }

    @Test
    public void testOnTaskStarted_RecordsNotificationPermissionStateOnce_ChannelDisabled() {
        NotificationProxyUtils.setNotificationEnabledForTest(true);
        NotificationChannel blockedChannel =
                new NotificationChannel(
                        ChromeChannelDefinitions.ChannelId.ACTOR,
                        "Actor",
                        NotificationManager.IMPORTANCE_NONE);
        when(mNotificationManagerProxy.getNotificationChannel(
                        ChromeChannelDefinitions.ChannelId.ACTOR))
                .thenReturn(blockedChannel);

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Actor.Notification.PermissionState",
                        ActorNotificationPermissionState.CHANNEL_DISABLED);

        int taskId = 603;
        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.CREATED);
        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.ACTING);
        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.FINISHED);

        watcher.assertExpected();
    }

    @Test
    public void testGetActorNotificationPermissionState_OsDisabled() {
        NotificationProxyUtils.setNotificationEnabledForTest(false);

        assertEquals(
                ActorNotificationPermissionState.OS_DISABLED,
                ActorUtils.getActorNotificationPermissionState());
        assertFalse(ActorUtils.areActorNotificationsEnabled());
    }

    @Test
    public void testGetActorNotificationPermissionState_ChannelDisabled() {
        NotificationProxyUtils.setNotificationEnabledForTest(true);
        NotificationChannel blockedChannel =
                new NotificationChannel(
                        ChromeChannelDefinitions.ChannelId.ACTOR,
                        "Actor",
                        NotificationManager.IMPORTANCE_NONE);
        when(mNotificationManagerProxy.getNotificationChannel(
                        ChromeChannelDefinitions.ChannelId.ACTOR))
                .thenReturn(blockedChannel);

        assertEquals(
                ActorNotificationPermissionState.CHANNEL_DISABLED,
                ActorUtils.getActorNotificationPermissionState());
        assertFalse(ActorUtils.areActorNotificationsEnabled());
    }

    @Test
    public void testGetActorNotificationPermissionState_Enabled() {
        NotificationProxyUtils.setNotificationEnabledForTest(true);
        NotificationChannel enabledChannel =
                new NotificationChannel(
                        ChromeChannelDefinitions.ChannelId.ACTOR,
                        "Actor",
                        NotificationManager.IMPORTANCE_DEFAULT);
        when(mNotificationManagerProxy.getNotificationChannel(
                        ChromeChannelDefinitions.ChannelId.ACTOR))
                .thenReturn(enabledChannel);

        assertEquals(
                ActorNotificationPermissionState.ENABLED,
                ActorUtils.getActorNotificationPermissionState());
        assertTrue(ActorUtils.areActorNotificationsEnabled());
    }

    @Test
    public void testGetActorNotificationPermissionStateAsync_OsDisabled() {
        getShadowNotificationManager().setNotificationsEnabled(false);
        AtomicInteger result = new AtomicInteger(-1);

        ActorUtils.getActorNotificationPermissionState(result::set);
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(ActorNotificationPermissionState.OS_DISABLED, result.get());
    }

    @Test
    public void testGetActorNotificationPermissionStateAsync_ChannelDisabled() {
        getShadowNotificationManager().setNotificationsEnabled(true);
        getNotificationManager()
                .createNotificationChannel(
                        new NotificationChannel(
                                ChromeChannelDefinitions.ChannelId.ACTOR,
                                "Actor",
                                NotificationManager.IMPORTANCE_NONE));
        AtomicInteger result = new AtomicInteger(-1);

        ActorUtils.getActorNotificationPermissionState(result::set);
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(ActorNotificationPermissionState.CHANNEL_DISABLED, result.get());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.TIRAMISU)
    public void
            testRecordStartupNotificationPermissionStateOnce_AreNotificationsEnabledThrows_RecordsNothing() {
        NotificationManager throwingManager = mock(NotificationManager.class);
        when(throwingManager.areNotificationsEnabled())
                .thenThrow(new RuntimeException("binder error"));
        Context originalContext = ContextUtils.getApplicationContext();
        ContextUtils.initApplicationContextForTests(
                new ContextWrapper(originalContext) {
                    @Override
                    public Object getSystemService(String name) {
                        if (Context.NOTIFICATION_SERVICE.equals(name)) {
                            return throwingManager;
                        }
                        return super.getSystemService(name);
                    }
                });

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(ActorMetrics.ACTOR_NOTIFICATION_PERMISSION_STATE_STARTUP)
                        .expectNoRecords(
                                ActorMetrics.ACTOR_NOTIFICATION_PERMISSION_REQUEST_COUNT_STARTUP)
                        .build();

        try {
            ActorMetrics.recordStartupNotificationPermissionStateOnce();
            RobolectricUtil.runAllBackgroundAndUi();
            ContextUtils.initApplicationContextForTests(originalContext);
            ActorMetrics.recordStartupNotificationPermissionStateOnce();
            RobolectricUtil.runAllBackgroundAndUi();
        } finally {
            ContextUtils.initApplicationContextForTests(originalContext);
        }

        watcher.assertExpected();
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.TIRAMISU)
    public void
            testRecordStartupNotificationPermissionStateOnce_GetNotificationChannelThrows_RecordsNothing() {
        NotificationManager throwingChannelManager = mock(NotificationManager.class);
        when(throwingChannelManager.areNotificationsEnabled()).thenReturn(true);
        when(throwingChannelManager.getNotificationChannel(
                        ChromeChannelDefinitions.ChannelId.ACTOR))
                .thenThrow(new RuntimeException("binder error"));
        Context originalContext = ContextUtils.getApplicationContext();
        ContextUtils.initApplicationContextForTests(
                new ContextWrapper(originalContext) {
                    @Override
                    public Object getSystemService(String name) {
                        if (Context.NOTIFICATION_SERVICE.equals(name)) {
                            return throwingChannelManager;
                        }
                        return super.getSystemService(name);
                    }
                });

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(ActorMetrics.ACTOR_NOTIFICATION_PERMISSION_STATE_STARTUP)
                        .expectNoRecords(
                                ActorMetrics.ACTOR_NOTIFICATION_PERMISSION_REQUEST_COUNT_STARTUP)
                        .build();

        try {
            ActorMetrics.recordStartupNotificationPermissionStateOnce();
            RobolectricUtil.runAllBackgroundAndUi();
        } finally {
            ContextUtils.initApplicationContextForTests(originalContext);
        }

        watcher.assertExpected();
    }

    @Test
    public void testRecordTimeBetweenWorklogUpdates() {
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ActorMetrics.ACTOR_NOTIFICATION_TIME_BETWEEN_WORKLOG_UPDATES, 1500);

        ActorMetrics.recordTimeBetweenWorklogUpdates(1500);

        watcher.assertExpected();
    }

    @Test
    public void testOnTaskStopped_StoppedReasonByMode_Foreground() {
        int taskId = 601;
        when(mServiceController.hasBackgroundSessionForTask(taskId)).thenReturn(false);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                ActorMetrics.ACTOR_TASK_STOPPED_REASON_FOREGROUND,
                                StoppedReason.TASK_COMPLETE)
                        .expectNoRecords(ActorMetrics.ACTOR_TASK_STOPPED_REASON_PIP)
                        .expectNoRecords(
                                ActorMetrics.ACTOR_TASK_STOPPED_REASON_BACKGROUND_ACTUATION)
                        .build();

        mActorMetrics.onTaskStoppedForTesting(taskId, StoppedReason.TASK_COMPLETE);
        watcher.assertExpected();
    }

    @Test
    public void testOnTaskStopped_StoppedReasonByMode_Pip() {
        int taskId = 602;
        when(mServiceController.hasBackgroundSessionForTask(taskId)).thenReturn(false);
        mActorMetrics.setIsInPip(true);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                ActorMetrics.ACTOR_TASK_STOPPED_REASON_PIP,
                                StoppedReason.STOPPED_BY_USER)
                        .expectNoRecords(ActorMetrics.ACTOR_TASK_STOPPED_REASON_FOREGROUND)
                        .expectNoRecords(
                                ActorMetrics.ACTOR_TASK_STOPPED_REASON_BACKGROUND_ACTUATION)
                        .build();

        mActorMetrics.onTaskStoppedForTesting(taskId, StoppedReason.STOPPED_BY_USER);
        watcher.assertExpected();
    }

    @Test
    public void testOnTaskStopped_StoppedReasonByMode_BackgroundActuation() {
        int taskId = 603;
        when(mServiceController.hasBackgroundSessionForTask(taskId)).thenReturn(true);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                ActorMetrics.ACTOR_TASK_STOPPED_REASON_BACKGROUND_ACTUATION,
                                StoppedReason.TIMEOUT)
                        .expectNoRecords(ActorMetrics.ACTOR_TASK_STOPPED_REASON_FOREGROUND)
                        .expectNoRecords(ActorMetrics.ACTOR_TASK_STOPPED_REASON_PIP)
                        .build();

        mActorMetrics.onTaskStoppedForTesting(taskId, StoppedReason.TIMEOUT);
        watcher.assertExpected();

        // Duplicate call for the same task ID must not emit a second sample.
        var duplicateWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(
                                ActorMetrics.ACTOR_TASK_STOPPED_REASON_BACKGROUND_ACTUATION)
                        .expectNoRecords(ActorMetrics.ACTOR_TASK_STOPPED_REASON_FOREGROUND)
                        .expectNoRecords(ActorMetrics.ACTOR_TASK_STOPPED_REASON_PIP)
                        .build();
        mActorMetrics.onTaskStoppedForTesting(taskId, StoppedReason.TIMEOUT);
        duplicateWatcher.assertExpected();
    }

    @Test
    public void testOnTaskStopped_StoppedReasonByMode_BackgroundActuationPrecedenceOverPip() {
        int taskId = 604;
        when(mServiceController.hasBackgroundSessionForTask(taskId)).thenReturn(true);
        mActorMetrics.setIsInPip(true);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                ActorMetrics.ACTOR_TASK_STOPPED_REASON_BACKGROUND_ACTUATION,
                                StoppedReason.TASK_COMPLETE)
                        .expectNoRecords(ActorMetrics.ACTOR_TASK_STOPPED_REASON_PIP)
                        .expectNoRecords(ActorMetrics.ACTOR_TASK_STOPPED_REASON_FOREGROUND)
                        .build();

        mActorMetrics.onTaskStoppedForTesting(taskId, StoppedReason.TASK_COMPLETE);
        watcher.assertExpected();
    }

    @Test
    public void testRecordOnTabAddedLatency() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                ActorMetrics.ACTOR_BACKGROUND_ACTUATION_ON_TAB_ADDED_LATENCY,
                                350,
                                120)
                        .expectIntRecord(
                                ActorMetrics.ACTOR_BACKGROUND_ACTUATION_ON_TAB_ADDED_LATENCY_COLD,
                                350)
                        .expectIntRecord(
                                ActorMetrics.ACTOR_BACKGROUND_ACTUATION_ON_TAB_ADDED_LATENCY_WARM,
                                120)
                        .build();

        ActorMetrics.recordOnTabAddedLatency(350, /* isColdStart= */ true);
        ActorMetrics.recordOnTabAddedLatency(120, /* isColdStart= */ false);

        watcher.assertExpected();
    }

    @Test
    public void testRecordNotificationFetchTabIdStatus() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                ActorMetrics.ACTOR_NOTIFICATION_FETCH_TAB_ID_STATUS,
                                ActorMetrics.ActorFetchTabIdStatus.SUCCESS,
                                ActorMetrics.ActorFetchTabIdStatus.TAB_NOT_FOUND,
                                ActorMetrics.ActorFetchTabIdStatus.TAB_CLOSED,
                                ActorMetrics.ActorFetchTabIdStatus.INVALID_ID,
                                ActorMetrics.ActorFetchTabIdStatus.TIMEOUT)
                        .build();

        ActorMetrics.recordNotificationFetchTabIdStatus(ActorMetrics.ActorFetchTabIdStatus.SUCCESS);
        ActorMetrics.recordNotificationFetchTabIdStatus(
                ActorMetrics.ActorFetchTabIdStatus.TAB_NOT_FOUND);
        ActorMetrics.recordNotificationFetchTabIdStatus(
                ActorMetrics.ActorFetchTabIdStatus.TAB_CLOSED);
        ActorMetrics.recordNotificationFetchTabIdStatus(
                ActorMetrics.ActorFetchTabIdStatus.INVALID_ID);
        ActorMetrics.recordNotificationFetchTabIdStatus(ActorMetrics.ActorFetchTabIdStatus.TIMEOUT);

        watcher.assertExpected();
    }

    @Test
    public void testRecordNotificationFetchConversationIdStatus() {
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                ActorMetrics.ACTOR_NOTIFICATION_FETCH_CONVERSATION_ID_STATUS,
                                ActorFetchConversationIdStatus.SUCCESS,
                                ActorFetchConversationIdStatus.NOT_FOUND)
                        .build();

        ActorMetrics.recordNotificationFetchConversationIdStatus(
                ActorFetchConversationIdStatus.SUCCESS);
        ActorMetrics.recordNotificationFetchConversationIdStatus(
                ActorFetchConversationIdStatus.NOT_FOUND);

        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ACTOR_NOTIFICATION_INTENT_ROUTING)
    public void testMaybeRecordMetricsFromIntent_FetchConversationId_Success() {
        int taskId = 701;
        Intent intent = new Intent();
        intent.setPackage(ContextUtils.getApplicationContext().getPackageName());
        IntentUtils.addTrustedIntentExtras(intent);
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, taskId);
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_STATE, ActorTaskState.ACTING);
        intent.putExtra(GlicIntentConstants.EXTRA_CONVERSATION_ID, "conv_123");
        intent.putExtra(
                NotificationConstants.EXTRA_ACTOR_ROUTING_SOURCE,
                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Actor.Notification.ClickTaskState", ActorTaskState.ACTING)
                        .expectIntRecord(
                                ActorMetrics.ACTOR_NOTIFICATION_FETCH_CONVERSATION_ID_STATUS,
                                ActorFetchConversationIdStatus.SUCCESS)
                        .build();

        ActorMetrics.maybeRecordMetricsFromIntent(intent, mProfile);

        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ACTOR_NOTIFICATION_INTENT_ROUTING)
    public void testMaybeRecordMetricsFromIntent_FetchConversationId_NotFound() {
        int taskId = 703;
        when(mActorService.getTask(taskId)).thenReturn(null);

        Intent intent = new Intent();
        intent.setPackage(ContextUtils.getApplicationContext().getPackageName());
        IntentUtils.addTrustedIntentExtras(intent);
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, taskId);
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_STATE, ActorTaskState.FINISHED);
        intent.putExtra(
                NotificationConstants.EXTRA_ACTOR_ROUTING_SOURCE,
                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Actor.Notification.ClickTaskState", ActorTaskState.FINISHED)
                        .expectIntRecord(
                                ActorMetrics.ACTOR_NOTIFICATION_FETCH_CONVERSATION_ID_STATUS,
                                ActorFetchConversationIdStatus.NOT_FOUND)
                        .build();

        ActorMetrics.maybeRecordMetricsFromIntent(intent, mProfile);

        watcher.assertExpected();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ACTOR_NOTIFICATION_INTENT_ROUTING)
    public void testMaybeRecordMetricsFromIntent_FetchConversationId_RoutingDisabled() {
        int taskId = 704;
        Intent intent = new Intent();
        intent.setPackage(ContextUtils.getApplicationContext().getPackageName());
        IntentUtils.addTrustedIntentExtras(intent);
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, taskId);
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_STATE, ActorTaskState.ACTING);
        intent.putExtra(GlicIntentConstants.EXTRA_CONVERSATION_ID, "conv_123");
        intent.putExtra(
                NotificationConstants.EXTRA_ACTOR_ROUTING_SOURCE,
                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Actor.Notification.ClickTaskState", ActorTaskState.ACTING)
                        .expectNoRecords(
                                ActorMetrics.ACTOR_NOTIFICATION_FETCH_CONVERSATION_ID_STATUS)
                        .build();

        ActorMetrics.maybeRecordMetricsFromIntent(intent, mProfile);

        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ACTOR_NOTIFICATION_INTENT_ROUTING)
    public void testMaybeRecordMetricsFromIntent_NonNotificationSource_DoesNotRecord() {
        Intent externalTriggerIntent = new Intent();
        externalTriggerIntent.setPackage(ContextUtils.getApplicationContext().getPackageName());
        IntentUtils.addTrustedIntentExtras(externalTriggerIntent);
        externalTriggerIntent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, 705);
        externalTriggerIntent.putExtra(
                NotificationConstants.EXTRA_ACTOR_TASK_STATE, ActorTaskState.ACTING);
        externalTriggerIntent.putExtra(GlicIntentConstants.EXTRA_CONVERSATION_ID, "conv_123");
        externalTriggerIntent.putExtra(
                NotificationConstants.EXTRA_ACTOR_ROUTING_SOURCE,
                ActorForegroundServiceController.ActorRoutingSource.EXTERNAL_TRIGGER);

        Intent missingSourceIntent = new Intent();
        missingSourceIntent.setPackage(ContextUtils.getApplicationContext().getPackageName());
        IntentUtils.addTrustedIntentExtras(missingSourceIntent);
        missingSourceIntent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, 706);
        missingSourceIntent.putExtra(
                NotificationConstants.EXTRA_ACTOR_TASK_STATE, ActorTaskState.ACTING);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Actor.Notification.ClickTaskState")
                        .expectNoRecords(
                                ActorMetrics.ACTOR_NOTIFICATION_FETCH_CONVERSATION_ID_STATUS)
                        .build();

        ActorMetrics.maybeRecordMetricsFromIntent(externalTriggerIntent, mProfile);
        ActorMetrics.maybeRecordMetricsFromIntent(missingSourceIntent, mProfile);

        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ACTOR_NOTIFICATION_INTENT_ROUTING)
    public void testMaybeRecordMetricsFromIntent_UntrustedIntent_DoesNotRecord() {
        Intent untrustedIntent = new Intent();
        untrustedIntent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, 707);
        untrustedIntent.putExtra(
                NotificationConstants.EXTRA_ACTOR_TASK_STATE, ActorTaskState.ACTING);
        untrustedIntent.putExtra(GlicIntentConstants.EXTRA_CONVERSATION_ID, "conv_123");
        untrustedIntent.putExtra(
                NotificationConstants.EXTRA_ACTOR_ROUTING_SOURCE,
                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Actor.Notification.ClickTaskState")
                        .expectNoRecords(
                                ActorMetrics.ACTOR_NOTIFICATION_FETCH_CONVERSATION_ID_STATUS)
                        .build();

        ActorMetrics.maybeRecordMetricsFromIntent(untrustedIntent, mProfile);

        watcher.assertExpected();
    }

    @Test
    public void testRecordRestoreLatencies() {
        String waitHistogram =
                ActorMetrics
                        .ACTOR_BACKGROUND_ACTUATION_RESTORE_LATENCY_WAIT_FOR_TAB_STATE_INITIALIZED;
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(waitHistogram, 240)
                        .expectIntRecords(
                                ActorMetrics.ACTOR_BACKGROUND_ACTUATION_RESTORE_LATENCY_TOTAL,
                                325,
                                85)
                        .expectIntRecord(
                                ActorMetrics.ACTOR_BACKGROUND_ACTUATION_RESTORE_LATENCY_TOTAL_COLD,
                                325)
                        .expectIntRecord(
                                ActorMetrics.ACTOR_BACKGROUND_ACTUATION_RESTORE_LATENCY_TOTAL_WARM,
                                85)
                        .build();

        ActorMetrics.recordWaitForTabStateInitializedLatency(240);
        ActorMetrics.recordTotalRestoreLatency(325, /* isColdStart= */ true);
        ActorMetrics.recordTotalRestoreLatency(85, /* isColdStart= */ false);

        watcher.assertExpected();
    }

    @Test
    public void testBackgroundExecutionDuration_AllStates() {
        int taskId = 801;
        when(mServiceController.hasBackgroundSessionForTask(taskId)).thenReturn(true);

        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.ACTING);
        ShadowSystemClock.advanceBy(200, TimeUnit.MILLISECONDS);

        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.REFLECTING);
        ShadowSystemClock.advanceBy(300, TimeUnit.MILLISECONDS);

        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.PAUSED_BY_ACTOR);
        ShadowSystemClock.advanceBy(400, TimeUnit.MILLISECONDS);

        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.PAUSED_BY_USER);
        ShadowSystemClock.advanceBy(500, TimeUnit.MILLISECONDS);

        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.WAITING_ON_USER);
        ShadowSystemClock.advanceBy(600, TimeUnit.MILLISECONDS);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Actor.Tools.ExecutionDuration.Background.Acting", 200)
                        .expectIntRecord("Actor.Tools.ExecutionDuration.Background.Reflecting", 300)
                        .expectIntRecord(
                                "Actor.Tools.ExecutionDuration.Background.PausedByActor", 400)
                        .expectIntRecord(
                                "Actor.Tools.ExecutionDuration.Background.PausedByUser", 500)
                        .expectIntRecord(
                                "Actor.Tools.ExecutionDuration.Background.WaitingOnUser", 600)
                        .build();

        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.FINISHED);
        watcher.assertExpected();
    }

    @Test
    public void testForegroundToBackgroundAndBackToForegroundTransitions() {
        int taskId = 802;

        // Start in Foreground (ACTING for 400ms)
        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.ACTING);
        ShadowSystemClock.advanceBy(400, TimeUnit.MILLISECONDS);

        // Transition to Background while still ACTING (600ms)
        when(mServiceController.hasBackgroundSessionForTask(taskId)).thenReturn(true);
        mActorMetrics.refreshActiveTaskModes();
        ShadowSystemClock.advanceBy(600, TimeUnit.MILLISECONDS);

        // Transition state to REFLECTING while in Background (300ms)
        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.REFLECTING);
        ShadowSystemClock.advanceBy(300, TimeUnit.MILLISECONDS);

        // Restore to Foreground while in REFLECTING (250ms)
        when(mServiceController.hasBackgroundSessionForTask(taskId)).thenReturn(false);
        mActorMetrics.refreshActiveTaskModes();
        ShadowSystemClock.advanceBy(250, TimeUnit.MILLISECONDS);

        // Transition back to ACTING in Foreground (150ms)
        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.ACTING);
        ShadowSystemClock.advanceBy(150, TimeUnit.MILLISECONDS);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Actor.Tools.ExecutionDuration.Foreground.Acting", 550)
                        .expectIntRecord("Actor.Tools.ExecutionDuration.Background.Acting", 600)
                        .expectIntRecord("Actor.Tools.ExecutionDuration.Background.Reflecting", 300)
                        .expectIntRecord("Actor.Tools.ExecutionDuration.Foreground.Reflecting", 250)
                        .build();

        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.FINISHED);
        watcher.assertExpected();
    }

    @Test
    public void testBackgroundExecutionDuration_ViaHasBackgroundSessionForTask() {
        int taskId = 803;
        when(mServiceController.hasBackgroundSessionForTask(taskId)).thenReturn(true);

        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.ACTING);
        ShadowSystemClock.advanceBy(350, TimeUnit.MILLISECONDS);

        // Simulate background session restored to foreground and refreshActiveTaskModes called
        when(mServiceController.hasBackgroundSessionForTask(taskId)).thenReturn(false);
        mActorMetrics.refreshActiveTaskModes();
        ShadowSystemClock.advanceBy(450, TimeUnit.MILLISECONDS);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Actor.Tools.ExecutionDuration.Background.Acting", 350)
                        .expectIntRecord("Actor.Tools.ExecutionDuration.Foreground.Acting", 450)
                        .build();

        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.FINISHED);
        watcher.assertExpected();
    }

    @Test
    public void testBackgroundExecutionDuration_PrecedenceOverPip() {
        int taskId = 804;
        when(mServiceController.hasBackgroundSessionForTask(taskId)).thenReturn(true);
        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.ACTING);
        ShadowSystemClock.advanceBy(300, TimeUnit.MILLISECONDS);

        // Entering PiP while task is in Background should keep task in Background mode
        mActorMetrics.setIsInPip(true);
        ShadowSystemClock.advanceBy(200, TimeUnit.MILLISECONDS);

        // Restoring task out of Background while PiP is active transitions task to Pip mode
        when(mServiceController.hasBackgroundSessionForTask(taskId)).thenReturn(false);
        mActorMetrics.refreshActiveTaskModes();
        ShadowSystemClock.advanceBy(400, TimeUnit.MILLISECONDS);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Actor.Tools.ExecutionDuration.Background.Acting", 500)
                        .expectIntRecord("Actor.Tools.ExecutionDuration.Pip.Acting", 400)
                        .expectNoRecords("Actor.Tools.ExecutionDuration.Foreground.Acting")
                        .build();

        mActorMetrics.onTaskStateChangedForTesting(taskId, ActorTaskState.FINISHED);
        watcher.assertExpected();
    }

    @Test
    public void testRecordColdRestoreLatency() {
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ActorMetrics.ACTOR_BACKGROUND_ACTUATION_COLD_RESTORE_LATENCY, 250);

        ActorMetrics.recordColdRestoreLatency(250);

        watcher.assertExpected();
    }
}
