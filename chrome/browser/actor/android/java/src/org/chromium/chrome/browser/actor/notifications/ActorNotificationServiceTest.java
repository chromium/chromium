// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor.notifications;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Notification;
import android.content.Context;
import android.content.Intent;
import android.os.Build.VERSION_CODES;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowLooper;
import org.robolectric.shadows.ShadowSystemClock;

import org.chromium.base.ContextUtils;
import org.chromium.base.FeatureOverrides;
import org.chromium.base.IntentUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.actor.ActorForegroundServiceControllerImpl;
import org.chromium.chrome.browser.actor.ActorKeyedService;
import org.chromium.chrome.browser.actor.ActorKeyedServiceFactory;
import org.chromium.chrome.browser.actor.ActorMetrics;
import org.chromium.chrome.browser.actor.ActorTask;
import org.chromium.chrome.browser.actor.ActorTaskJni;
import org.chromium.chrome.browser.actor.ActorTaskState;
import org.chromium.chrome.browser.actor.foreground_service.ActorForegroundServiceController;
import org.chromium.chrome.browser.actor.foreground_service.ActorForegroundServiceManager;
import org.chromium.chrome.browser.actor.ui.R;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.notifications.NotificationConstants;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.components.browser_ui.notifications.BaseNotificationManagerProxyFactory;
import org.chromium.components.browser_ui.notifications.MockNotificationManagerProxy;
import org.chromium.components.browser_ui.notifications.MockNotificationManagerProxy.NotificationEntry;
import org.chromium.components.browser_ui.notifications.NotificationMetadata;
import org.chromium.components.browser_ui.notifications.NotificationWrapper;

import java.util.ArrayList;
import java.util.List;
import java.util.Objects;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;

/** Unit tests for {@link ActorNotificationService}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(
        sdk = VERSION_CODES.BAKLAVA,
        shadows = {ShadowSystemClock.class})
@EnableFeatures(ChromeFeatureList.ACTOR_LIVE_NOTIFICATION)
public class ActorNotificationServiceTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private ActorKeyedService mKeyedService;
    @Mock private ActorTask mTask;
    @Mock private ActorTask.Natives mActorTaskJni;
    @Mock private ActorForegroundServiceController mServiceController;
    @Mock private Profile mProfile;

    private ActorNotificationService mNotificationService;
    private MockNotificationManagerProxy mMockNotificationManager;
    private Context mContext;

    @Before
    public void setUp() {
        mContext = RuntimeEnvironment.getApplication();
        mMockNotificationManager = new MockNotificationManagerProxy();
        BaseNotificationManagerProxyFactory.setInstanceForTesting(mMockNotificationManager);
        ActorForegroundServiceController.setInstanceForTesting(mServiceController);
        mNotificationService = new ActorNotificationService(mKeyedService);

        ActorForegroundServiceManager fgsManager = mock(ActorForegroundServiceManager.class);
        doAnswer(
                        invocation -> {
                            int taskId = invocation.getArgument(0);
                            mNotificationService.clearTaskData(taskId);
                            return null;
                        })
                .when(fgsManager)
                .onNotificationDismissed(anyInt());
        ActorForegroundServiceManager.setInstanceForTesting(fgsManager);
    }

    @After
    public void tearDown() {
        mNotificationService.clearAll();
        ActorForegroundServiceManager.resetInstanceForTesting();
        ActorTaskJni.setInstanceForTesting(null);
    }

    private @Nullable Notification findNotification(@Nullable String tag, int taskId) {
        for (NotificationEntry entry : mMockNotificationManager.getNotifications()) {
            if (entry.id == taskId && Objects.equals(entry.tag, tag)) {
                return entry.notification;
            }
        }
        return null;
    }

    @Test
    public void testGetForegroundNotification_TaskNull() {
        assertNull(mNotificationService.getForegroundNotification(null, false, false));
    }

    @Test
    public void testGetForegroundNotification_TaskValid() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mTask.getState()).thenReturn(ActorTaskState.ACTING);
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);

        Notification notification =
                mNotificationService.getForegroundNotification(
                        mTask, /* isTabVisible= */ false, /* isWarning= */ false);

        assertNotNull(notification);
        assertEquals(
                mContext.getString(R.string.actor_notification_title_working_on_task),
                notification.extras.getString(Notification.EXTRA_TITLE));
        // getForegroundNotification calls getCachedNotification, which shouldn't notify.
        assertEquals(0, mMockNotificationManager.getNotifications().size());
    }

    @Test
    public void testUpdateNotificationForTask_TaskExists() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);

        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ false);

        Notification notification =
                mNotificationService.getCachedNotification(
                        taskId, /* isTabVisible= */ false, /* isWarning= */ false);
        assertNotNull(notification);
        assertEquals(
                mContext.getString(R.string.actor_notification_title_working_on_task),
                notification.extras.getString(Notification.EXTRA_TITLE));
        // updateNotificationForTask should have notified.
        assertEquals(1, mMockNotificationManager.getNotifications().size());
    }

    @Test
    public void testUpdateNotificationForTask_SilentAndWarning() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);

        // Test silent notification
        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ true, /* isWarning= */ false);
        Notification notification =
                mNotificationService.getCachedNotification(
                        taskId, /* isTabVisible= */ true, /* isWarning= */ false);
        assertNotNull(notification);

        // Test warning notification
        mNotificationService.updateNotificationForTask(
                taskId,
                ActorTaskState.PAUSED_BY_ACTOR,
                /* isTabVisible= */ false,
                /* isWarning= */ true);
        notification =
                mNotificationService.getCachedNotification(
                        taskId, /* isTabVisible= */ false, /* isWarning= */ true);
        assertNotNull(notification);
        assertEquals(
                mContext.getString(R.string.actor_notification_title_will_stop_task),
                notification.extras.getString(Notification.EXTRA_TITLE));
    }

    @Test
    public void testUpdateNotificationForTask_WarningWhenRunning() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mTask.getState()).thenReturn(ActorTaskState.ACTING);
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);

        // Task is in a running state, but isWarning is true.
        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ true);

        Notification notification =
                mNotificationService.getCachedNotification(
                        taskId, /* isTabVisible= */ false, /* isWarning= */ true);
        assertNotNull(notification);
        assertEquals(
                mContext.getString(R.string.actor_notification_title_will_stop_task),
                notification.extras.getString(Notification.EXTRA_TITLE));
        assertEquals(
                mContext.getString(
                        R.string.actor_notification_body_will_stop_task_long_running, "Test Task"),
                notification.extras.getString(Notification.EXTRA_TEXT));
        assertTrue(
                "Warning notification should request promoted ongoing",
                notification.extras.getBoolean(
                        ActorNotificationFactory.EXTRA_REQUEST_PROMOTED_ONGOING));
        assertEquals(
                "Warning status chip should be Review",
                mContext.getString(R.string.actor_notification_live_status_review),
                notification.extras.getCharSequence(
                        ActorNotificationFactory.EXTRA_SHORT_CRITICAL_TEXT));
    }

    @Test
    public void testUpdateNotificationForTask_WarningWhenPaused() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mTask.getState()).thenReturn(ActorTaskState.PAUSED_BY_ACTOR);
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);

        mNotificationService.updateNotificationForTask(
                taskId,
                ActorTaskState.PAUSED_BY_ACTOR,
                /* isTabVisible= */ false,
                /* isWarning= */ true);

        Notification notification =
                mNotificationService.getCachedNotification(
                        taskId, /* isTabVisible= */ false, /* isWarning= */ true);
        assertNotNull(notification);
        assertEquals(
                mContext.getString(R.string.actor_notification_title_will_stop_task),
                notification.extras.getString(Notification.EXTRA_TITLE));
        assertEquals(
                mContext.getString(
                        R.string.actor_notification_body_will_stop_task_long_running, "Test Task"),
                notification.extras.getString(Notification.EXTRA_TEXT));
        assertTrue(
                "Warning notification should request promoted ongoing",
                notification.extras.getBoolean(
                        ActorNotificationFactory.EXTRA_REQUEST_PROMOTED_ONGOING));
        assertEquals(
                "Warning status chip should be Review",
                mContext.getString(R.string.actor_notification_live_status_review),
                notification.extras.getCharSequence(
                        ActorNotificationFactory.EXTRA_SHORT_CRITICAL_TEXT));
    }

    @Test
    public void testUpdateNotificationForTask_WarningWhenWaitingOnUser() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mTask.getState()).thenReturn(ActorTaskState.WAITING_ON_USER);
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);

        mNotificationService.updateNotificationForTask(
                taskId,
                ActorTaskState.WAITING_ON_USER,
                /* isTabVisible= */ false,
                /* isWarning= */ true);

        Notification notification =
                mNotificationService.getCachedNotification(
                        taskId, /* isTabVisible= */ false, /* isWarning= */ true);
        assertNotNull(notification);
        assertEquals(
                mContext.getString(R.string.actor_notification_title_will_stop_task),
                notification.extras.getString(Notification.EXTRA_TITLE));
        assertEquals(
                mContext.getString(
                        R.string.actor_notification_body_will_stop_task_no_response, "Test Task"),
                notification.extras.getString(Notification.EXTRA_TEXT));
        assertTrue(
                "Warning notification should request promoted ongoing",
                notification.extras.getBoolean(
                        ActorNotificationFactory.EXTRA_REQUEST_PROMOTED_ONGOING));
        assertEquals(
                "Warning status chip should be Review",
                mContext.getString(R.string.actor_notification_live_status_review),
                notification.extras.getCharSequence(
                        ActorNotificationFactory.EXTRA_SHORT_CRITICAL_TEXT));
    }

    @Test
    public void testNeedsUserInputToWarningTransition_StatusChipPersistsReview() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mTask.getState()).thenReturn(ActorTaskState.WAITING_ON_USER);
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);
        when(mServiceController.createTrustedBringTabToFrontIntent(
                        anyInt(), anyInt(), any(), anyInt(), anyInt()))
                .thenReturn(new Intent());

        // Post waiting on user notification.
        mNotificationService.updateNotificationForTask(
                taskId,
                ActorTaskState.WAITING_ON_USER,
                /* isTabVisible= */ false,
                /* isWarning= */ false);
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());

        Notification userInputNotif =
                mNotificationService.getCachedNotification(
                        taskId, /* isTabVisible= */ false, /* isWarning= */ false);
        assertNotNull(userInputNotif);
        assertTrue(
                "Needs user attention notification should be ongoing",
                (userInputNotif.flags & Notification.FLAG_ONGOING_EVENT) != 0);
        assertTrue(
                "Needs user attention notification should request promoted ongoing",
                userInputNotif.extras.getBoolean(
                        ActorNotificationFactory.EXTRA_REQUEST_PROMOTED_ONGOING));
        assertEquals(
                "Needs user attention status chip should be Review",
                mContext.getString(R.string.actor_notification_live_status_review),
                userInputNotif.extras.getCharSequence(
                        ActorNotificationFactory.EXTRA_SHORT_CRITICAL_TEXT));

        // Update to warning mode while in WAITING_ON_USER.
        mNotificationService.updateNotificationForTask(
                taskId,
                ActorTaskState.WAITING_ON_USER,
                /* isTabVisible= */ false,
                /* isWarning= */ true);
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());

        Notification warningNotif =
                mNotificationService.getCachedNotification(
                        taskId, /* isTabVisible= */ false, /* isWarning= */ true);
        assertNotNull(warningNotif);
        assertEquals(
                mContext.getString(R.string.actor_notification_title_will_stop_task),
                warningNotif.extras.getString(Notification.EXTRA_TITLE));
        assertTrue(
                "Warning notification should be ongoing",
                (warningNotif.flags & Notification.FLAG_ONGOING_EVENT) != 0);
        assertTrue(
                "Warning notification should request promoted ongoing",
                warningNotif.extras.getBoolean(
                        ActorNotificationFactory.EXTRA_REQUEST_PROMOTED_ONGOING));
        assertEquals(
                "Warning notification status chip should remain Review",
                mContext.getString(R.string.actor_notification_live_status_review),
                warningNotif.extras.getCharSequence(
                        ActorNotificationFactory.EXTRA_SHORT_CRITICAL_TEXT));

        // Post stopped notification on timeout.
        when(mTask.getState()).thenReturn(ActorTaskState.FAILED);
        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.FAILED, /* isTabVisible= */ false, /* isWarning= */ false);
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());
        assertTrue(mNotificationService.hasPendingDemotionForTesting(taskId));

        Notification stoppedNotif =
                mNotificationService.getCachedNotification(
                        taskId, /* isTabVisible= */ false, /* isWarning= */ false);
        assertNotNull(stoppedNotif);
        assertTrue(
                "Stopped live notification should be ongoing",
                (stoppedNotif.flags & Notification.FLAG_ONGOING_EVENT) != 0);
        assertTrue(
                "Stopped live notification should request promoted ongoing",
                stoppedNotif.extras.getBoolean(
                        ActorNotificationFactory.EXTRA_REQUEST_PROMOTED_ONGOING));
        assertEquals(
                "Stopped notification status chip should be Stopped",
                mContext.getString(R.string.actor_notification_live_status_stopped),
                stoppedNotif.extras.getCharSequence(
                        ActorNotificationFactory.EXTRA_SHORT_CRITICAL_TEXT));

        // Advance looper to fire demotion runnable.
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        assertFalse(mNotificationService.hasPendingDemotionForTesting(taskId));
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());

        Notification demotedNotif =
                mNotificationService.getCachedNotification(
                        taskId, /* isTabVisible= */ false, /* isWarning= */ false);
        assertNotNull(demotedNotif);
        assertFalse(
                "Demoted stopped notification should not be ongoing",
                (demotedNotif.flags & Notification.FLAG_ONGOING_EVENT) != 0);
    }

    @Test
    public void testActingWarningToActingTransition_RebuildsAndClearsWarningUi() {
        int taskId = 1;
        setUpTask(taskId, "Test Task", /* isExperimentalTriggering= */ false);

        updateTask(taskId, ActorTaskState.ACTING);
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());

        // Both states map to the same notification category, so only the warning flag change can
        // trigger the rebuild.
        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ true);
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());
        Notification warningNotif =
                mNotificationService.getCachedNotification(
                        taskId, /* isTabVisible= */ false, /* isWarning= */ true);
        assertNotNull(warningNotif);
        assertEquals(
                mContext.getString(R.string.actor_notification_title_will_stop_task),
                warningNotif.extras.getString(Notification.EXTRA_TITLE));
        assertEquals(
                "Warning notification status chip should be Review",
                mContext.getString(R.string.actor_notification_live_status_review),
                warningNotif.extras.getCharSequence(
                        ActorNotificationFactory.EXTRA_SHORT_CRITICAL_TEXT));

        updateTask(taskId, ActorTaskState.ACTING);
        assertEquals(
                "Transitioning from a warning back to ACTING must post a new notification",
                1,
                mMockNotificationManager.getMutationCountAndDecrement());

        Notification resumedActingNotif =
                mNotificationService.getCachedNotification(
                        taskId, /* isTabVisible= */ false, /* isWarning= */ false);
        assertNotNull(resumedActingNotif);
        assertTrue(
                "Resumed acting notification should be ongoing",
                (resumedActingNotif.flags & Notification.FLAG_ONGOING_EVENT) != 0);
        assertTrue(
                "Resumed acting notification should request promoted ongoing",
                resumedActingNotif.extras.getBoolean(
                        ActorNotificationFactory.EXTRA_REQUEST_PROMOTED_ONGOING));
        assertEquals(
                mContext.getString(R.string.actor_notification_title_working_on_task),
                resumedActingNotif.extras.getString(Notification.EXTRA_TITLE));
        assertEquals(
                mContext.getString(R.string.actor_notification_body_working, "Test Task"),
                resumedActingNotif.extras.getString(Notification.EXTRA_TEXT));
        assertNull(
                "Status chip should be cleared back to null when returning to ACTING",
                (Object)
                        resumedActingNotif.extras.getCharSequence(
                                ActorNotificationFactory.EXTRA_SHORT_CRITICAL_TEXT));
    }

    @Test
    public void testUpdateNotificationForTask_TaskRemoved() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);

        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ false);
        assertEquals(1, mMockNotificationManager.getNotifications().size());

        // Task is removed from KeyedService before the terminal transition arrives.
        when(mKeyedService.getTask(taskId)).thenReturn(null);

        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.FINISHED, /* isTabVisible= */ false, /* isWarning= */ false);

        assertEquals(1, mMockNotificationManager.getNotifications().size());
        Notification finishedNotification =
                mMockNotificationManager.getNotifications().get(0).getNotification();
        assertEquals(
                mContext.getString(R.string.actor_notification_title_task_complete),
                finishedNotification.extras.getString(Notification.EXTRA_TITLE));
        assertNotNull(mNotificationService.getCachedNotificationWrapperForTesting(taskId));
        assertNotNull(
                mNotificationService.getCachedNotification(
                        taskId, /* isTabVisible= */ false, /* isWarning= */ false));
    }

    @Test
    public void testUpdateNotificationForTask_UnknownTask() {
        int taskId = 1;
        when(mKeyedService.getTask(taskId)).thenReturn(null);

        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.FINISHED, /* isTabVisible= */ false, /* isWarning= */ false);

        assertTrue(mMockNotificationManager.getNotifications().isEmpty());
        assertNull(mNotificationService.getCachedNotificationWrapperForTesting(taskId));
        assertNull(
                mNotificationService.getCachedNotification(
                        taskId, /* isTabVisible= */ false, /* isWarning= */ false));
    }

    @Test
    public void testGetCachedNotification_TaskExists() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mTask.getState()).thenReturn(ActorTaskState.ACTING);
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);

        Notification notification =
                mNotificationService.getCachedNotification(
                        taskId, /* isTabVisible= */ false, /* isWarning= */ false);

        assertNotNull(notification);
        assertEquals(
                mContext.getString(R.string.actor_notification_title_working_on_task),
                notification.extras.getString(Notification.EXTRA_TITLE));
        // getCachedNotification shouldn't notify.
        assertEquals(0, mMockNotificationManager.getNotifications().size());
    }

    @Test
    public void testGetCachedNotification_TaskDoesNotExist() {
        int taskId = 1;
        when(mKeyedService.getTask(taskId)).thenReturn(null);

        Notification notification =
                mNotificationService.getCachedNotification(
                        taskId, /* isTabVisible= */ false, /* isWarning= */ false);

        assertNull(notification);
        assertEquals(0, mMockNotificationManager.getNotifications().size());
    }

    @Test
    public void testClearAll() {
        int taskId1 = 1;
        int taskId2 = 2;

        ActorTask task1 = org.mockito.Mockito.mock(ActorTask.class);
        when(task1.getId()).thenReturn(taskId1);
        when(task1.getTitle()).thenReturn("Task 1");

        ActorTask task2 = org.mockito.Mockito.mock(ActorTask.class);
        when(task2.getId()).thenReturn(taskId2);
        when(task2.getTitle()).thenReturn("Task 2");

        when(mKeyedService.getTask(taskId1)).thenReturn(task1);
        when(mKeyedService.getTask(taskId2)).thenReturn(task2);

        mNotificationService.updateNotificationForTask(
                taskId1, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ false);
        mNotificationService.updateNotificationForTask(
                taskId2, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ false);

        assertEquals(2, mMockNotificationManager.getNotifications().size());

        mNotificationService.clearAll();

        when(mKeyedService.getTask(taskId1)).thenReturn(null);
        when(mKeyedService.getTask(taskId2)).thenReturn(null);

        assertNull(
                mNotificationService.getCachedNotification(
                        taskId1, /* isTabVisible= */ false, /* isWarning= */ false));
        assertNull(
                mNotificationService.getCachedNotification(
                        taskId2, /* isTabVisible= */ false, /* isWarning= */ false));
    }

    @Test
    public void testUpdateNotificationForTask_SkipRedundantUpdates() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);

        // First update.
        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ false);
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());

        // Update to REFLECTING rebuilds silently to update EXTRA_ACTOR_TASK_STATE.
        mNotificationService.updateNotificationForTask(
                taskId,
                ActorTaskState.REFLECTING,
                /* isTabVisible= */ false,
                /* isWarning= */ false);
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());
        Notification reflecting = findNotification(/* tag= */ null, taskId);
        assertNotNull(reflecting);
        assertTrue((reflecting.flags & Notification.FLAG_ONLY_ALERT_ONCE) != 0);

        // Identical REFLECTING update should be skipped.
        mNotificationService.updateNotificationForTask(
                taskId,
                ActorTaskState.REFLECTING,
                /* isTabVisible= */ false,
                /* isWarning= */ false);
        assertEquals(0, mMockNotificationManager.getMutationCountAndDecrement());

        // Update to PAUSED_BY_USER should NOT be skipped.
        mNotificationService.updateNotificationForTask(
                taskId,
                ActorTaskState.PAUSED_BY_USER,
                /* isTabVisible= */ false,
                /* isWarning= */ false);
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());

        // Update to PAUSED_BY_ACTOR rebuilds silently to update EXTRA_ACTOR_TASK_STATE.
        mNotificationService.updateNotificationForTask(
                taskId,
                ActorTaskState.PAUSED_BY_ACTOR,
                /* isTabVisible= */ false,
                /* isWarning= */ false);
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());
        Notification pausedByActor = findNotification(/* tag= */ null, taskId);
        assertNotNull(pausedByActor);
        assertTrue((pausedByActor.flags & Notification.FLAG_ONLY_ALERT_ONCE) != 0);

        // Identical PAUSED_BY_ACTOR update should be skipped.
        mNotificationService.updateNotificationForTask(
                taskId,
                ActorTaskState.PAUSED_BY_ACTOR,
                /* isTabVisible= */ false,
                /* isWarning= */ false);
        assertEquals(0, mMockNotificationManager.getMutationCountAndDecrement());

        // Update to warning mode should NOT be skipped.
        mNotificationService.updateNotificationForTask(
                taskId,
                ActorTaskState.PAUSED_BY_ACTOR,
                /* isTabVisible= */ false,
                /* isWarning= */ true);
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());

        // Update back to isWarning=false with a different category should not be skipped.
        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ false);
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());
    }

    @Test
    public void testGetCachedNotification_UpdatesStateCache() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mTask.getState()).thenReturn(ActorTaskState.ACTING);
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);

        // This should populate the state cache.
        mNotificationService.getCachedNotification(
                taskId, /* isTabVisible= */ false, /* isWarning= */ false);
        assertEquals(0, mMockNotificationManager.getMutationCountAndDecrement());

        // Identical ACTING update should be skipped.
        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ false);
        assertEquals(0, mMockNotificationManager.getMutationCountAndDecrement());

        // Update to REFLECTING rebuilds alert-once.
        mNotificationService.updateNotificationForTask(
                taskId,
                ActorTaskState.REFLECTING,
                /* isTabVisible= */ false,
                /* isWarning= */ false);
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());
    }

    @Test
    public void testTerminalNotificationStates() {
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mServiceController.createTrustedBringTabToFrontIntent(
                        anyInt(), anyInt(), any(), anyInt(), anyInt()))
                .thenReturn(new Intent());

        int[] terminalStates = {
            ActorTaskState.FINISHED, ActorTaskState.FAILED, ActorTaskState.CANCELLED
        };

        for (int state : terminalStates) {
            int taskId = state + 10;
            ActorTask task = org.mockito.Mockito.mock(ActorTask.class);
            when(task.getId()).thenReturn(taskId);
            when(task.getTitle()).thenReturn("Test Task " + state);
            when(task.getState()).thenReturn(state);
            when(mKeyedService.getTask(taskId)).thenReturn(task);

            mNotificationService.updateNotificationForTask(
                    taskId, state, /* isTabVisible= */ false, /* isWarning= */ false);
            Notification notification =
                    mNotificationService.getCachedNotification(
                            taskId, /* isTabVisible= */ false, /* isWarning= */ false);
            assertNotNull("Notification should not be null for state: " + state, notification);
            assertTrue(
                    "Initial terminal notification should be ongoing for state: " + state,
                    (notification.flags & Notification.FLAG_ONGOING_EVENT) != 0);
            assertTrue(
                    "Initial terminal notification should request promoted ongoing for state: "
                            + state,
                    notification.extras.getBoolean(
                            ActorNotificationFactory.EXTRA_REQUEST_PROMOTED_ONGOING));
            assertTrue(mNotificationService.hasPendingDemotionForTesting(taskId));

            // Run delayed tasks to fire demotion runnable.
            ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
            assertFalse(mNotificationService.hasPendingDemotionForTesting(taskId));

            Notification demotedNotif =
                    mNotificationService.getCachedNotification(
                            taskId, /* isTabVisible= */ false, /* isWarning= */ false);
            assertNotNull(demotedNotif);
            assertFalse(
                    "Demoted terminal notification should NOT be ongoing for state: " + state,
                    (demotedNotif.flags & Notification.FLAG_ONGOING_EVENT) != 0);
            assertFalse(
                    "Demoted terminal notification should not request promoted ongoing for state: "
                            + state,
                    demotedNotif.extras.getBoolean(
                            ActorNotificationFactory.EXTRA_REQUEST_PROMOTED_ONGOING));
            assertNull(
                    (Object)
                            demotedNotif.extras.getCharSequence(
                                    ActorNotificationFactory.EXTRA_SHORT_CRITICAL_TEXT));
        }
    }

    @Test
    public void testFinishedNotificationDemotedAfterDelay() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mTask.getState()).thenReturn(ActorTaskState.FINISHED);
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);
        when(mServiceController.createTrustedBringTabToFrontIntent(
                        anyInt(), anyInt(), any(), anyInt(), anyInt()))
                .thenReturn(new Intent());

        // Post finished notification.
        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.FINISHED, /* isTabVisible= */ false, /* isWarning= */ false);
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());
        assertTrue(mNotificationService.hasPendingDemotionForTesting(taskId));

        Notification liveNotif =
                mNotificationService.getCachedNotification(
                        taskId, /* isTabVisible= */ false, /* isWarning= */ false);
        assertNotNull(liveNotif);
        assertTrue(
                "Initial finished notification should be ongoing",
                (liveNotif.flags & Notification.FLAG_ONGOING_EVENT) != 0);
        assertTrue(
                "Initial finished notification should request promoted ongoing",
                liveNotif.extras.getBoolean(
                        ActorNotificationFactory.EXTRA_REQUEST_PROMOTED_ONGOING));
        assertEquals(
                "Initial finished notification chip should be Done",
                mContext.getString(R.string.actor_notification_live_status_done),
                liveNotif.extras.getCharSequence(
                        ActorNotificationFactory.EXTRA_SHORT_CRITICAL_TEXT));

        // Advance looper to fire demotion runnable.
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        assertFalse(mNotificationService.hasPendingDemotionForTesting(taskId));
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());

        Notification demotedNotif =
                mNotificationService.getCachedNotification(
                        taskId, /* isTabVisible= */ false, /* isWarning= */ false);
        assertNotNull(demotedNotif);
        assertFalse(
                "Demoted notification should not be ongoing",
                (demotedNotif.flags & Notification.FLAG_ONGOING_EVENT) != 0);
        assertFalse(
                "Demoted notification should not request promoted ongoing",
                demotedNotif.extras.getBoolean(
                        ActorNotificationFactory.EXTRA_REQUEST_PROMOTED_ONGOING));
        assertNull(
                (Object)
                        demotedNotif.extras.getCharSequence(
                                ActorNotificationFactory.EXTRA_SHORT_CRITICAL_TEXT));
        assertTrue(
                "Demoted notification should have auto-cancel enabled",
                (demotedNotif.flags & Notification.FLAG_AUTO_CANCEL) != 0);
    }

    @Test
    public void testStoppedNotificationDemotedAfterDelay() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mTask.getState()).thenReturn(ActorTaskState.FAILED);
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);
        when(mServiceController.createTrustedBringTabToFrontIntent(
                        anyInt(), anyInt(), any(), anyInt(), anyInt()))
                .thenReturn(new Intent());

        // Post stopped notification.
        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.FAILED, /* isTabVisible= */ false, /* isWarning= */ false);
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());
        assertTrue(mNotificationService.hasPendingDemotionForTesting(taskId));

        Notification liveNotif =
                mNotificationService.getCachedNotification(
                        taskId, /* isTabVisible= */ false, /* isWarning= */ false);
        assertNotNull(liveNotif);
        assertTrue(
                "Initial stopped notification should be ongoing",
                (liveNotif.flags & Notification.FLAG_ONGOING_EVENT) != 0);
        assertTrue(
                "Initial stopped notification should request promoted ongoing",
                liveNotif.extras.getBoolean(
                        ActorNotificationFactory.EXTRA_REQUEST_PROMOTED_ONGOING));
        assertEquals(
                "Initial stopped notification chip should be Stopped",
                mContext.getString(R.string.actor_notification_live_status_stopped),
                liveNotif.extras.getCharSequence(
                        ActorNotificationFactory.EXTRA_SHORT_CRITICAL_TEXT));

        // Advance looper to fire demotion runnable.
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        assertFalse(mNotificationService.hasPendingDemotionForTesting(taskId));
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());

        Notification demotedNotif =
                mNotificationService.getCachedNotification(
                        taskId, /* isTabVisible= */ false, /* isWarning= */ false);
        assertNotNull(demotedNotif);
        assertFalse(
                "Demoted stopped notification should not be ongoing",
                (demotedNotif.flags & Notification.FLAG_ONGOING_EVENT) != 0);
        assertFalse(
                "Demoted stopped notification should not request promoted ongoing",
                demotedNotif.extras.getBoolean(
                        ActorNotificationFactory.EXTRA_REQUEST_PROMOTED_ONGOING));
        assertNull(
                (Object)
                        demotedNotif.extras.getCharSequence(
                                ActorNotificationFactory.EXTRA_SHORT_CRITICAL_TEXT));
        assertTrue(
                "Demoted stopped notification should have auto-cancel enabled",
                (demotedNotif.flags & Notification.FLAG_AUTO_CANCEL) != 0);
    }

    @Test
    public void testCancelNotification_CancelsPendingDemotion() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mTask.getState()).thenReturn(ActorTaskState.FINISHED);
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);

        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.FINISHED, /* isTabVisible= */ false, /* isWarning= */ false);
        assertTrue(mNotificationService.hasPendingDemotionForTesting(taskId));

        mNotificationService.clearAll();
        assertFalse(mNotificationService.hasPendingDemotionForTesting(taskId));

        // Advancing the looper should not post any notification.
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        assertEquals(0, mMockNotificationManager.getMutationCountAndDecrement());
    }

    @Test
    public void testDemoteToNonLiveNotification_WhenAlreadyCleared_DoesNothing() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mTask.getState()).thenReturn(ActorTaskState.FINISHED);
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);

        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.FINISHED, /* isTabVisible= */ false, /* isWarning= */ false);
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());

        mNotificationService.clearAll();

        // Direct invocation after clearAll should safely do nothing.
        mNotificationService.demoteToNonLiveNotification(taskId);
        assertEquals(0, mMockNotificationManager.getMutationCountAndDecrement());
    }

    @Test
    public void testUpdateNotificationForTask_WarningAfterStepProgress_RestoresWarning() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mTask.getState()).thenReturn(ActorTaskState.PAUSED_BY_ACTOR);
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);
        mNotificationService.updateNotificationForTask(
                taskId,
                ActorTaskState.PAUSED_BY_ACTOR,
                /* isTabVisible= */ false,
                /* isWarning= */ true);

        mNotificationService.updateNotificationForStepProgress(taskId);
        Notification afterStep = findNotification(/* tag= */ null, taskId);
        assertNotNull(afterStep);
        assertEquals(
                mContext.getString(R.string.actor_notification_title_task_paused),
                afterStep.extras.getString(Notification.EXTRA_TITLE));

        mNotificationService.updateNotificationForTask(
                taskId,
                ActorTaskState.PAUSED_BY_ACTOR,
                /* isTabVisible= */ false,
                /* isWarning= */ true);

        Notification restored = findNotification(/* tag= */ null, taskId);
        assertNotNull(restored);
        assertEquals(
                mContext.getString(R.string.actor_notification_title_will_stop_task),
                restored.extras.getString(Notification.EXTRA_TITLE));
        assertEquals(
                mContext.getString(
                        R.string.actor_notification_body_will_stop_task_long_running, "Test Task"),
                restored.extras.getString(Notification.EXTRA_TEXT));
        assertEquals(
                mContext.getString(R.string.actor_notification_live_status_review),
                restored.extras.getCharSequence(
                        ActorNotificationFactory.EXTRA_SHORT_CRITICAL_TEXT));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ACTOR_STEP_PROGRESS_NOTIFICATION)
    public void testUpdateNotificationForStepProgress_IsSilentAndUpdated() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mTask.getState()).thenReturn(ActorTaskState.ACTING);
        when(mTask.getCurrentActionName()).thenReturn("Step 1");
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);

        // Initial notification post.
        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ false);
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());

        Notification notification =
                mNotificationService.getCachedNotification(
                        taskId, /* isTabVisible= */ false, /* isWarning= */ false);
        assertNotNull(notification);
        assertEquals(
                mContext.getString(
                        R.string.actor_notification_body_working_with_step_info,
                        "Test Task",
                        "Step 1"),
                notification.extras.getString(Notification.EXTRA_TEXT));

        // Step text changes during ACTING state and step progress update is triggered.
        when(mTask.getCurrentActionName()).thenReturn("Step 2");
        mNotificationService.updateNotificationForStepProgress(taskId);

        // Notification is updated, not skipped.
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());

        NotificationWrapper wrapper =
                mNotificationService.getCachedNotificationWrapperForTesting(taskId);
        assertNotNull(wrapper);
        assertTrue(
                "Notification should be posted silently on step text update", wrapper.isSilent());
        assertEquals(
                mContext.getString(
                        R.string.actor_notification_body_working_with_step_info,
                        "Test Task",
                        "Step 2"),
                wrapper.getNotification().extras.getString(Notification.EXTRA_TEXT));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ACTOR_STEP_PROGRESS_NOTIFICATION)
    public void testUpdateNotificationForTask_StepProgressDisabled_OmitsStepText() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mTask.getCurrentActionName()).thenReturn("Step 1");
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);

        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ false);

        Notification notification =
                mNotificationService.getCachedNotification(
                        taskId, /* isTabVisible= */ false, /* isWarning= */ false);
        assertNotNull(notification);
        assertEquals(
                mContext.getString(R.string.actor_notification_body_working, "Test Task"),
                notification.extras.getString(Notification.EXTRA_TEXT));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ACTOR_STEP_PROGRESS_NOTIFICATION)
    public void testUpdateNotificationForTask_PausedTask_DoesNotReadCurrentActionName() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);

        mNotificationService.updateNotificationForTask(
                taskId,
                ActorTaskState.PAUSED_BY_USER,
                /* isTabVisible= */ false,
                /* isWarning= */ false);

        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());
        verify(mTask, never()).getCurrentActionName();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ACTOR_STEP_PROGRESS_NOTIFICATION)
    public void testUpdateNotificationForStepProgress_UnchangedStep_DoesNotRepost() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mTask.getState()).thenReturn(ActorTaskState.ACTING);
        when(mTask.getCurrentActionName()).thenReturn("Step 1");
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);
        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ false);
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());
        NotificationWrapper posted =
                mNotificationService.getCachedNotificationWrapperForTesting(taskId);
        assertNotNull(posted);

        mNotificationService.updateNotificationForStepProgress(taskId);

        assertEquals(0, mMockNotificationManager.getMutationCountAndDecrement());
        assertSame(posted, mNotificationService.getCachedNotificationWrapperForTesting(taskId));
    }

    @Test
    public void testUpdateNotificationForTask_SameStateNewTab_RebuildsAlertOnce() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mTask.getTargetTabId()).thenReturn(10);
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);
        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ false);
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());
        NotificationWrapper first =
                mNotificationService.getCachedNotificationWrapperForTesting(taskId);
        assertNotNull(first);
        assertFalse(first.isSilent());
        assertEquals(0, first.getNotification().flags & Notification.FLAG_ONLY_ALERT_ONCE);

        when(mTask.getTargetTabId()).thenReturn(11);
        clearInvocations(mServiceController);
        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ false);

        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());
        verify(mServiceController, atLeastOnce())
                .createTrustedBringTabToFrontIntent(eq(taskId), eq(11), any(), anyInt(), anyInt());
        Notification rebuilt = findNotification(/* tag= */ null, taskId);
        assertNotNull(rebuilt);
        assertTrue(
                "A rebuild in the same state must not alert again",
                (rebuilt.flags & Notification.FLAG_ONLY_ALERT_ONCE) != 0);
    }

    @Test
    public void testResendWorkingNotificationLoudly_RunningTask_PostsLoudNotification() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mTask.getState()).thenReturn(ActorTaskState.ACTING);
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);

        // Initial silent notification while in foreground.
        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ true, /* isWarning= */ false);
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());
        NotificationWrapper silentWrapper =
                mNotificationService.getCachedNotificationWrapperForTesting(taskId);
        assertNotNull(silentWrapper);
        assertTrue(silentWrapper.isSilent());

        // Resend notification loudly (e.g. user leaves Chrome to background or enters PiP).
        mNotificationService.resendWorkingNotificationLoudly(taskId);
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());
        NotificationWrapper loudWrapper =
                mNotificationService.getCachedNotificationWrapperForTesting(taskId);
        assertNotNull(loudWrapper);
        assertFalse(loudWrapper.isSilent());
    }

    @Test
    public void testResendWorkingNotificationLoudly_PausedTask_DoesNotNotify() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mTask.getState()).thenReturn(ActorTaskState.PAUSED_BY_USER);
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);

        // Initial silent notification while in foreground for paused task.
        mNotificationService.updateNotificationForTask(
                taskId,
                ActorTaskState.PAUSED_BY_USER,
                /* isTabVisible= */ true,
                /* isWarning= */ false);
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());

        // Attempting to resend working notification loudly for paused task does not notify.
        mNotificationService.resendWorkingNotificationLoudly(taskId);
        assertEquals(0, mMockNotificationManager.getMutationCountAndDecrement());
    }

    @Test
    public void testMaybeDismissNotificationFromIntent_CompletedTask_DismissesNotification() {
        int taskId = 101;
        int state = ActorTaskState.FINISHED;

        ActorTask mockTask = mock(ActorTask.class);
        when(mockTask.getState()).thenReturn(state);
        when(mKeyedService.getTask(taskId)).thenReturn(mockTask);

        Profile mockProfile = mock(Profile.class);
        Profile mockOriginalProfile = mock(Profile.class);
        when(mockProfile.getOriginalProfile()).thenReturn(mockOriginalProfile);
        ActorKeyedServiceFactory.setForTesting(mKeyedService);

        Intent intent = new Intent();
        intent.setPackage(ContextUtils.getApplicationContext().getPackageName());
        IntentUtils.addTrustedIntentExtras(intent);
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, taskId);
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_STATE, state);
        intent.putExtra(
                NotificationConstants.EXTRA_ACTOR_ROUTING_SOURCE,
                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION);

        mMockNotificationManager.notify(taskId, new Notification());
        assertEquals(1, mMockNotificationManager.getNotifications().size());

        ActorNotificationService.maybeDismissNotificationFromIntent(intent, mockProfile);

        assertTrue(
                "Completed task notification should be cancelled on intent receipt",
                mMockNotificationManager.getNotifications().isEmpty());
    }

    @Test
    public void testMaybeDismissNotificationFromIntent_FallbackToIntentState() {
        int taskId = 102;
        int state = ActorTaskState.FAILED;

        // Service does not have the task in memory, uses intent state.
        when(mKeyedService.getTask(taskId)).thenReturn(null);

        Intent intent = new Intent();
        intent.setPackage(ContextUtils.getApplicationContext().getPackageName());
        IntentUtils.addTrustedIntentExtras(intent);
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, taskId);
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_STATE, state);
        intent.putExtra(
                NotificationConstants.EXTRA_ACTOR_ROUTING_SOURCE,
                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION);

        mMockNotificationManager.notify(taskId, new Notification());
        assertEquals(1, mMockNotificationManager.getNotifications().size());

        ActorNotificationService.maybeDismissNotificationFromIntent(intent, null);

        assertTrue(
                "Stopped task notification should be cancelled on intent receipt",
                mMockNotificationManager.getNotifications().isEmpty());
    }

    @Test
    public void
            testMaybeDismissNotificationFromIntent_CancelledTaskRemoved_DismissesNotification() {
        int taskId = 104;
        int state = ActorTaskState.CANCELLED;
        when(mKeyedService.getTask(taskId)).thenReturn(null);
        Profile mockProfile = mock(Profile.class);
        when(mockProfile.getOriginalProfile()).thenReturn(mock(Profile.class));
        ActorKeyedServiceFactory.setForTesting(mKeyedService);

        Intent intent = new Intent();
        intent.setPackage(ContextUtils.getApplicationContext().getPackageName());
        IntentUtils.addTrustedIntentExtras(intent);
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, taskId);
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_STATE, state);
        intent.putExtra(
                NotificationConstants.EXTRA_ACTOR_ROUTING_SOURCE,
                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION);
        mMockNotificationManager.notify(taskId, new Notification());

        ActorNotificationService.maybeDismissNotificationFromIntent(intent, mockProfile);

        assertTrue(
                "Cancelled task notification should be cancelled on intent receipt",
                mMockNotificationManager.getNotifications().isEmpty());
    }

    @Test
    public void testMaybeDismissNotificationFromIntent_ActiveTask_DoesNotDismissNotification() {
        int taskId = 103;
        int state = ActorTaskState.ACTING;

        ActorTask mockTask = mock(ActorTask.class);
        when(mockTask.getState()).thenReturn(state);
        when(mKeyedService.getTask(taskId)).thenReturn(mockTask);

        Profile mockProfile = mock(Profile.class);
        Profile mockOriginalProfile = mock(Profile.class);
        when(mockProfile.getOriginalProfile()).thenReturn(mockOriginalProfile);
        ActorKeyedServiceFactory.setForTesting(mKeyedService);

        Intent intent = new Intent();
        intent.setPackage(ContextUtils.getApplicationContext().getPackageName());
        IntentUtils.addTrustedIntentExtras(intent);
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, taskId);
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_STATE, state);
        intent.putExtra(
                NotificationConstants.EXTRA_ACTOR_ROUTING_SOURCE,
                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION);

        mMockNotificationManager.notify(taskId, new Notification());
        assertEquals(1, mMockNotificationManager.getNotifications().size());

        ActorNotificationService.maybeDismissNotificationFromIntent(intent, mockProfile);

        assertEquals(
                "Active task notification should not be cancelled on intent receipt",
                1,
                mMockNotificationManager.getNotifications().size());
    }

    @Test
    public void testMaybeDismissNotificationFromIntent_CancelsPendingDemoteRunnable() {
        int taskId = 104;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Finished Task");
        when(mTask.getState()).thenReturn(ActorTaskState.FINISHED);
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);

        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.FINISHED, /* isTabVisible= */ false, /* isWarning= */ false);

        assertTrue(mNotificationService.hasPendingDemotionForTesting(taskId));
        assertEquals(1, mMockNotificationManager.getNotifications().size());

        Intent intent = new Intent();
        intent.setPackage(ContextUtils.getApplicationContext().getPackageName());
        IntentUtils.addTrustedIntentExtras(intent);
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, taskId);
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_STATE, ActorTaskState.FINISHED);
        intent.putExtra(
                NotificationConstants.EXTRA_ACTOR_ROUTING_SOURCE,
                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION);

        ActorNotificationService.maybeDismissNotificationFromIntent(intent, null);

        assertTrue(mMockNotificationManager.getNotifications().isEmpty());
        assertFalse(mNotificationService.hasPendingDemotionForTesting(taskId));

        // Run delayed tasks; demoteRunnable was cancelled so it should not execute or re-post.
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        assertTrue(
                "Demotion runnable should not re-post notification after dismissal",
                mMockNotificationManager.getNotifications().isEmpty());
    }

    @Test
    public void testIndividualTaskDemotion_DemotesBasedOnPerNotificationTimer() {
        int taskId1 = 1;
        int taskId2 = 2;
        ActorTask task1 = mock(ActorTask.class);
        when(task1.getId()).thenReturn(taskId1);
        when(task1.getTitle()).thenReturn("Task 1");
        when(task1.getState()).thenReturn(ActorTaskState.FINISHED);
        when(mKeyedService.getTask(taskId1)).thenReturn(task1);

        ActorTask task2 = mock(ActorTask.class);
        when(task2.getId()).thenReturn(taskId2);
        when(task2.getTitle()).thenReturn("Task 2");
        when(task2.getState()).thenReturn(ActorTaskState.FAILED);
        when(mKeyedService.getTask(taskId2)).thenReturn(task2);

        // Task 1 finishes at t=0.
        mNotificationService.updateNotificationForTask(
                taskId1,
                ActorTaskState.FINISHED,
                /* isTabVisible= */ false,
                /* isWarning= */ false);

        // Advance by 20s.
        ShadowLooper.idleMainLooper(20, TimeUnit.SECONDS);

        // Task 2 finishes at t=20.
        mNotificationService.updateNotificationForTask(
                taskId2, ActorTaskState.FAILED, /* isTabVisible= */ false, /* isWarning= */ false);

        assertTrue(mNotificationService.hasPendingDemotions());
        assertFalse(mNotificationService.hasPendingDemotionForTesting(taskId1));
        assertTrue(mNotificationService.hasPendingDemotionForTesting(taskId2));

        // Advance by 10s (now t=30s from task 1, 10s from task 2).
        ShadowLooper.idleMainLooper(10, TimeUnit.SECONDS);

        // Task 1 should be demoted, Task 2 should still be pending demotion.
        assertFalse(mNotificationService.hasPendingDemotionForTesting(taskId1));
        assertTrue(mNotificationService.hasPendingDemotionForTesting(taskId2));
        assertTrue(mNotificationService.hasPendingDemotions());

        Notification demoted1 =
                mNotificationService.getCachedNotification(
                        taskId1, /* isTabVisible= */ false, /* isWarning= */ false);
        assertNotNull(demoted1);
        assertFalse((demoted1.flags & Notification.FLAG_ONGOING_EVENT) != 0);

        Notification stillLive2 =
                mNotificationService.getCachedNotification(
                        taskId2, /* isTabVisible= */ false, /* isWarning= */ false);
        assertNotNull(stillLive2);
        assertTrue((stillLive2.flags & Notification.FLAG_ONGOING_EVENT) != 0);

        // Advance by another 20s (now t=50s from task 1, 30s from task 2).
        ShadowLooper.idleMainLooper(20, TimeUnit.SECONDS);

        // Now Task 2 should also be demoted.
        assertFalse(mNotificationService.hasPendingDemotionForTesting(taskId2));
        assertFalse(mNotificationService.hasPendingDemotions());

        Notification demoted2 =
                mNotificationService.getCachedNotification(
                        taskId2, /* isTabVisible= */ false, /* isWarning= */ false);
        assertNotNull(demoted2);
        assertFalse((demoted2.flags & Notification.FLAG_ONGOING_EVENT) != 0);
    }

    @Test
    public void testDemoteToNonLiveNotification_CallsMaybeStopServiceNowBeforeNotify() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mTask.getState()).thenReturn(ActorTaskState.FINISHED);
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);

        ActorForegroundServiceManager fgsManager = mock(ActorForegroundServiceManager.class);
        ActorForegroundServiceManager.setInstanceForTesting(fgsManager);

        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.FINISHED, /* isTabVisible= */ false, /* isWarning= */ false);
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());

        AtomicBoolean notifiedDuringMaybeStop = new AtomicBoolean(false);
        doAnswer(
                        invocation -> {
                            // At the moment maybeStopServiceNow is called, nonLiveWrapper
                            // should NOT yet be notified.
                            notifiedDuringMaybeStop.set(
                                    mMockNotificationManager
                                            .getNotifications()
                                            .get(0)
                                            .notification
                                            .extras
                                            .getBoolean(
                                                    ActorNotificationFactory
                                                            .EXTRA_REQUEST_PROMOTED_ONGOING,
                                                    false));
                            return null;
                        })
                .when(fgsManager)
                .maybeStopServiceNow();

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(fgsManager).maybeStopServiceNow();
        assertTrue(
                "When maybeStopServiceNow was called, previous ongoing notification should"
                        + " still be in manager",
                notifiedDuringMaybeStop.get());
        Notification demoted =
                mNotificationService.getCachedNotification(
                        taskId, /* isTabVisible= */ false, /* isWarning= */ false);
        assertNotNull(demoted);
        assertFalse(
                "After demotion, notification should not request promoted ongoing",
                demoted.extras.getBoolean(ActorNotificationFactory.EXTRA_REQUEST_PROMOTED_ONGOING));
    }

    @Test
    public void testDemoteNow_DoesNotCallMaybeStopServiceNow() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mTask.getState()).thenReturn(ActorTaskState.FINISHED);
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);

        ActorForegroundServiceManager fgsManager = mock(ActorForegroundServiceManager.class);
        ActorForegroundServiceManager.setInstanceForTesting(fgsManager);

        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.FINISHED, /* isTabVisible= */ false, /* isWarning= */ false);
        assertTrue(mNotificationService.hasPendingDemotionForTesting(taskId));

        mNotificationService.demoteNow(taskId);

        assertFalse(mNotificationService.hasPendingDemotionForTesting(taskId));
        verify(fgsManager, never()).maybeStopServiceNow();
        Notification demoted =
                mNotificationService.getCachedNotification(
                        taskId, /* isTabVisible= */ false, /* isWarning= */ false);
        assertNotNull(demoted);
        assertFalse(
                "After demoteNow, notification should not request promoted ongoing",
                demoted.extras.getBoolean(ActorNotificationFactory.EXTRA_REQUEST_PROMOTED_ONGOING));
    }

    @Test
    public void testRepostNotification_UnpinnedTask_PostsUnderTag() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Active Task");
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);
        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ false);
        mMockNotificationManager.cancel(taskId);

        mNotificationService.onNotificationUnpinned(taskId);
        mNotificationService.repostNotification(taskId, /* isWarning= */ false);

        assertNull(findNotification(/* tag= */ null, taskId));
        assertNotNull(findNotification(ActorNotificationService.UNPINNED_NOTIFICATION_TAG, taskId));
    }

    @Test
    public void testRepostNotification_UnpinnedTask_SurvivesCancelOfPinnedKey() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Active Task");
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);
        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ false);

        mNotificationService.onNotificationUnpinned(taskId);
        mNotificationService.repostNotification(taskId, /* isWarning= */ false);
        // Android cancels the previously pinned (null tag, task ID) key after the pin moves.
        mMockNotificationManager.cancel(/* tag= */ null, taskId);

        assertEquals(1, mMockNotificationManager.getNotifications().size());
        assertNotNull(findNotification(ActorNotificationService.UNPINNED_NOTIFICATION_TAG, taskId));
    }

    @Test
    public void testRepostNotification_LoudCachedNotification_RepostsSilently() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);
        mNotificationService.updateNotificationForTask(
                taskId,
                ActorTaskState.WAITING_ON_USER,
                /* isTabVisible= */ false,
                /* isWarning= */ false);

        mNotificationService.onNotificationUnpinned(taskId);
        mNotificationService.repostNotification(taskId, /* isWarning= */ false);

        Notification reposted =
                findNotification(ActorNotificationService.UNPINNED_NOTIFICATION_TAG, taskId);
        assertNotNull(reposted);
        assertEquals(Notification.GROUP_ALERT_SUMMARY, reposted.getGroupAlertBehavior());
    }

    @Test
    public void testRepostNotification_Warning_ShowsWarningContent() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);
        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ false);

        mNotificationService.onNotificationUnpinned(taskId);
        mNotificationService.repostNotification(taskId, /* isWarning= */ true);

        Notification reposted =
                findNotification(ActorNotificationService.UNPINNED_NOTIFICATION_TAG, taskId);
        assertNotNull(reposted);
        assertEquals(
                mContext.getString(R.string.actor_notification_title_will_stop_task),
                reposted.extras.getString(Notification.EXTRA_TITLE));
    }

    @Test
    public void testRepostNotification_NotWarning_CachedWarning_ShowsNormalContent() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);
        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ true);

        mNotificationService.onNotificationUnpinned(taskId);
        mNotificationService.repostNotification(taskId, /* isWarning= */ false);

        Notification reposted =
                findNotification(ActorNotificationService.UNPINNED_NOTIFICATION_TAG, taskId);
        assertNotNull(reposted);
        assertNotEquals(
                mContext.getString(R.string.actor_notification_title_will_stop_task),
                reposted.extras.getString(Notification.EXTRA_TITLE));
    }

    @Test
    public void testRepostNotification_WarningChange_UpdatesCachedNotification() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);
        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ false);
        mNotificationService.onNotificationUnpinned(taskId);
        while (mMockNotificationManager.getMutationCountAndDecrement() > 0) {}

        mNotificationService.repostNotification(taskId, /* isWarning= */ true);

        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());
        assertEquals(0, mMockNotificationManager.getMutationCountAndDecrement());
        assertNull(findNotification(/* tag= */ null, taskId));
        NotificationWrapper cachedWrapper =
                mNotificationService.getCachedNotificationWrapperForTesting(taskId);
        assertNotNull(cachedWrapper);
        Notification cached = cachedWrapper.getNotification();
        assertNotNull(cached);
        assertEquals(
                mContext.getString(R.string.actor_notification_title_will_stop_task),
                cached.extras.getString(Notification.EXTRA_TITLE));
        assertEquals(
                mContext.getString(R.string.actor_notification_live_status_review),
                cached.extras.getCharSequence(ActorNotificationFactory.EXTRA_SHORT_CRITICAL_TEXT));
        assertSame(
                cached,
                mNotificationService.getCachedNotification(
                        taskId, /* isTabVisible= */ false, /* isWarning= */ true));

        // The repost already recorded the warning reported by the foreground service.
        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ true);

        assertSame(
                cachedWrapper, mNotificationService.getCachedNotificationWrapperForTesting(taskId));
    }

    @Test
    public void testDemoteNow_UnpinnedTask_DemotesUnderTag() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mTask.getState()).thenReturn(ActorTaskState.FINISHED);
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);
        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.FINISHED, /* isTabVisible= */ false, /* isWarning= */ false);

        mNotificationService.onNotificationUnpinned(taskId);
        mNotificationService.demoteNow(taskId);

        assertNull(findNotification(/* tag= */ null, taskId));
        Notification demoted =
                findNotification(ActorNotificationService.UNPINNED_NOTIFICATION_TAG, taskId);
        assertNotNull(demoted);
        assertFalse(
                demoted.extras.getBoolean(ActorNotificationFactory.EXTRA_REQUEST_PROMOTED_ONGOING));
        assertEquals(0, demoted.flags & Notification.FLAG_ONGOING_EVENT);
    }

    @Test
    public void testUpdateNotificationForTask_UnpinnedTask_KeepsTagUntilPinned() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Active Task");
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);
        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ false);
        mNotificationService.onNotificationUnpinned(taskId);
        mNotificationService.repostNotification(taskId, /* isWarning= */ false);

        mNotificationService.updateNotificationForTask(
                taskId,
                ActorTaskState.WAITING_ON_USER,
                /* isTabVisible= */ true,
                /* isWarning= */ false);

        assertNull(findNotification(/* tag= */ null, taskId));
        assertNotNull(findNotification(ActorNotificationService.UNPINNED_NOTIFICATION_TAG, taskId));

        mNotificationService.onNotificationPinned(taskId);
        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ true, /* isWarning= */ false);

        assertNull(findNotification(ActorNotificationService.UNPINNED_NOTIFICATION_TAG, taskId));
        assertNotNull(findNotification(/* tag= */ null, taskId));
    }

    @Test
    public void testUpdateNotificationForTask_TaskGone_CancelsBothKeys() {
        int taskId = 1;
        mMockNotificationManager.notify(/* tag= */ null, taskId, new Notification());
        mMockNotificationManager.notify(
                ActorNotificationService.UNPINNED_NOTIFICATION_TAG, taskId, new Notification());

        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ false);

        assertTrue(mMockNotificationManager.getNotifications().isEmpty());
    }

    @Test
    public void testMaybeDismissNotificationFromIntent_CancelsBothKeys() {
        int taskId = 1;
        mMockNotificationManager.notify(/* tag= */ null, taskId, new Notification());
        mMockNotificationManager.notify(
                ActorNotificationService.UNPINNED_NOTIFICATION_TAG, taskId, new Notification());
        Intent intent = new Intent();
        intent.setPackage(ContextUtils.getApplicationContext().getPackageName());
        IntentUtils.addTrustedIntentExtras(intent);
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, taskId);
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_STATE, ActorTaskState.FINISHED);
        intent.putExtra(
                NotificationConstants.EXTRA_ACTOR_ROUTING_SOURCE,
                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION);

        ActorNotificationService.maybeDismissNotificationFromIntent(intent, null);

        assertTrue(mMockNotificationManager.getNotifications().isEmpty());
    }

    @Test
    public void testClearAll_ForgetsTagWithoutCancelling() {
        int taskId = 1;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Active Task");
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);
        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ false);
        mNotificationService.onNotificationUnpinned(taskId);
        mNotificationService.repostNotification(taskId, /* isWarning= */ false);

        mNotificationService.clearAll();

        assertNotNull(findNotification(ActorNotificationService.UNPINNED_NOTIFICATION_TAG, taskId));
        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ true, /* isWarning= */ false);
        assertNotNull(findNotification(/* tag= */ null, taskId));
    }

    @Test
    public void testMaybeDismissNotificationFromIntent_CallsServiceBeforeCancel() {
        int taskId = 105;
        ActorForegroundServiceManager mockManager = mock(ActorForegroundServiceManager.class);
        ActorForegroundServiceManager.setInstanceForTesting(mockManager);

        MockNotificationManagerProxy spyNotificationManager = spy(mMockNotificationManager);
        BaseNotificationManagerProxyFactory.setInstanceForTesting(spyNotificationManager);

        Intent intent = new Intent();
        intent.setPackage(ContextUtils.getApplicationContext().getPackageName());
        IntentUtils.addTrustedIntentExtras(intent);
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, taskId);
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_STATE, ActorTaskState.FINISHED);
        intent.putExtra(
                NotificationConstants.EXTRA_ACTOR_ROUTING_SOURCE,
                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION);

        ActorNotificationService.maybeDismissNotificationFromIntent(intent, null);

        InOrder inOrder = inOrder(mockManager, spyNotificationManager);
        inOrder.verify(mockManager).onNotificationDismissed(taskId);
        inOrder.verify(spyNotificationManager).cancel(taskId);
        inOrder.verify(spyNotificationManager)
                .cancel(ActorNotificationService.UNPINNED_NOTIFICATION_TAG, taskId);
    }

    @Test
    public void testMaybeDismissNotificationFromIntent_NonNotificationSource_DoesNotDismiss() {
        int taskId = 106;
        mMockNotificationManager.notify(taskId, new Notification());

        Intent externalTriggerIntent = new Intent();
        externalTriggerIntent.setPackage(ContextUtils.getApplicationContext().getPackageName());
        IntentUtils.addTrustedIntentExtras(externalTriggerIntent);
        externalTriggerIntent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, taskId);
        externalTriggerIntent.putExtra(
                NotificationConstants.EXTRA_ACTOR_TASK_STATE, ActorTaskState.FINISHED);
        externalTriggerIntent.putExtra(
                NotificationConstants.EXTRA_ACTOR_ROUTING_SOURCE,
                ActorForegroundServiceController.ActorRoutingSource.EXTERNAL_TRIGGER);

        Intent missingSourceIntent = new Intent();
        missingSourceIntent.setPackage(ContextUtils.getApplicationContext().getPackageName());
        IntentUtils.addTrustedIntentExtras(missingSourceIntent);
        missingSourceIntent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, taskId);
        missingSourceIntent.putExtra(
                NotificationConstants.EXTRA_ACTOR_TASK_STATE, ActorTaskState.FINISHED);

        ActorNotificationService.maybeDismissNotificationFromIntent(externalTriggerIntent, null);
        ActorNotificationService.maybeDismissNotificationFromIntent(missingSourceIntent, null);

        assertEquals(
                "Non-notification intents must not dismiss the task notification",
                1,
                mMockNotificationManager.getNotifications().size());
    }

    @Test
    public void testMaybeDismissNotificationFromIntent_UntrustedIntent_DoesNotDismiss() {
        int taskId = 107;
        mMockNotificationManager.notify(taskId, new Notification());

        Intent untrustedIntent = new Intent();
        untrustedIntent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, taskId);
        untrustedIntent.putExtra(
                NotificationConstants.EXTRA_ACTOR_TASK_STATE, ActorTaskState.FINISHED);
        untrustedIntent.putExtra(
                NotificationConstants.EXTRA_ACTOR_ROUTING_SOURCE,
                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION);

        ActorNotificationService.maybeDismissNotificationFromIntent(untrustedIntent, null);

        assertEquals(
                "Untrusted intents must not dismiss the task notification",
                1,
                mMockNotificationManager.getNotifications().size());
    }

    /**
     * Once a task completes, its native counterpart is destroyed and {@link ActorTask#getState()}
     * can no longer read a live state. The service must fall back to the last state it observed
     * rather than whatever the orphaned task reports, otherwise a completed task looks like it is
     * running again and the live notification never gets demoted.
     */
    @Test
    public void testDemotion_TaskStateUnreadableAfterCompletion_StillDemotes() {
        int taskId = 42;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mTask.getState()).thenReturn(ActorTaskState.FINISHED);
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);

        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.FINISHED, /* isTabVisible= */ false, /* isWarning= */ false);
        assertTrue(mNotificationService.hasPendingDemotionForTesting(taskId));

        // Native task is torn down; an orphaned ActorTask used to report CREATED, which
        // ActorUtils#isRunningState treats as still running.
        when(mTask.getState()).thenReturn(ActorTaskState.CREATED);

        // Re-pinning the foreground service reads the state back. This must not resurrect the
        // task as running.
        mNotificationService.getCachedNotification(
                taskId, /* isTabVisible= */ false, /* isWarning= */ false);

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        assertFalse(mNotificationService.hasPendingDemotionForTesting(taskId));

        Notification demoted =
                mNotificationService.getCachedNotification(
                        taskId, /* isTabVisible= */ false, /* isWarning= */ false);
        assertNotNull(demoted);
        assertFalse(
                "Completed task should not be rebuilt as an ongoing notification",
                (demoted.flags & Notification.FLAG_ONGOING_EVENT) != 0);
        assertFalse(
                "Completed task should not be re-promoted as a live notification",
                demoted.extras.getBoolean(ActorNotificationFactory.EXTRA_REQUEST_PROMOTED_ONGOING));
    }

    /**
     * With more than one task in flight, the finished task's state is never re-read while its
     * native object is still alive, because the update queue reads whichever task is still active.
     * An orphaned ActorTask is therefore stuck reporting whatever it last saw - a running state -
     * so the service has to rely on the state it observed rather than asking the task.
     */
    @Test
    public void testDemotion_SecondTaskStillRunning_StillDemotesFinishedTask() {
        int finishedTaskId = 45;
        int runningTaskId = 46;
        ActorTask finishedTask = mock(ActorTask.class);
        when(finishedTask.getId()).thenReturn(finishedTaskId);
        when(finishedTask.getTitle()).thenReturn("Finished Task");
        when(finishedTask.getState()).thenReturn(ActorTaskState.ACTING);
        when(mKeyedService.getTask(finishedTaskId)).thenReturn(finishedTask);

        ActorTask runningTask = mock(ActorTask.class);
        when(runningTask.getId()).thenReturn(runningTaskId);
        when(runningTask.getTitle()).thenReturn("Running Task");
        when(runningTask.getState()).thenReturn(ActorTaskState.ACTING);
        when(mKeyedService.getTask(runningTaskId)).thenReturn(runningTask);

        // Both tasks are running and both notifications are live.
        mNotificationService.updateNotificationForTask(
                finishedTaskId,
                ActorTaskState.ACTING,
                /* isTabVisible= */ false,
                /* isWarning= */ false);
        mNotificationService.updateNotificationForTask(
                runningTaskId,
                ActorTaskState.ACTING,
                /* isTabVisible= */ false,
                /* isWarning= */ false);

        // The first task finishes. The second keeps running, so nothing re-reads the first task's
        // state before its native object goes away, leaving it frozen at ACTING.
        mNotificationService.updateNotificationForTask(
                finishedTaskId,
                ActorTaskState.FINISHED,
                /* isTabVisible= */ false,
                /* isWarning= */ false);
        assertTrue(mNotificationService.hasPendingDemotionForTesting(finishedTaskId));

        // Re-pinning the foreground service reads the finished task back.
        mNotificationService.getCachedNotification(
                finishedTaskId, /* isTabVisible= */ false, /* isWarning= */ false);

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        Notification demoted =
                mNotificationService.getCachedNotification(
                        finishedTaskId, /* isTabVisible= */ false, /* isWarning= */ false);
        assertNotNull(demoted);
        assertFalse(
                "A finished task must still demote while another task is running",
                (demoted.flags & Notification.FLAG_ONGOING_EVENT) != 0);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ACTOR_STEP_PROGRESS_NOTIFICATION)
    public void testStepProgress_StateUnreadableAfterCompletion_DoesNotRebuild() {
        int taskId = 44;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mTask.getState()).thenReturn(ActorTaskState.FINISHED);
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);

        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.FINISHED, /* isTabVisible= */ false, /* isWarning= */ false);
        mMockNotificationManager.getMutationCountAndDecrement();

        when(mTask.getState()).thenReturn(ActorTaskState.CREATED);
        mNotificationService.updateNotificationForStepProgress(taskId);

        assertEquals(
                "A late step progress update must not revive a finished task's notification",
                0,
                mMockNotificationManager.getMutationCountAndDecrement());
    }

    @Test
    public void testCreatedToActingTransition_RebuildsAndAlertsOnce() {
        int taskId = 55;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);
        when(mServiceController.createTrustedBringTabToFrontIntent(
                        eq(taskId), anyInt(), any(), anyInt(), anyInt()))
                .thenReturn(new Intent());

        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.CREATED, /* isTabVisible= */ false, /* isWarning= */ false);
        verify(mServiceController, org.mockito.Mockito.times(1))
                .createTrustedBringTabToFrontIntent(
                        eq(taskId), anyInt(), any(), anyInt(), anyInt());
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());
        assertAlerts(mNotificationService.getCachedNotificationWrapperForTesting(taskId));

        // Transitioning from CREATED to ACTING must rebuild the notification so its PendingIntent
        // extras pick up the newly provisioned target tab ID and Glic conversation ID. The CREATED
        // notification already alerted, so the rebuilt one does not alert again.
        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ false);
        verify(mServiceController, org.mockito.Mockito.times(2))
                .createTrustedBringTabToFrontIntent(
                        eq(taskId), anyInt(), any(), anyInt(), anyInt());
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());
        NotificationWrapper acting =
                mNotificationService.getCachedNotificationWrapperForTesting(taskId);
        assertNotNull(acting);
        assertTrue((acting.getNotification().flags & Notification.FLAG_ONLY_ALERT_ONCE) != 0);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ACTOR_STEP_PROGRESS_NOTIFICATION)
    public void testTimeBetweenWorklogUpdates_SingleTask() {
        int taskId = 100;
        String histogram = ActorMetrics.ACTOR_NOTIFICATION_TIME_BETWEEN_WORKLOG_UPDATES;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mTask.getState()).thenReturn(ActorTaskState.ACTING);
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);

        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ false);

        // First worklog update: establishes baseline, no period recorded.
        when(mTask.getCurrentActionName()).thenReturn("Step 1");
        var watcher1 = HistogramWatcher.newBuilder().expectNoRecords(histogram).build();
        mNotificationService.updateNotificationForStepProgress(taskId);
        watcher1.assertExpected();

        // Second worklog update after 1500ms.
        ShadowSystemClock.advanceBy(1500, TimeUnit.MILLISECONDS);
        when(mTask.getCurrentActionName()).thenReturn("Step 2");
        var watcher2 = HistogramWatcher.newSingleRecordWatcher(histogram, 1500);
        mNotificationService.updateNotificationForStepProgress(taskId);
        watcher2.assertExpected();

        // Third worklog update after 2500ms.
        ShadowSystemClock.advanceBy(2500, TimeUnit.MILLISECONDS);
        when(mTask.getCurrentActionName()).thenReturn("Step 3");
        var watcher3 = HistogramWatcher.newSingleRecordWatcher(histogram, 2500);
        mNotificationService.updateNotificationForStepProgress(taskId);
        watcher3.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ACTOR_STEP_PROGRESS_NOTIFICATION)
    public void testTimeBetweenWorklogUpdates_MultipleTasks_Independent() {
        int taskId1 = 1;
        int taskId2 = 2;
        String histogram = ActorMetrics.ACTOR_NOTIFICATION_TIME_BETWEEN_WORKLOG_UPDATES;

        ActorTask task1 = mock(ActorTask.class);
        when(task1.getId()).thenReturn(taskId1);
        when(task1.getTitle()).thenReturn("Task 1");
        when(task1.getState()).thenReturn(ActorTaskState.ACTING);
        when(mKeyedService.getTask(taskId1)).thenReturn(task1);

        ActorTask task2 = mock(ActorTask.class);
        when(task2.getId()).thenReturn(taskId2);
        when(task2.getTitle()).thenReturn("Task 2");
        when(task2.getState()).thenReturn(ActorTaskState.ACTING);
        when(mKeyedService.getTask(taskId2)).thenReturn(task2);

        mNotificationService.updateNotificationForTask(
                taskId1, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ false);
        mNotificationService.updateNotificationForTask(
                taskId2, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ false);

        // Task 1 initial update at t=0.
        when(task1.getCurrentActionName()).thenReturn("Task 1 Step 1");
        mNotificationService.updateNotificationForStepProgress(taskId1);

        // Advance 500ms -> t=500.
        ShadowSystemClock.advanceBy(500, TimeUnit.MILLISECONDS);
        // Task 2 initial update at t=500.
        when(task2.getCurrentActionName()).thenReturn("Task 2 Step 1");
        mNotificationService.updateNotificationForStepProgress(taskId2);

        // Advance 1000ms -> t=1500.
        ShadowSystemClock.advanceBy(1000, TimeUnit.MILLISECONDS);
        // Task 1 second update: interval = 1500 - 0 = 1500ms.
        when(task1.getCurrentActionName()).thenReturn("Task 1 Step 2");
        var watcher1 = HistogramWatcher.newSingleRecordWatcher(histogram, 1500);
        mNotificationService.updateNotificationForStepProgress(taskId1);
        watcher1.assertExpected();

        // Advance 1200ms -> t=2700.
        ShadowSystemClock.advanceBy(1200, TimeUnit.MILLISECONDS);
        // Task 2 second update: interval = 2700 - 500 = 2200ms.
        when(task2.getCurrentActionName()).thenReturn("Task 2 Step 2");
        var watcher2 = HistogramWatcher.newSingleRecordWatcher(histogram, 2200);
        mNotificationService.updateNotificationForStepProgress(taskId2);
        watcher2.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ACTOR_STEP_PROGRESS_NOTIFICATION)
    public void testTimeBetweenWorklogUpdates_TaskCompletion_ResetsTracking() {
        int taskId = 42;
        String histogram = ActorMetrics.ACTOR_NOTIFICATION_TIME_BETWEEN_WORKLOG_UPDATES;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mTask.getState()).thenReturn(ActorTaskState.ACTING);
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);

        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ false);
        when(mTask.getCurrentActionName()).thenReturn("Step 1");
        mNotificationService.updateNotificationForStepProgress(taskId);

        ShadowSystemClock.advanceBy(1000, TimeUnit.MILLISECONDS);
        when(mTask.getCurrentActionName()).thenReturn("Step 2");
        var watcher1 = HistogramWatcher.newSingleRecordWatcher(histogram, 1000);
        mNotificationService.updateNotificationForStepProgress(taskId);
        watcher1.assertExpected();

        // Task completes: resets tracking for this task ID.
        when(mTask.getState()).thenReturn(ActorTaskState.FINISHED);
        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.FINISHED, /* isTabVisible= */ false, /* isWarning= */ false);

        // Advance clock and simulate task restarting or a new task with the same ID.
        ShadowSystemClock.advanceBy(5000, TimeUnit.MILLISECONDS);
        when(mTask.getState()).thenReturn(ActorTaskState.ACTING);
        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ false);

        // First update on the new task should establish a new baseline (no records emitted).
        when(mTask.getCurrentActionName()).thenReturn("New Task Step 1");
        var watcher2 = HistogramWatcher.newBuilder().expectNoRecords(histogram).build();
        mNotificationService.updateNotificationForStepProgress(taskId);
        watcher2.assertExpected();

        // Subsequent update should record interval relative to the new task baseline.
        ShadowSystemClock.advanceBy(800, TimeUnit.MILLISECONDS);
        when(mTask.getCurrentActionName()).thenReturn("New Task Step 2");
        var watcher3 = HistogramWatcher.newSingleRecordWatcher(histogram, 800);
        mNotificationService.updateNotificationForStepProgress(taskId);
        watcher3.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ACTOR_STEP_PROGRESS_NOTIFICATION)
    public void testTimeBetweenWorklogUpdates_Pause_ResetsTracking() {
        int taskId = 55;
        String histogram = ActorMetrics.ACTOR_NOTIFICATION_TIME_BETWEEN_WORKLOG_UPDATES;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mTask.getState()).thenReturn(ActorTaskState.ACTING);
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);

        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ false);
        when(mTask.getCurrentActionName()).thenReturn("Step 1");
        mNotificationService.updateNotificationForStepProgress(taskId);

        ShadowSystemClock.advanceBy(1200, TimeUnit.MILLISECONDS);
        when(mTask.getCurrentActionName()).thenReturn("Step 2");
        var watcher1 = HistogramWatcher.newSingleRecordWatcher(histogram, 1200);
        mNotificationService.updateNotificationForStepProgress(taskId);
        watcher1.assertExpected();

        // User pauses the task.
        when(mTask.getState()).thenReturn(ActorTaskState.PAUSED_BY_USER);
        mNotificationService.updateNotificationForTask(
                taskId,
                ActorTaskState.PAUSED_BY_USER,
                /* isTabVisible= */ false,
                /* isWarning= */ false);
        ShadowSystemClock.advanceBy(10000, TimeUnit.MILLISECONDS);

        // Task resumes acting.
        when(mTask.getState()).thenReturn(ActorTaskState.ACTING);
        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ false);

        // First worklog after resuming should establish a new baseline (no record).
        when(mTask.getCurrentActionName()).thenReturn("Step 3");
        var watcher2 = HistogramWatcher.newBuilder().expectNoRecords(histogram).build();
        mNotificationService.updateNotificationForStepProgress(taskId);
        watcher2.assertExpected();

        // Subsequent update records interval from resume baseline.
        ShadowSystemClock.advanceBy(900, TimeUnit.MILLISECONDS);
        when(mTask.getCurrentActionName()).thenReturn("Step 4");
        var watcher3 = HistogramWatcher.newSingleRecordWatcher(histogram, 900);
        mNotificationService.updateNotificationForStepProgress(taskId);
        watcher3.assertExpected();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ACTOR_STEP_PROGRESS_NOTIFICATION)
    public void testTimeBetweenWorklogUpdates_FeatureDisabled_DoesNotRecord() {
        int taskId = 66;
        String histogram = ActorMetrics.ACTOR_NOTIFICATION_TIME_BETWEEN_WORKLOG_UPDATES;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Test Task");
        when(mTask.getState()).thenReturn(ActorTaskState.ACTING);
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);

        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ false);

        var watcher = HistogramWatcher.newBuilder().expectNoRecords(histogram).build();
        mNotificationService.updateNotificationForStepProgress(taskId);
        ShadowSystemClock.advanceBy(1500, TimeUnit.MILLISECONDS);
        mNotificationService.updateNotificationForStepProgress(taskId);
        watcher.assertExpected();
    }

    @Test
    public void testDemotion_AfterClearNativePtr_PreservesTabIdOnRoutingIntent() {
        long nativeTaskPtr = 1234L;
        int taskId = 50;
        int expectedTabId = 99;
        ActorTaskJni.setInstanceForTesting(mActorTaskJni);
        when(mActorTaskJni.getState(nativeTaskPtr)).thenReturn(ActorTaskState.FINISHED);
        when(mActorTaskJni.getLastActuatedTabId(nativeTaskPtr)).thenReturn(expectedTabId);

        ActorTask realTask =
                new ActorTask(
                        nativeTaskPtr,
                        taskId,
                        "Test Task",
                        mProfile,
                        "conv-id-50",
                        /* isExperimentalTriggering= */ false);
        when(mKeyedService.getTask(taskId)).thenReturn(realTask);
        List<Intent> routingIntents = captureRoutingIntents();

        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.FINISHED, /* isTabVisible= */ false, /* isWarning= */ false);
        assertTrue(mNotificationService.hasPendingDemotionForTesting(taskId));
        assertEquals(
                expectedTabId, IntentHandler.getBringTabToFrontId(getLastIntent(routingIntents)));

        // Native ActorTask is destroyed on the next UI message-loop tick after task completion.
        realTask.clearNativePtr();
        when(mKeyedService.getTask(taskId)).thenReturn(null);
        clearInvocations(mKeyedService);
        routingIntents.clear();

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        verify(mKeyedService, never()).getTask(taskId);
        assertFalse(mNotificationService.hasPendingDemotionForTesting(taskId));
        Notification demoted = findNotification(/* tag= */ null, taskId);
        assertNotNull(demoted);
        assertNotNull(demoted.contentIntent);

        Intent demotedIntent = getLastIntent(routingIntents);
        assertEquals(
                "Demoted notification must route to the last actuated tab",
                expectedTabId,
                IntentHandler.getBringTabToFrontId(demotedIntent));
        assertEquals(
                ActorTaskState.FINISHED,
                demotedIntent.getIntExtra(
                        NotificationConstants.EXTRA_ACTOR_TASK_STATE, ActorTaskState.CREATED));
    }

    @Test
    public void testDemotion_AfterClearNativePtr_PreservesFallbackTabIdOnRoutingIntent() {
        long nativeTaskPtr = 1234L;
        int taskId = 51;
        int expectedFallbackTabId = 77;
        ActorTaskJni.setInstanceForTesting(mActorTaskJni);
        when(mActorTaskJni.getState(nativeTaskPtr)).thenReturn(ActorTaskState.FINISHED);
        when(mActorTaskJni.getLastActuatedTabId(nativeTaskPtr)).thenReturn(Tab.INVALID_TAB_ID);
        when(mActorTaskJni.getTabs(nativeTaskPtr)).thenReturn(new int[] {expectedFallbackTabId});

        ActorTask realTask =
                new ActorTask(
                        nativeTaskPtr,
                        taskId,
                        "Test Task",
                        mProfile,
                        "conv-id-51",
                        /* isExperimentalTriggering= */ false);
        when(mKeyedService.getTask(taskId)).thenReturn(realTask);
        List<Intent> routingIntents = captureRoutingIntents();

        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.FINISHED, /* isTabVisible= */ false, /* isWarning= */ false);
        assertTrue(mNotificationService.hasPendingDemotionForTesting(taskId));
        assertEquals(
                expectedFallbackTabId,
                IntentHandler.getBringTabToFrontId(getLastIntent(routingIntents)));

        // Native ActorTask is destroyed on the next UI message-loop tick after task completion.
        realTask.clearNativePtr();
        when(mKeyedService.getTask(taskId)).thenReturn(null);
        clearInvocations(mKeyedService);
        routingIntents.clear();

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        verify(mKeyedService, never()).getTask(taskId);
        assertFalse(mNotificationService.hasPendingDemotionForTesting(taskId));
        Notification demoted = findNotification(/* tag= */ null, taskId);
        assertNotNull(demoted);
        assertNotNull(demoted.contentIntent);

        Intent demotedIntent = getLastIntent(routingIntents);
        assertEquals(
                "Demoted notification must route to the fallback tab",
                expectedFallbackTabId,
                IntentHandler.getBringTabToFrontId(demotedIntent));
        assertEquals(
                ActorTaskState.FINISHED,
                demotedIntent.getIntExtra(
                        NotificationConstants.EXTRA_ACTOR_TASK_STATE, ActorTaskState.CREATED));
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ACTOR_LIVE_NOTIFICATION,
        ChromeFeatureList.ACTOR_NOTIFICATION_INTENT_ROUTING
    })
    public void testTapDemotedFailedNotification_AfterNativeTaskRemoval_RoutesAndDismisses() {
        int taskId = 53;
        long nativeTaskPtr = 5678L;
        ActorTaskJni.setInstanceForTesting(mActorTaskJni);
        when(mActorTaskJni.getState(nativeTaskPtr)).thenReturn(ActorTaskState.FAILED);
        when(mActorTaskJni.getLastActuatedTabId(nativeTaskPtr)).thenReturn(88);
        // The conversation ID is only known natively, so it must be latched while the native task
        // is still alive.
        when(mActorTaskJni.getGlicConversationId(nativeTaskPtr)).thenReturn("conv-id-53");
        ActorTask realTask =
                new ActorTask(
                        nativeTaskPtr,
                        /* id= */ taskId,
                        "Failed Task",
                        mProfile,
                        /* glicConversationId= */ null,
                        /* isExperimentalTriggering= */ false);

        List<Intent> createdIntents = captureRoutingIntents();
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        ActorKeyedServiceFactory.setForTesting(mKeyedService);
        when(mKeyedService.getTask(taskId)).thenReturn(realTask);

        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.FAILED, /* isTabVisible= */ false, /* isWarning= */ false);
        assertTrue(mNotificationService.hasPendingDemotionForTesting(taskId));

        realTask.clearNativePtr();
        when(mKeyedService.getTask(taskId)).thenReturn(null);
        createdIntents.clear();

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        assertFalse(mNotificationService.hasPendingDemotionForTesting(taskId));
        Notification demoted = findNotification(/* tag= */ null, taskId);
        assertNotNull(demoted);
        assertFalse(
                "Demoted notification should not be ongoing",
                (demoted.flags & Notification.FLAG_ONGOING_EVENT) != 0);
        assertNotNull(demoted.contentIntent);

        Intent demotedIntent = getLastIntent(createdIntents);
        assertTrue(IntentHandler.isActorBringToFrontIntent(demotedIntent));
        assertEquals(88, IntentHandler.getBringTabToFrontId(demotedIntent));
        assertEquals("conv-id-53", IntentHandler.getGlicConversationId(demotedIntent));
        assertEquals(
                taskId, demotedIntent.getIntExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, -1));
        assertEquals(
                ActorTaskState.FAILED,
                demotedIntent.getIntExtra(
                        NotificationConstants.EXTRA_ACTOR_TASK_STATE, ActorTaskState.CREATED));

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Actor.Notification.ClickTaskState", ActorTaskState.FAILED);
        ActorMetrics.maybeRecordMetricsFromIntent(demotedIntent, mProfile);
        ActorNotificationService.maybeDismissNotificationFromIntent(demotedIntent, mProfile);

        watcher.assertExpected();
        assertTrue(
                "Demoted terminal notification should be dismissed on tap",
                mMockNotificationManager.getNotifications().isEmpty());
        assertNull(mNotificationService.getCachedNotificationWrapperForTesting(taskId));
        assertNull(
                mNotificationService.getCachedNotification(
                        taskId, /* isTabVisible= */ false, /* isWarning= */ false));
    }

    @Test
    public void testIsExperimentalTriggeringForTask_TaskRemoved_ReturnsCachedValue() {
        assertNull(mNotificationService.isExperimentalTriggeringForTask(1));

        setUpTask(1, "Test Task", /* isExperimentalTriggering= */ true);
        updateTask(1, ActorTaskState.ACTING);

        when(mKeyedService.getTask(1)).thenReturn(null);
        assertEquals(Boolean.TRUE, mNotificationService.isExperimentalTriggeringForTask(1));
    }

    @Test
    public void testMultiTask_OlderTaskRemovedBeforeFinish_TakesLiveSlot() {
        setUpTask(1);
        setUpTask(2);
        updateTask(1, ActorTaskState.ACTING);
        updateTask(2, ActorTaskState.ACTING);

        when(mKeyedService.getTask(1)).thenReturn(null);
        updateTask(1, ActorTaskState.FINISHED);

        Notification finished = findNotification(/* tag= */ null, 1);
        assertNotNull(finished);
        assertTrue(
                finished.extras.getBoolean(
                        ActorNotificationFactory.EXTRA_REQUEST_PROMOTED_ONGOING));
        assertTrue(mNotificationService.hasPendingDemotionForTesting(1));
    }

    @Test
    public void testMultiTask_NewTaskTakesLiveSlot() {
        setUpTask(1);
        setUpTask(2);

        updateTask(1, ActorTaskState.ACTING);
        updateTask(2, ActorTaskState.ACTING);

        assertEquals(List.of(2), getPromotedTaskIds());
    }

    @Test
    public void testMultiTask_PauseOnOlderTaskTakesLiveSlot() {
        setUpTask(1);
        setUpTask(2);
        updateTask(1, ActorTaskState.ACTING);
        updateTask(2, ActorTaskState.ACTING);

        updateTask(1, ActorTaskState.PAUSED_BY_USER);

        assertEquals(List.of(1), getPromotedTaskIds());
        assertNotNull(findNotification(/* tag= */ null, 2));
    }

    @Test
    public void testMultiTask_SameCategoryUpdate_DoesNotTakeLiveSlot() {
        setUpTask(1);
        setUpTask(2);
        updateTask(1, ActorTaskState.ACTING);
        updateTask(2, ActorTaskState.ACTING);

        updateTask(1, ActorTaskState.REFLECTING);

        assertEquals(List.of(2), getPromotedTaskIds());
    }

    @Test
    public void testLiveHandoff_FromCompletedTask_DemotesItNow() {
        setUpTask(1);
        setUpTask(2);
        updateTask(2, ActorTaskState.ACTING);
        updateTask(1, ActorTaskState.FINISHED);
        assertTrue(mNotificationService.hasPendingDemotionForTesting(1));

        updateTask(2, ActorTaskState.PAUSED_BY_USER);

        assertFalse(mNotificationService.hasPendingDemotionForTesting(1));
        assertEquals(List.of(2), getPromotedTaskIds());
        assertEquals(
                0, findNotification(/* tag= */ null, 1).flags & Notification.FLAG_ONGOING_EVENT);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ACTOR_STEP_PROGRESS_NOTIFICATION)
    public void testMultiTask_StepProgress_DoesNotStealLiveStatus() {
        setUpTask(1);
        setUpTask(2);
        updateTask(1, ActorTaskState.ACTING);
        updateTask(2, ActorTaskState.ACTING);

        mNotificationService.updateNotificationForStepProgress(1);

        assertEquals(List.of(2), getPromotedTaskIds());
    }

    @Test
    public void testResendWorkingNotificationLoudly_MultipleRunningTasks_PreservesSingleLiveTask() {
        setUpTask(1);
        setUpTask(2);
        updateTask(1, ActorTaskState.ACTING);
        updateTask(2, ActorTaskState.ACTING);

        mNotificationService.resendWorkingNotificationLoudly(1);

        assertEquals(List.of(2), getPromotedTaskIds());
    }

    @Test
    public void testClearTaskData_LiveTask_PromotesNextTask() {
        setUpTask(1);
        setUpTask(2);
        updateTask(1, ActorTaskState.ACTING);
        updateTask(2, ActorTaskState.ACTING);

        mNotificationService.clearTaskData(2);
        mMockNotificationManager.cancel(2);

        assertEquals(List.of(1), getPromotedTaskIds());
    }

    @Test
    public void testRepostNotification_NonLiveTask_RepostsAsNonLive() {
        setUpTask(1);
        setUpTask(2);
        updateTask(1, ActorTaskState.ACTING);
        updateTask(2, ActorTaskState.ACTING);

        mNotificationService.onNotificationUnpinned(1);
        mNotificationService.repostNotification(1, /* isWarning= */ false);
        mMockNotificationManager.cancel(1);

        assertEquals(List.of(2), getPromotedTaskIds());
    }

    @Test
    public void testRepostNotification_AfterTaskRemovedFromKeyedService_RepostsFromSnapshot() {
        setUpTask(1);
        updateTask(1, ActorTaskState.ACTING);
        updateTask(1, ActorTaskState.FINISHED);

        mNotificationService.onNotificationUnpinned(1);
        when(mKeyedService.getTask(1)).thenReturn(null);
        clearInvocations(mKeyedService);
        mNotificationService.repostNotification(1, /* isWarning= */ false);

        verify(mKeyedService, never()).getTask(1);
        assertNotNull(findNotification(ActorNotificationService.UNPINNED_NOTIFICATION_TAG, 1));
    }

    @Test
    public void testRepostNotification_UnpinnedFinishedLiveTask_StaysLiveUntilDemotion() {
        setUpTask(1);
        setUpTask(2);
        updateTask(2, ActorTaskState.ACTING);
        updateTask(1, ActorTaskState.FINISHED);

        mNotificationService.onNotificationPinned(2);
        mNotificationService.onNotificationUnpinned(1);
        mNotificationService.repostNotification(1, /* isWarning= */ false);
        mMockNotificationManager.cancel(1);

        assertEquals(List.of(1), getPromotedTaskIds());
        assertTrue(mNotificationService.hasPendingDemotionForTesting(1));

        ShadowLooper.idleMainLooper(
                ActorNotificationService.getDemotionDelayMs(), TimeUnit.MILLISECONDS);

        assertEquals(List.of(2), getPromotedTaskIds());
        assertNotNull(findNotification(ActorNotificationService.UNPINNED_NOTIFICATION_TAG, 1));
    }

    @Test
    public void testLiveWindowExpiry_PromotesNextTask() {
        setUpTask(1);
        setUpTask(2);
        updateTask(1, ActorTaskState.ACTING);
        updateTask(2, ActorTaskState.FINISHED);

        ShadowLooper.idleMainLooper(
                ActorNotificationService.getDemotionDelayMs(), TimeUnit.MILLISECONDS);

        assertEquals(List.of(1), getPromotedTaskIds());
    }

    @Test
    public void testDemotedCompletedTask_NotPromotedAgain() {
        setUpTask(1);
        setUpTask(2);
        updateTask(2, ActorTaskState.ACTING);
        updateTask(1, ActorTaskState.FINISHED);
        updateTask(2, ActorTaskState.PAUSED_BY_USER);

        mNotificationService.clearTaskData(2);
        mMockNotificationManager.cancel(2);

        assertEquals(List.of(), getPromotedTaskIds());
    }

    @Test
    public void testRepeatedFinishedUpdate_NonLiveTask_DoesNotScheduleDemotion() {
        setUpTask(1);
        setUpTask(2);
        updateTask(2, ActorTaskState.ACTING);
        updateTask(1, ActorTaskState.FINISHED);
        updateTask(2, ActorTaskState.PAUSED_BY_USER);

        updateTask(1, ActorTaskState.FINISHED);

        assertFalse(mNotificationService.hasPendingDemotionForTesting(1));
    }

    @Test
    public void testWarningRefresh_NonLiveTaskStaysNonLive() {
        setUpTask(1);
        setUpTask(2);
        updateTask(1, ActorTaskState.ACTING);
        updateTask(2, ActorTaskState.ACTING);

        mNotificationService.updateNotificationForTask(
                1, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ true);

        assertEquals(List.of(2), getPromotedTaskIds());
    }

    @Test
    public void testMakeLive_PreemptedTaskThatLeftWarningAfterStepProgress_ShowsPlainState() {
        setUpTask(1);
        setUpTask(2);
        mNotificationService.updateNotificationForTask(
                1,
                ActorTaskState.PAUSED_BY_ACTOR,
                /* isTabVisible= */ false,
                /* isWarning= */ true);
        mNotificationService.updateNotificationForStepProgress(1);
        mNotificationService.updateNotificationForTask(
                1,
                ActorTaskState.PAUSED_BY_ACTOR,
                /* isTabVisible= */ false,
                /* isWarning= */ false);

        updateTask(2, ActorTaskState.ACTING);

        assertEquals(List.of(2), getPromotedTaskIds());
        Notification task1Notification = findNotification(/* tag= */ null, 1);
        assertNotNull(task1Notification);
        assertEquals(
                mContext.getString(R.string.actor_notification_title_task_paused),
                task1Notification.extras.getString(Notification.EXTRA_TITLE));
    }

    @Test
    public void testUpdateNotificationForTask_WarningAgainAfterLeavingIt_AlertsAgain() {
        setUpTask(1);
        mNotificationService.updateNotificationForTask(
                1,
                ActorTaskState.PAUSED_BY_ACTOR,
                /* isTabVisible= */ false,
                /* isWarning= */ true);
        mNotificationService.updateNotificationForStepProgress(1);
        mNotificationService.updateNotificationForTask(
                1,
                ActorTaskState.PAUSED_BY_ACTOR,
                /* isTabVisible= */ false,
                /* isWarning= */ false);

        mNotificationService.updateNotificationForTask(
                1,
                ActorTaskState.PAUSED_BY_ACTOR,
                /* isTabVisible= */ false,
                /* isWarning= */ true);

        Notification warning = findNotification(/* tag= */ null, 1);
        assertNotNull(warning);
        assertEquals(
                mContext.getString(R.string.actor_notification_title_will_stop_task),
                warning.extras.getString(Notification.EXTRA_TITLE));
        assertEquals(0, warning.flags & Notification.FLAG_ONLY_ALERT_ONCE);
    }

    @Test
    public void testMakeLive_PreemptedWarningTask_PreservesWarningState() {
        setUpTask(1);
        setUpTask(2);
        mNotificationService.updateNotificationForTask(
                1, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ true);

        updateTask(2, ActorTaskState.ACTING);

        assertEquals(List.of(2), getPromotedTaskIds());
        Notification task1Notification = findNotification(/* tag= */ null, 1);
        assertNotNull(task1Notification);
        assertEquals(
                mContext.getString(R.string.actor_notification_title_will_stop_task),
                task1Notification.extras.getString(Notification.EXTRA_TITLE));
    }

    @Test
    public void testRemoveFromLiveOrder_PromotedWarningTask_PreservesWarningState() {
        setUpTask(1);
        setUpTask(2);
        mNotificationService.updateNotificationForTask(
                1, ActorTaskState.ACTING, /* isTabVisible= */ false, /* isWarning= */ true);
        updateTask(2, ActorTaskState.ACTING);

        mNotificationService.clearTaskData(2);
        mMockNotificationManager.cancel(2);

        assertEquals(List.of(1), getPromotedTaskIds());
        Notification task1Notification = findNotification(/* tag= */ null, 1);
        assertNotNull(task1Notification);
        assertEquals(
                mContext.getString(R.string.actor_notification_title_will_stop_task),
                task1Notification.extras.getString(Notification.EXTRA_TITLE));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ACTOR_LIVE_NOTIFICATION)
    public void testLiveNotificationDisabled_CategoryChangeDoesNotRepostOtherTask() {
        setUpTask(1);
        setUpTask(2);
        updateTask(1, ActorTaskState.ACTING);
        updateTask(2, ActorTaskState.ACTING);
        Notification task2Notification = findNotification(/* tag= */ null, 2);

        updateTask(1, ActorTaskState.PAUSED_BY_USER);

        assertSame(task2Notification, findNotification(/* tag= */ null, 2));
        assertTrue(getPromotedTaskIds().isEmpty());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ACTOR_LIVE_NOTIFICATION)
    public void testLiveNotificationDisabled_StateChangePostsNonSilentAlertOnceNotification() {
        int taskId = 1;
        setUpTask(taskId);
        updateTask(taskId, ActorTaskState.ACTING);
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());

        updateTask(taskId, ActorTaskState.WAITING_ON_USER);

        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());
        NotificationWrapper wrapper =
                mNotificationService.getCachedNotificationWrapperForTesting(taskId);
        assertNotNull(wrapper);
        assertFalse("A non-live notification must not be forced silent", wrapper.isSilent());
        Notification notification = findNotification(/* tag= */ null, taskId);
        assertSame(wrapper.getNotification(), notification);
        assertNotEquals(Notification.GROUP_ALERT_SUMMARY, notification.getGroupAlertBehavior());
        assertFalse(
                notification.extras.getBoolean(
                        ActorNotificationFactory.EXTRA_REQUEST_PROMOTED_ONGOING));
        // Every non-live notification is alert-once, so this in-place update does not alert again.
        assertTrue((notification.flags & Notification.FLAG_ONLY_ALERT_ONCE) != 0);
    }

    @Test
    @Config(
            sdk = VERSION_CODES.VANILLA_ICE_CREAM,
            shadows = {ShadowSystemClock.class})
    public void testPreAndroid16_CompletedTaskNotOngoingAndNoDemotionScheduled() {
        setUpTask(1);
        setUpTask(2);
        updateTask(1, ActorTaskState.ACTING);
        updateTask(2, ActorTaskState.ACTING);
        Notification task2Notification = findNotification(/* tag= */ null, 2);

        updateTask(1, ActorTaskState.PAUSED_BY_USER);
        assertSame(task2Notification, findNotification(/* tag= */ null, 2));
        assertTrue(getPromotedTaskIds().isEmpty());

        updateTask(1, ActorTaskState.FINISHED);
        assertFalse(mNotificationService.hasPendingDemotionForTesting(1));
        assertFalse(mNotificationService.hasPendingDemotions());
        Notification completedNotification = findNotification(/* tag= */ null, 1);
        assertNotNull(completedNotification);
        assertEquals(0, completedNotification.flags & Notification.FLAG_ONGOING_EVENT);
        assertFalse(
                completedNotification.extras.getBoolean(
                        ActorNotificationFactory.EXTRA_REQUEST_PROMOTED_ONGOING));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ACTOR_SILENCE_NOTIFICATIONS_AFTER_FIRST_WORKING)
    public void
            testSilenceNotificationsAfterFirstWorking_ExperimentalTriggering_OnlyFirstWorkingIsLoud() {
        int taskId = 60;
        setUpTask(taskId, "Experimental Triggering Task", /* isExperimentalTriggering= */ true);

        updateTask(taskId, ActorTaskState.CREATED);
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());
        assertTrue(
                "Initial CREATED notification should be silenced",
                mNotificationService.getCachedNotificationWrapperForTesting(taskId).isSilent());

        updateTask(taskId, ActorTaskState.ACTING);
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());
        assertFalse(
                "First ACTING notification should be loud",
                mNotificationService.getCachedNotificationWrapperForTesting(taskId).isSilent());

        mNotificationService.resendWorkingNotificationLoudly(taskId);
        assertEquals(0, mMockNotificationManager.getMutationCountAndDecrement());

        updateTask(taskId, ActorTaskState.PAUSED_BY_ACTOR);
        assertTrue(mNotificationService.getCachedNotificationWrapperForTesting(taskId).isSilent());

        updateTask(taskId, ActorTaskState.ACTING);
        assertTrue(
                "Subsequent ACTING notification should be silenced",
                mNotificationService.getCachedNotificationWrapperForTesting(taskId).isSilent());

        updateTask(taskId, ActorTaskState.WAITING_ON_USER);
        assertTrue(mNotificationService.getCachedNotificationWrapperForTesting(taskId).isSilent());

        mNotificationService.updateNotificationForTask(
                taskId,
                ActorTaskState.WAITING_ON_USER,
                /* isTabVisible= */ false,
                /* isWarning= */ true);
        assertTrue(mNotificationService.getCachedNotificationWrapperForTesting(taskId).isSilent());

        updateTask(taskId, ActorTaskState.FINISHED);
        assertTrue(mNotificationService.getCachedNotificationWrapperForTesting(taskId).isSilent());

        int reflectingTaskId = 65;
        setUpTask(
                reflectingTaskId,
                "Reflecting Experimental Task",
                /* isExperimentalTriggering= */ true);
        updateTask(reflectingTaskId, ActorTaskState.REFLECTING);
        assertFalse(
                "First REFLECTING notification should be loud",
                mNotificationService
                        .getCachedNotificationWrapperForTesting(reflectingTaskId)
                        .isSilent());
        updateTask(reflectingTaskId, ActorTaskState.PAUSED_BY_ACTOR);
        updateTask(reflectingTaskId, ActorTaskState.ACTING);
        assertTrue(
                "Subsequent ACTING notification after initial REFLECTING should be silenced",
                mNotificationService
                        .getCachedNotificationWrapperForTesting(reflectingTaskId)
                        .isSilent());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ACTOR_SILENCE_NOTIFICATIONS_AFTER_FIRST_WORKING)
    public void
            testSilenceNotificationsAfterFirstWorking_ExperimentalTriggering_InitiallySilentWorkingResendsLoudlyOnce() {
        int taskId = 67;
        setUpTask(taskId, "Experimental Triggering Task", /* isExperimentalTriggering= */ true);

        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ true, /* isWarning= */ false);
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());
        assertTrue(mNotificationService.getCachedNotificationWrapperForTesting(taskId).isSilent());

        mNotificationService.resendWorkingNotificationLoudly(taskId);
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());
        assertFalse(
                "First loud working notification triggered via resendWorkingNotificationLoudly"
                        + " should be loud",
                mNotificationService.getCachedNotificationWrapperForTesting(taskId).isSilent());

        mNotificationService.resendWorkingNotificationLoudly(taskId);
        assertEquals(0, mMockNotificationManager.getMutationCountAndDecrement());

        updateTask(taskId, ActorTaskState.PAUSED_BY_ACTOR);
        updateTask(taskId, ActorTaskState.ACTING);
        assertTrue(
                "Subsequent ACTING notification after loud resend should be silenced",
                mNotificationService.getCachedNotificationWrapperForTesting(taskId).isSilent());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ACTOR_SILENCE_NOTIFICATIONS_AFTER_FIRST_WORKING)
    public void testSilenceNotificationsAfterFirstWorking_SameStateRebuild_KeepsLoudResend() {
        int taskId = 68;
        when(mTask.getId()).thenReturn(taskId);
        when(mTask.getTitle()).thenReturn("Experimental Triggering Task");
        when(mTask.isExperimentalTriggering()).thenReturn(true);
        when(mTask.getState()).thenReturn(ActorTaskState.ACTING);
        when(mTask.getTargetTabId()).thenReturn(10);
        when(mKeyedService.getTask(taskId)).thenReturn(mTask);
        mNotificationService.updateNotificationForTask(
                taskId, ActorTaskState.ACTING, /* isTabVisible= */ true, /* isWarning= */ false);
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());
        assertTrue(mNotificationService.getCachedNotificationWrapperForTesting(taskId).isSilent());

        when(mTask.getTargetTabId()).thenReturn(11);
        mNotificationService.updateNotificationForTask(
                taskId,
                ActorTaskState.REFLECTING,
                /* isTabVisible= */ false,
                /* isWarning= */ false);
        Notification rebuilt = findNotification(/* tag= */ null, taskId);
        assertNotNull(rebuilt);
        assertFalse(mNotificationService.getCachedNotificationWrapperForTesting(taskId).isSilent());
        assertTrue((rebuilt.flags & Notification.FLAG_ONLY_ALERT_ONCE) != 0);
        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());

        // The rebuild above is alert-once, so the loud working notification is still owed.
        mNotificationService.resendWorkingNotificationLoudly(taskId);

        assertEquals(1, mMockNotificationManager.getMutationCountAndDecrement());
        assertFalse(mNotificationService.getCachedNotificationWrapperForTesting(taskId).isSilent());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ACTOR_SILENCE_NOTIFICATIONS_AFTER_FIRST_WORKING)
    public void
            testSilenceNotificationsAfterFirstWorking_NotSilencedWhenNonExperimentalOrFlagDisabled() {
        int nonExperimentalTaskId = 62;
        setUpTask(nonExperimentalTaskId, "Standard Task", /* isExperimentalTriggering= */ false);
        for (int state :
                new int[] {
                    ActorTaskState.CREATED,
                    ActorTaskState.ACTING,
                    ActorTaskState.PAUSED_BY_ACTOR,
                    ActorTaskState.ACTING,
                    ActorTaskState.FINISHED
                }) {
            updateTask(nonExperimentalTaskId, state);
            assertFalse(
                    mNotificationService
                            .getCachedNotificationWrapperForTesting(nonExperimentalTaskId)
                            .isSilent());
        }

        FeatureOverrides.disable(ChromeFeatureList.ACTOR_SILENCE_NOTIFICATIONS_AFTER_FIRST_WORKING);
        int flagDisabledTaskId = 63;
        setUpTask(
                flagDisabledTaskId,
                "Experimental Triggering Task",
                /* isExperimentalTriggering= */ true);
        for (int state :
                new int[] {
                    ActorTaskState.CREATED,
                    ActorTaskState.ACTING,
                    ActorTaskState.PAUSED_BY_ACTOR,
                    ActorTaskState.ACTING,
                    ActorTaskState.FINISHED
                }) {
            updateTask(flagDisabledTaskId, state);
            assertFalse(
                    mNotificationService
                            .getCachedNotificationWrapperForTesting(flagDisabledTaskId)
                            .isSilent());
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ACTOR_SILENCE_NOTIFICATIONS_AFTER_FIRST_WORKING)
    public void
            testSilenceNotificationsAfterFirstWorking_TaskCompletionAndClearAll_ResetTracking() {
        int taskId = 64;
        setUpTask(taskId, "Experimental Triggering Task", /* isExperimentalTriggering= */ true);

        updateTask(taskId, ActorTaskState.ACTING);
        assertFalse(mNotificationService.getCachedNotificationWrapperForTesting(taskId).isSilent());

        updateTask(taskId, ActorTaskState.FINISHED);
        assertTrue(mNotificationService.getCachedNotificationWrapperForTesting(taskId).isSilent());

        updateTask(taskId, ActorTaskState.ACTING);
        assertFalse(
                "First ACTING notification after task completion should be loud",
                mNotificationService.getCachedNotificationWrapperForTesting(taskId).isSilent());

        updateTask(taskId, ActorTaskState.PAUSED_BY_USER);
        updateTask(taskId, ActorTaskState.ACTING);
        assertTrue(mNotificationService.getCachedNotificationWrapperForTesting(taskId).isSilent());

        mNotificationService.clearAll();
        updateTask(taskId, ActorTaskState.ACTING);
        assertFalse(
                "First ACTING notification after clearAll() should be loud",
                mNotificationService.getCachedNotificationWrapperForTesting(taskId).isSilent());
    }

    /**
     * Routes tab-routing intent creation through the real controller and records each intent.
     *
     * <p>The demoted notification reuses the live notification's PendingIntent request code, and
     * the shadow PendingIntent merges new extras into the live intent instead of replacing them, so
     * an extra dropped at demotion stays visible there. Inspect the recorded intents instead.
     */
    private List<Intent> captureRoutingIntents() {
        ActorForegroundServiceControllerImpl controller =
                spy(new ActorForegroundServiceControllerImpl());
        List<Intent> createdIntents = new ArrayList<>();
        doAnswer(
                        invocation -> {
                            Intent intent = (Intent) invocation.callRealMethod();
                            createdIntents.add(intent);
                            return intent;
                        })
                .when(controller)
                .createTrustedBringTabToFrontIntent(anyInt(), anyInt(), any(), anyInt(), anyInt());
        ActorForegroundServiceController.setInstanceForTesting(controller);
        return createdIntents;
    }

    private static Intent getLastIntent(List<Intent> intents) {
        assertFalse(intents.isEmpty());
        return intents.get(intents.size() - 1);
    }

    private static void assertAlerts(@Nullable NotificationWrapper wrapper) {
        assertNotNull(wrapper);
        assertFalse(wrapper.isSilent());
        Notification notification = wrapper.getNotification();
        // NotificationCompat implements setSilent() on a non-summary notification through the
        // summary-only group alert behavior.
        assertNotEquals(Notification.GROUP_ALERT_SUMMARY, notification.getGroupAlertBehavior());
        assertEquals(0, notification.flags & Notification.FLAG_ONLY_ALERT_ONCE);
    }

    private void setUpTask(int taskId) {
        setUpTask(taskId, "Task " + taskId, /* isExperimentalTriggering= */ false);
    }

    private void setUpTask(int taskId, String title, boolean isExperimentalTriggering) {
        ActorTask task = mock(ActorTask.class);
        when(task.getId()).thenReturn(taskId);
        when(task.getTitle()).thenReturn(title);
        lenient().when(task.isExperimentalTriggering()).thenReturn(isExperimentalTriggering);
        lenient().when(task.getState()).thenReturn(ActorTaskState.ACTING);
        when(mKeyedService.getTask(taskId)).thenReturn(task);
    }

    private void updateTask(int taskId, @ActorTaskState int state) {
        mNotificationService.updateNotificationForTask(
                taskId, state, /* isTabVisible= */ false, /* isWarning= */ false);
    }

    private List<Integer> getPromotedTaskIds() {
        List<Integer> promotedTaskIds = new ArrayList<>();
        for (NotificationEntry entry : mMockNotificationManager.getNotifications()) {
            if (entry.notification.extras.getBoolean(
                    ActorNotificationFactory.EXTRA_REQUEST_PROMOTED_ONGOING)) {
                promotedTaskIds.add(entry.id);
            }
        }
        return promotedTaskIds;
    }

    @Test
    public void testOptInNotificationMethods_PostAndCancel() {
        Intent newTabIntent = new Intent("NEW_TAB_ACTION");
        when(mServiceController.createTrustedPendingActorTaskNewTabIntent())
                .thenReturn(newTabIntent);

        NotificationWrapper wrapper =
                mNotificationService.postUnpinnedOptInNotification(
                        /* isSilent= */ true, /* cancelPinned= */ true);
        assertNotNull(wrapper);
        assertTrue(wrapper.isSilent());
        assertEquals(1, mMockNotificationManager.getNotifications().size());
        assertEquals(
                ActorNotificationFactory.OPT_IN_NOTIFICATION_ID,
                mMockNotificationManager.getNotifications().get(0).id);
        assertEquals(
                ActorNotificationService.UNPINNED_NOTIFICATION_TAG,
                mMockNotificationManager.getNotifications().get(0).tag);

        mNotificationService.cancelUnpinnedOptInNotification();
        assertEquals(0, mMockNotificationManager.getNotifications().size());

        mMockNotificationManager.notify(
                new NotificationWrapper(
                        new Notification(),
                        new NotificationMetadata(
                                0,
                                /* notificationTag= */ null,
                                ActorNotificationFactory.OPT_IN_NOTIFICATION_ID)));
        mMockNotificationManager.notify(
                new NotificationWrapper(
                        new Notification(),
                        new NotificationMetadata(
                                0,
                                ActorNotificationService.UNPINNED_NOTIFICATION_TAG,
                                ActorNotificationFactory.OPT_IN_NOTIFICATION_ID)));
        assertEquals(2, mMockNotificationManager.getNotifications().size());

        ActorNotificationService.cancelOptInNotifications();
        assertEquals(0, mMockNotificationManager.getNotifications().size());
    }
}
