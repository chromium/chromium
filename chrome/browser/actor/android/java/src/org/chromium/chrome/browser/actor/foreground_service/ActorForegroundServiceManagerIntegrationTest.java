// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor.foreground_service;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import android.app.Notification;
import android.content.Context;
import android.content.Intent;
import android.os.Build.VERSION_CODES;
import android.os.Handler;
import android.os.Looper;

import androidx.core.app.ServiceCompat;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowLooper;
import org.robolectric.shadows.ShadowSystemClock;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.actor.ActorKeyedService;
import org.chromium.chrome.browser.actor.ActorKeyedServiceFactory;
import org.chromium.chrome.browser.actor.ActorTask;
import org.chromium.chrome.browser.actor.ActorTaskState;
import org.chromium.chrome.browser.actor.ActorTaskTimeoutManager;
import org.chromium.chrome.browser.actor.ActorTaskTimeoutParameters;
import org.chromium.chrome.browser.actor.ActorUtils;
import org.chromium.chrome.browser.actor.StoppedReason;
import org.chromium.chrome.browser.actor.notifications.ActorNotificationFactory;
import org.chromium.chrome.browser.actor.notifications.ActorNotificationService;
import org.chromium.chrome.browser.actor.ui.R;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.init.ChromeBrowserInitializer;
import org.chromium.chrome.browser.notifications.permissions.NotificationPermissionChangeNotifier;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.components.browser_ui.notifications.BaseNotificationManagerProxyFactory;
import org.chromium.components.browser_ui.notifications.MockNotificationManagerProxy;
import org.chromium.components.browser_ui.notifications.MockNotificationManagerProxy.NotificationEntry;

import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Objects;
import java.util.concurrent.TimeUnit;

/** Integration tests for {@link ActorForegroundServiceManager} notification pinning. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(
        sdk = VERSION_CODES.BAKLAVA,
        shadows = {ShadowSystemClock.class})
@EnableFeatures({
    ChromeFeatureList.ANDROID_ACTOR_TASK_TIMEOUT,
    ChromeFeatureList.ACTOR_LIVE_NOTIFICATION,
    ChromeFeatureList.ACTOR_STEP_PROGRESS_NOTIFICATION
})
@DisableFeatures(ChromeFeatureList.GLIC_BACKGROUND_TRIGGERING)
@NullMarked
public class ActorForegroundServiceManagerIntegrationTest {
    private static final int FOREGROUND_SERVICE_FLAGS =
            Notification.FLAG_FOREGROUND_SERVICE | Notification.FLAG_NO_CLEAR;
    private static final String UNPINNED_TAG = ActorNotificationService.UNPINNED_NOTIFICATION_TAG;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private ActorKeyedService mKeyedService;
    @Mock private ActorForegroundServiceController mServiceController;
    @Mock private ActorTaskTimeoutManager mTimeoutManager;
    @Mock private ChromeBrowserInitializer mChromeBrowserInitializer;
    @Mock private Profile mMockProfile;

    private final Map<Integer, ActorTask> mActiveTasks = new LinkedHashMap<>();
    private final List<NotificationEntry> mPostedNotifications = new ArrayList<>();
    private final Handler mSystemHandler = new Handler(Looper.getMainLooper());
    private boolean mDefersSystemCancel;
    private FakeSystemNotificationManager mNotificationManager;
    private int mPinnedFgsNotificationId;
    private ActorForegroundServiceManager mManager;
    private ActorNotificationService mNotificationService;

    /**
     * Notification manager that applies Android's foreground service notification rules. When
     * {@link #mDefersSystemCancel} is set, the system cancel of the previously pinned notification
     * runs on the next main looper idle instead of right away.
     */
    private class FakeSystemNotificationManager extends MockNotificationManagerProxy {
        @Override
        public void notify(@Nullable String tag, int id, Notification notification) {
            Notification posted = notification.clone();
            Notification existing = findNotification(tag, id);
            boolean isAdoptedByService = tag == null && id == mPinnedFgsNotificationId;
            boolean keepsServiceFlag =
                    existing != null
                            && (existing.flags & Notification.FLAG_FOREGROUND_SERVICE) != 0;
            if (isAdoptedByService || keepsServiceFlag) {
                posted.flags |= FOREGROUND_SERVICE_FLAGS;
            }
            mPostedNotifications.add(new NotificationEntry(posted, tag, id));
            super.notify(tag, id, posted);
        }

        @Override
        public void cancel(@Nullable String tag, int id) {
            Notification existing = findNotification(tag, id);
            if (existing != null && (existing.flags & Notification.FLAG_FOREGROUND_SERVICE) != 0) {
                return;
            }
            super.cancel(tag, id);
        }

        void startForeground(int id, Notification notification) {
            Notification posted = notification.clone();
            posted.flags |= FOREGROUND_SERVICE_FLAGS;
            mPostedNotifications.add(new NotificationEntry(posted, /* tag= */ null, id));
            super.notify(/* tag= */ null, id, posted);
        }

        void cancelForSystem(int id) {
            if (mDefersSystemCancel) {
                mSystemHandler.post(() -> super.cancel(/* tag= */ null, id));
            } else {
                super.cancel(/* tag= */ null, id);
            }
        }
    }

    @Before
    public void setUp() {
        mPinnedFgsNotificationId = ActorForegroundServiceManager.INVALID_NOTIFICATION_ID;
        mNotificationManager = new FakeSystemNotificationManager();

        ProfileManager.resetForTesting();
        ProfileManager.setLastUsedProfileForTesting(mMockProfile);
        ChromeBrowserInitializer.setForTesting(mChromeBrowserInitializer);
        ActorForegroundServiceController.setInstanceForTesting(mServiceController);
        ActorKeyedServiceFactory.setForTesting(mKeyedService);
        ActorForegroundServiceManager.setWaitTimeForTesting(0);
        BaseNotificationManagerProxyFactory.setInstanceForTesting(mNotificationManager);

        mManager =
                new ActorForegroundServiceManager() {
                    @Override
                    protected boolean canStartForeground() {
                        return true;
                    }
                };
        mManager.setKeyedServiceForTesting(mKeyedService);
        ActorForegroundServiceManager.setInstanceForTesting(mManager);

        lenient()
                .when(mKeyedService.getCurrentActiveTask())
                .thenAnswer(
                        invocation ->
                                mActiveTasks.isEmpty()
                                        ? null
                                        : mActiveTasks.values().iterator().next());
        lenient()
                .doAnswer(
                        invocation -> {
                            Runnable runnable = invocation.getArgument(0);
                            if (runnable != null) {
                                when(mServiceController.isConnected()).thenReturn(true);
                                runnable.run();
                            }
                            return null;
                        })
                .when(mServiceController)
                .startAndBindService(any());
        lenient()
                .when(
                        mServiceController.createTrustedBringTabToFrontIntent(
                                anyInt(), anyInt(), any(), anyInt(), anyInt()))
                .thenReturn(new Intent());
        lenient()
                .when(mServiceController.createTrustedPendingActorTaskNewTabIntent())
                .thenReturn(new Intent());
        lenient()
                .doAnswer(
                        invocation -> {
                            int newNotificationId = invocation.getArgument(0);
                            Notification newNotification = invocation.getArgument(1);
                            int previousPinnedId = mPinnedFgsNotificationId;
                            mPinnedFgsNotificationId = newNotificationId;
                            if (previousPinnedId
                                            != ActorForegroundServiceManager.INVALID_NOTIFICATION_ID
                                    && previousPinnedId != newNotificationId) {
                                mNotificationManager.cancelForSystem(previousPinnedId);
                            }
                            mNotificationManager.startForeground(
                                    newNotificationId, newNotification);
                            return null;
                        })
                .when(mServiceController)
                .startOrUpdateForegroundService(anyInt(), any());
        lenient()
                .doAnswer(
                        invocation -> {
                            int flags = invocation.getArgument(0);
                            int previousPinnedId = mPinnedFgsNotificationId;
                            mPinnedFgsNotificationId =
                                    ActorForegroundServiceManager.INVALID_NOTIFICATION_ID;
                            if ((flags & ServiceCompat.STOP_FOREGROUND_REMOVE) != 0
                                    && previousPinnedId
                                            != ActorForegroundServiceManager
                                                    .INVALID_NOTIFICATION_ID) {
                                mNotificationManager.cancelForSystem(previousPinnedId);
                            }
                            return null;
                        })
                .when(mServiceController)
                .stopActorForegroundService(anyInt());

        shadowOf(Looper.getMainLooper()).idleFor(1, TimeUnit.SECONDS);
        mManager.resetForTesting();

        mNotificationService = new ActorNotificationService(mKeyedService);
        mManager.setNotificationServiceForTesting(mNotificationService);
    }

    @After
    public void tearDown() {
        mNotificationService.clearAll();
        ActorForegroundServiceManager.resetInstanceForTesting();
        ProfileManager.resetForTesting();
    }

    private ActorTask createTask(int taskId, String title) {
        ActorTask task = mock(ActorTask.class);
        lenient().when(task.getId()).thenReturn(taskId);
        lenient().when(task.getTitle()).thenReturn(title);
        lenient().when(task.getState()).thenReturn(ActorTaskState.CREATED);
        lenient().when(mKeyedService.getTask(taskId)).thenReturn(task);
        return task;
    }

    private void transitionTask(ActorTask task, @ActorTaskState int newState) {
        ShadowSystemClock.advanceBy(100, TimeUnit.MILLISECONDS);
        lenient().when(task.getState()).thenReturn(newState);
        if (!ActorUtils.isCompletedState(newState)) {
            mActiveTasks.put(task.getId(), task);
        } else {
            mActiveTasks.remove(task.getId());
        }
        mManager.onTaskStateChanged(task.getId(), newState);
        ShadowLooper.idleMainLooper();
    }

    private @Nullable Notification findNotification(@Nullable String tag, int taskId) {
        for (NotificationEntry entry : mNotificationManager.getNotifications()) {
            if (entry.id == taskId && Objects.equals(entry.tag, tag)) {
                return entry.notification;
            }
        }
        return null;
    }

    private static boolean isDismissible(Notification notification) {
        return (notification.flags
                        & (Notification.FLAG_ONGOING_EVENT
                                | Notification.FLAG_NO_CLEAR
                                | Notification.FLAG_FOREGROUND_SERVICE))
                == 0;
    }

    private static boolean isLive(Notification notification) {
        return notification.extras.getBoolean(
                ActorNotificationFactory.EXTRA_REQUEST_PROMOTED_ONGOING);
    }

    // NotificationCompat applies setSilent() by limiting alerts to the group summary.
    private static boolean isSilent(Notification notification) {
        return notification.getGroupAlertBehavior() == Notification.GROUP_ALERT_SUMMARY;
    }

    private List<Integer> getPromotedTaskIds() {
        List<Integer> promotedTaskIds = new ArrayList<>();
        for (NotificationEntry entry : mNotificationManager.getNotifications()) {
            if (isLive(entry.notification)) {
                promotedTaskIds.add(entry.id);
            }
        }
        return promotedTaskIds;
    }

    private List<NotificationEntry> getPostsSince(int postCount) {
        return new ArrayList<>(mPostedNotifications.subList(postCount, mPostedNotifications.size()));
    }

    private void assertPinnedWithoutTaggedCopy(int taskId) {
        assertEquals(taskId, mPinnedFgsNotificationId);
        Notification pinned = findNotification(/* tag= */ null, taskId);
        assertNotNull(pinned);
        assertTrue((pinned.flags & Notification.FLAG_FOREGROUND_SERVICE) != 0);
        assertNull(findNotification(UNPINNED_TAG, taskId));
    }

    private void assertPinMovedFromCompletedTask(
            int completedTaskId, int pinnedTaskId, int titleRes, int postCountBeforeCompletion) {
        assertPinnedWithoutTaggedCopy(pinnedTaskId);
        assertNull(findNotification(/* tag= */ null, completedTaskId));
        Notification unpinned = findNotification(UNPINNED_TAG, completedTaskId);
        assertNotNull("The completed task's notification must stay in the shade", unpinned);
        assertEquals(
                ContextUtils.getApplicationContext().getString(titleRes),
                unpinned.extras.getString(Notification.EXTRA_TITLE));
        for (NotificationEntry entry : getPostsSince(postCountBeforeCompletion)) {
            if (entry.id != completedTaskId) continue;
            assertEquals(
                    "The completed task must not be posted untagged once it loses the pin",
                    UNPINNED_TAG,
                    entry.tag);
        }
    }

    // Regression test for crbug.com/599838252: when the manager moves to another profile's
    // service, a task of that service must still be pinned to the foreground service. The manager
    // used to keep the notification service of the first profile's service, which doesn't know
    // the task, so the service never entered the foreground.
    @Test
    public void testOtherProfileService_TaskNotificationIsPinned() {
        ActorKeyedService otherKeyedService = mock(ActorKeyedService.class);
        ActorTask task = mock(ActorTask.class);
        lenient().when(task.getId()).thenReturn(1);
        lenient().when(task.getTitle()).thenReturn("Task 1");
        lenient().when(task.getState()).thenReturn(ActorTaskState.CREATED);
        lenient().when(otherKeyedService.getTask(1)).thenReturn(task);
        lenient().when(otherKeyedService.getCurrentActiveTask()).thenReturn(task);
        mManager.setKeyedServiceForTesting(otherKeyedService);

        mManager.onTaskStateChanged(1, ActorTaskState.ACTING);
        ShadowLooper.idleMainLooper();

        assertEquals(1, mPinnedFgsNotificationId);
    }

    @Test
    public void testNotificationPermissionGranted_RepostsEachActiveTaskOnceSilently() {
        ActorTask task1 = createTask(1, "Task 1");
        ActorTask task2 = createTask(2, "Task 2");
        transitionTask(task1, ActorTaskState.ACTING);
        transitionTask(task2, ActorTaskState.ACTING);
        mNotificationService.resendWorkingNotificationLoudly(1);
        assertEquals(1, mPinnedFgsNotificationId);
        assertFalse(isSilent(mPostedNotifications.get(mPostedNotifications.size() - 1).notification));

        int postCountBeforeGrant = mPostedNotifications.size();
        NotificationPermissionChangeNotifier.notifyAppNotificationPermissionChanged(true);
        ShadowLooper.idleMainLooper();

        List<Integer> postedIds = new ArrayList<>();
        for (NotificationEntry entry : getPostsSince(postCountBeforeGrant)) {
            postedIds.add(entry.id);
            assertTrue("Reposts must not alert again", isSilent(entry.notification));
        }
        assertEquals(List.of(1, 2), postedIds.stream().sorted().toList());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ACTOR_SILENCE_NOTIFICATIONS_AFTER_FIRST_WORKING)
    public void testNotificationPermissionGranted_RepostsPendingTaskPlaceholderSilently() {
        int placeholderId = ActorNotificationFactory.TASK_STARTS_SOON_NOTIFICATION_ID;
        mManager.onPendingTaskCountChanged(1);
        ShadowLooper.idleMainLooper();
        assertEquals(placeholderId, mPinnedFgsNotificationId);
        Notification placeholder = findNotification(/* tag= */ null, placeholderId);
        assertNotNull(placeholder);
        assertFalse(isSilent(placeholder));

        int postCountBeforeGrant = mPostedNotifications.size();
        NotificationPermissionChangeNotifier.notifyAppNotificationPermissionChanged(true);
        ShadowLooper.idleMainLooper();

        List<NotificationEntry> posts = getPostsSince(postCountBeforeGrant);
        assertEquals(1, posts.size());
        assertEquals(placeholderId, posts.get(0).id);
        assertTrue("The repost must not alert again", isSilent(posts.get(0).notification));
    }

    @Test
    public void testPinSwap_RepostBeforeSystemCancel_UnpinnedNotificationHasNoServiceFlags() {
        mDefersSystemCancel = true;
        ActorTask task1 = createTask(1, "Task 1");
        ActorTask task2 = createTask(2, "Task 2");
        transitionTask(task1, ActorTaskState.ACTING);

        when(mKeyedService.getCurrentActiveTask()).thenReturn(task2);
        transitionTask(task2, ActorTaskState.ACTING);

        assertEquals(2, mPinnedFgsNotificationId);
        Notification unpinned = findNotification(UNPINNED_TAG, 1);
        assertNotNull("The unpinned task's notification must stay in the shade", unpinned);
        assertEquals(0, unpinned.flags & FOREGROUND_SERVICE_FLAGS);
    }

    @Test
    public void testPinSwap_RepostBeforeSystemCancel_CompletedTaskIsDemotedAndDismissible() {
        mDefersSystemCancel = true;
        ActorTask task1 = createTask(1, "Task 1");
        ActorTask task2 = createTask(2, "Task 2");
        transitionTask(task1, ActorTaskState.ACTING);
        transitionTask(task2, ActorTaskState.ACTING);

        transitionTask(task1, ActorTaskState.FINISHED);

        assertEquals(2, mPinnedFgsNotificationId);
        assertNull(findNotification(/* tag= */ null, 1));
        Notification live = findNotification(UNPINNED_TAG, 1);
        assertNotNull(live);
        assertTrue(live.extras.getBoolean(ActorNotificationFactory.EXTRA_REQUEST_PROMOTED_ONGOING));

        shadowOf(Looper.getMainLooper())
                .idleFor(ActorNotificationService.getDemotionDelayMs() + 1, TimeUnit.MILLISECONDS);

        Notification demoted = findNotification(UNPINNED_TAG, 1);
        assertNotNull("The completed task's notification must stay in the shade", demoted);
        assertTrue(isDismissible(demoted));
        assertFalse(
                demoted.extras.getBoolean(ActorNotificationFactory.EXTRA_REQUEST_PROMOTED_ONGOING));
    }

    @Test
    public void testPausedPinnedTask_KeepsPinUntilStopped() {
        mDefersSystemCancel = true;
        ActorTask task1 = createTask(1, "Task 1");
        ActorTask task2 = createTask(2, "Task 2");
        transitionTask(task1, ActorTaskState.ACTING);
        transitionTask(task2, ActorTaskState.ACTING);
        assertPinnedWithoutTaggedCopy(1);

        transitionTask(task1, ActorTaskState.PAUSED_BY_USER);

        assertPinnedWithoutTaggedCopy(1);
        Notification pinnedPaused = findNotification(/* tag= */ null, 1);
        assertNotNull(pinnedPaused);
        assertEquals(
                ContextUtils.getApplicationContext()
                        .getString(R.string.actor_notification_title_task_paused),
                pinnedPaused.extras.getString(Notification.EXTRA_TITLE));
        verify(mServiceController, never()).stopActorForegroundService(anyInt());

        int postCountBeforeStop = mPostedNotifications.size();
        transitionTask(task1, ActorTaskState.CANCELLED);

        assertPinMovedFromCompletedTask(
                /* completedTaskId= */ 1,
                /* pinnedTaskId= */ 2,
                R.string.actor_notification_title_task_stopped,
                postCountBeforeStop);
        assertEquals(List.of(1), getPromotedTaskIds());

        shadowOf(Looper.getMainLooper())
                .idleFor(ActorNotificationService.getDemotionDelayMs() + 1, TimeUnit.MILLISECONDS);

        Notification demoted = findNotification(UNPINNED_TAG, 1);
        assertNotNull(demoted);
        assertTrue(isDismissible(demoted));
        assertFalse(isLive(demoted));
    }

    @Test
    public void testBackToBackHandoffs_StoppedThenFailedPinnedTasks() {
        mDefersSystemCancel = true;
        ActorTask task1 = createTask(1, "Task 1");
        ActorTask task2 = createTask(2, "Task 2");
        ActorTask task3 = createTask(3, "Task 3");
        transitionTask(task1, ActorTaskState.ACTING);
        transitionTask(task2, ActorTaskState.ACTING);
        transitionTask(task3, ActorTaskState.ACTING);
        assertPinnedWithoutTaggedCopy(1);

        int postCountBeforeStop = mPostedNotifications.size();
        transitionTask(task1, ActorTaskState.CANCELLED);
        assertPinMovedFromCompletedTask(
                /* completedTaskId= */ 1,
                /* pinnedTaskId= */ 2,
                R.string.actor_notification_title_task_stopped,
                postCountBeforeStop);
        assertEquals(List.of(1), getPromotedTaskIds());

        int postCountBeforeFailure = mPostedNotifications.size();
        transitionTask(task2, ActorTaskState.FAILED);
        assertPinMovedFromCompletedTask(
                /* completedTaskId= */ 2,
                /* pinnedTaskId= */ 3,
                R.string.actor_notification_title_task_stopped,
                postCountBeforeFailure);
        assertPinMovedFromCompletedTask(
                /* completedTaskId= */ 1,
                /* pinnedTaskId= */ 3,
                R.string.actor_notification_title_task_stopped,
                postCountBeforeStop);
        Notification task1Unpinned = findNotification(UNPINNED_TAG, 1);
        assertNotNull(task1Unpinned);
        assertTrue(isDismissible(task1Unpinned));
        assertFalse(isLive(task1Unpinned));
        assertEquals(List.of(2), getPromotedTaskIds());

        shadowOf(Looper.getMainLooper())
                .idleFor(ActorNotificationService.getDemotionDelayMs() + 1, TimeUnit.MILLISECONDS);

        assertPinnedWithoutTaggedCopy(3);
        Notification task2Demoted = findNotification(UNPINNED_TAG, 2);
        assertNotNull(task2Demoted);
        assertTrue(isDismissible(task2Demoted));
        assertFalse(isLive(task2Demoted));
        assertEquals(List.of(3), getPromotedTaskIds());
    }

    @Test
    public void testServiceStop_RepostBeforeSystemCancel_DemotedNotificationStaysDismissible() {
        mDefersSystemCancel = true;
        ActorTask task1 = createTask(1, "Task 1");
        transitionTask(task1, ActorTaskState.ACTING);
        transitionTask(task1, ActorTaskState.FINISHED);

        shadowOf(Looper.getMainLooper())
                .idleFor(ActorNotificationService.getDemotionDelayMs() + 1, TimeUnit.MILLISECONDS);

        assertFalse(mManager.isServiceBoundForTesting());
        Notification demoted = findNotification(UNPINNED_TAG, 1);
        assertNotNull("The demoted notification must stay in the shade", demoted);
        assertTrue(isDismissible(demoted));
    }

    @Test
    public void testDemotionWhileServiceStaysAlive_PinnedTaskIsNotRebuiltLoudOrLive() {
        ActorTask task1 = createTask(1, "Task 1");
        transitionTask(task1, ActorTaskState.ACTING);
        transitionTask(task1, ActorTaskState.FINISHED);
        // The opt-in notification keeps the service alive without taking the pin from a task that
        // is awaiting demotion.
        mManager.pinOptInNotification(/* cancelCallback= */ null);
        ShadowLooper.idleMainLooper();

        assertTrue(mNotificationService.hasPendingDemotions());
        assertEquals(1, mPinnedFgsNotificationId);
        Notification pinnedFinished = findNotification(/* tag= */ null, 1);
        assertNotNull(pinnedFinished);
        assertTrue(isLive(pinnedFinished));
        assertFalse("The completion alert must be loud", isSilent(pinnedFinished));

        int postCountBeforeDemotion = mPostedNotifications.size();
        shadowOf(Looper.getMainLooper())
                .idleFor(ActorNotificationService.getDemotionDelayMs() + 1, TimeUnit.MILLISECONDS);

        assertTrue(mManager.isServiceBoundForTesting());
        assertEquals(ActorNotificationFactory.OPT_IN_NOTIFICATION_ID, mPinnedFgsNotificationId);
        List<NotificationEntry> task1Posts = new ArrayList<>();
        for (NotificationEntry entry :
                mPostedNotifications.subList(
                        postCountBeforeDemotion, mPostedNotifications.size())) {
            if (entry.id == task1.getId()) task1Posts.add(entry);
        }
        assertFalse("Demotion must repost the task's notification", task1Posts.isEmpty());
        for (NotificationEntry entry : task1Posts) {
            assertTrue("Demotion must not re-alert", isSilent(entry.notification));
            assertFalse("Demotion must not re-promote", isLive(entry.notification));
        }
        Notification demoted = findNotification(UNPINNED_TAG, 1);
        assertNotNull(demoted);
        assertTrue(isDismissible(demoted));
        assertFalse(isLive(demoted));
        assertTrue(isSilent(demoted));
    }

    @Test
    public void testRepinningTask_RemovesTaggedRepost() {
        ActorTask task1 = createTask(1, "Task 1");
        ActorTask task2 = createTask(2, "Task 2");
        transitionTask(task1, ActorTaskState.ACTING);
        when(mKeyedService.getCurrentActiveTask()).thenReturn(task2);
        transitionTask(task2, ActorTaskState.ACTING);

        when(mKeyedService.getCurrentActiveTask()).thenReturn(task1);
        mManager.processTaskUpdateQueue();
        ShadowLooper.idleMainLooper();

        assertEquals(1, mPinnedFgsNotificationId);
        assertNull(findNotification(UNPINNED_TAG, 1));
        assertNotNull(findNotification(/* tag= */ null, 1));
    }

    @Test
    public void testPendingTaskPlaceholderSwap_RemovesPlaceholderWithoutTaggedRepost() {
        int placeholderId = ActorNotificationFactory.TASK_STARTS_SOON_NOTIFICATION_ID;
        mManager.onPendingTaskCountChanged(1);
        ShadowLooper.idleMainLooper();
        assertEquals(placeholderId, mPinnedFgsNotificationId);
        assertNotNull(findNotification(/* tag= */ null, placeholderId));

        ActorTask task1 = createTask(1, "Task 1");
        transitionTask(task1, ActorTaskState.ACTING);
        mManager.onPendingTaskCountChanged(0);
        ShadowLooper.idleMainLooper();

        assertEquals(1, mPinnedFgsNotificationId);
        assertNotNull(findNotification(/* tag= */ null, 1));
        assertNull(findNotification(/* tag= */ null, placeholderId));
        assertNull(findNotification(UNPINNED_TAG, placeholderId));
        assertNull(findNotification(UNPINNED_TAG, 1));
        verify(mServiceController, never()).stopActorForegroundService(anyInt());
    }

    @Test
    public void testSingleLiveNotification_CategoryChangesAndDismissalPromoteNextTask() {
        ActorTask task1 = createTask(1, "Task 1");
        ActorTask task2 = createTask(2, "Task 2");

        transitionTask(task1, ActorTaskState.ACTING);
        assertEquals(1, mPinnedFgsNotificationId);
        assertEquals(List.of(1), getPromotedTaskIds());

        transitionTask(task2, ActorTaskState.ACTING);
        assertEquals(1, mPinnedFgsNotificationId);
        assertEquals(List.of(2), getPromotedTaskIds());

        transitionTask(task1, ActorTaskState.REFLECTING);
        when(task1.getCurrentActionName()).thenReturn("Step");
        mManager.onTaskStepProgressUpdated(1, "Step");
        ShadowLooper.idleMainLooper();
        assertEquals(List.of(2), getPromotedTaskIds());

        transitionTask(task1, ActorTaskState.WAITING_ON_USER);
        assertEquals(1, mPinnedFgsNotificationId);
        assertEquals(List.of(1), getPromotedTaskIds());

        transitionTask(task1, ActorTaskState.FINISHED);
        assertEquals(2, mPinnedFgsNotificationId);
        assertEquals(List.of(1), getPromotedTaskIds());
        assertNotNull(findNotification(UNPINNED_TAG, 1));

        mManager.onNotificationDismissed(1);
        mNotificationManager.cancel(UNPINNED_TAG, 1);
        ShadowLooper.idleMainLooper();
        assertEquals(2, mPinnedFgsNotificationId);
        assertEquals(List.of(2), getPromotedTaskIds());
    }

    @Test
    public void testSingleLiveNotification_CompletedTaskDemotionTimerPromotesRemainingTask() {
        ActorTask task1 = createTask(1, "Task 1");
        ActorTask task2 = createTask(2, "Task 2");
        transitionTask(task1, ActorTaskState.ACTING);
        transitionTask(task2, ActorTaskState.ACTING);

        transitionTask(task2, ActorTaskState.FINISHED);
        assertEquals(1, mPinnedFgsNotificationId);
        assertEquals(List.of(2), getPromotedTaskIds());

        shadowOf(Looper.getMainLooper())
                .idleFor(ActorNotificationService.getDemotionDelayMs() + 1, TimeUnit.MILLISECONDS);

        assertEquals(1, mPinnedFgsNotificationId);
        assertEquals(List.of(1), getPromotedTaskIds());
        Notification task2Demoted = findNotification(/* tag= */ null, 2);
        assertNotNull(task2Demoted);
        assertTrue(isDismissible(task2Demoted));
    }

    @Test
    public void
            testSingleLiveNotification_PreemptingCompletedTaskAwaitingDemotion_DemotesImmediately() {
        ActorTask task1 = createTask(1, "Task 1");
        ActorTask task2 = createTask(2, "Task 2");
        transitionTask(task1, ActorTaskState.ACTING);
        transitionTask(task2, ActorTaskState.ACTING);
        transitionTask(task2, ActorTaskState.FINISHED);
        assertEquals(1, mPinnedFgsNotificationId);
        assertEquals(List.of(2), getPromotedTaskIds());
        assertTrue(mNotificationService.hasPendingDemotions());

        transitionTask(task1, ActorTaskState.PAUSED_BY_USER);

        assertEquals(1, mPinnedFgsNotificationId);
        assertEquals(List.of(1), getPromotedTaskIds());
        assertFalse(mNotificationService.hasPendingDemotions());
        Notification task2Demoted = findNotification(/* tag= */ null, 2);
        assertNotNull(task2Demoted);
        assertTrue(isDismissible(task2Demoted));
        assertFalse(
                task2Demoted.extras.getBoolean(
                        ActorNotificationFactory.EXTRA_REQUEST_PROMOTED_ONGOING));
    }

    @Test
    public void testSingleLiveNotification_WarningStatePreservedAcrossPreemptionAndRepromotion() {
        mManager.setTimeoutManagerForTesting(mTimeoutManager);
        ActorTask task1 = createTask(1, "Task 1");
        ActorTask task2 = createTask(2, "Task 2");
        String expectedWarningTitle =
                ContextUtils.getApplicationContext()
                        .getString(R.string.actor_notification_title_will_stop_task);

        transitionTask(task1, ActorTaskState.ACTING);
        when(mTimeoutManager.isWarningMode(1)).thenReturn(true);
        transitionTask(task1, ActorTaskState.PAUSED_BY_ACTOR);
        assertEquals(1, mPinnedFgsNotificationId);
        assertEquals(List.of(1), getPromotedTaskIds());
        Notification task1LiveWarning = findNotification(/* tag= */ null, 1);
        assertNotNull(task1LiveWarning);
        assertEquals(
                expectedWarningTitle, task1LiveWarning.extras.getString(Notification.EXTRA_TITLE));

        transitionTask(task2, ActorTaskState.ACTING);
        assertEquals(1, mPinnedFgsNotificationId);
        assertEquals(List.of(2), getPromotedTaskIds());
        Notification task1PinnedNonLive = findNotification(/* tag= */ null, 1);
        assertNotNull(task1PinnedNonLive);
        assertFalse(
                task1PinnedNonLive.extras.getBoolean(
                        ActorNotificationFactory.EXTRA_REQUEST_PROMOTED_ONGOING));
        assertEquals(
                expectedWarningTitle,
                task1PinnedNonLive.extras.getString(Notification.EXTRA_TITLE));

        transitionTask(task2, ActorTaskState.FINISHED);
        mManager.onNotificationDismissed(2);
        mNotificationManager.cancel(/* tag= */ null, 2);
        ShadowLooper.idleMainLooper();

        assertEquals(1, mPinnedFgsNotificationId);
        assertEquals(List.of(1), getPromotedTaskIds());
        Notification task1Repromoted = findNotification(/* tag= */ null, 1);
        assertNotNull(task1Repromoted);
        assertEquals(
                expectedWarningTitle, task1Repromoted.extras.getString(Notification.EXTRA_TITLE));
    }

    private void assertPinnedNotification(
            int taskId, int titleRes, int bodyRes, String taskTitle, int statusChipRes) {
        Context context = ContextUtils.getApplicationContext();
        Notification notification = findNotification(/* tag= */ null, taskId);
        assertNotNull(notification);
        assertEquals(
                context.getString(titleRes),
                notification.extras.getString(Notification.EXTRA_TITLE));
        assertEquals(
                context.getString(bodyRes, taskTitle),
                notification.extras.getString(Notification.EXTRA_TEXT));
        CharSequence expectedChip = statusChipRes == 0 ? null : context.getString(statusChipRes);
        assertEquals(
                expectedChip,
                notification.extras.getCharSequence(
                        ActorNotificationFactory.EXTRA_SHORT_CRITICAL_TEXT));
    }

    @Test
    public void
            testWaitingOnUserTimeout_PostsNoResponseWarning_ResumedAndPausedShowsWarningAgain() {
        String taskTitle = "Task 1";
        ActorTask task = createTask(1, taskTitle);

        transitionTask(task, ActorTaskState.WAITING_ON_USER);
        assertPinnedNotification(
                1,
                R.string.actor_notification_title_check_your_task,
                R.string.actor_notification_body_user_input,
                taskTitle,
                R.string.actor_notification_live_status_review);

        ShadowLooper.idleMainLooper(
                ActorTaskTimeoutParameters.getNeedsUserInputTimeoutMs(), TimeUnit.MILLISECONDS);

        assertPinnedNotification(
                1,
                R.string.actor_notification_title_will_stop_task,
                R.string.actor_notification_body_will_stop_task_no_response,
                taskTitle,
                R.string.actor_notification_live_status_review);

        transitionTask(task, ActorTaskState.ACTING);
        assertPinnedNotification(
                1,
                R.string.actor_notification_title_working_on_task,
                R.string.actor_notification_body_working,
                taskTitle,
                /* statusChipRes= */ 0);

        ShadowLooper.idleMainLooper(
                ActorTaskTimeoutParameters.getWarningTimeoutMs(), TimeUnit.MILLISECONDS);
        verify(mKeyedService, never()).stopTask(eq(1), anyInt());

        transitionTask(task, ActorTaskState.PAUSED_BY_USER);
        assertPinnedNotification(
                1,
                R.string.actor_notification_title_task_paused,
                R.string.actor_notification_body_paused,
                taskTitle,
                R.string.actor_notification_live_status_paused);

        ShadowLooper.idleMainLooper(
                ActorTaskTimeoutParameters.getPausedTimeoutMs(), TimeUnit.MILLISECONDS);

        assertPinnedNotification(
                1,
                R.string.actor_notification_title_will_stop_task,
                R.string.actor_notification_body_will_stop_task_long_running,
                taskTitle,
                R.string.actor_notification_live_status_review);
    }

    @Test
    public void testRunningTaskTimeout_AutoPausesToWarningAndStopsOnHardTimeout() {
        String taskTitle = "Task 1";
        ActorTask task = createTask(1, taskTitle);
        doAnswer(
                        invocation -> {
                            transitionTask(task, ActorTaskState.PAUSED_BY_ACTOR);
                            return null;
                        })
                .when(task)
                .pause();
        doAnswer(
                        invocation -> {
                            transitionTask(task, ActorTaskState.CANCELLED);
                            return null;
                        })
                .when(mKeyedService)
                .stopTask(eq(1), anyInt());

        transitionTask(task, ActorTaskState.ACTING);
        assertPinnedNotification(
                1,
                R.string.actor_notification_title_working_on_task,
                R.string.actor_notification_body_working,
                taskTitle,
                /* statusChipRes= */ 0);

        ShadowLooper.idleMainLooper(
                ActorTaskTimeoutParameters.getRunningTimeoutMs() / 2, TimeUnit.MILLISECONDS);
        transitionTask(task, ActorTaskState.REFLECTING);
        ShadowLooper.idleMainLooper(
                ActorTaskTimeoutParameters.getRunningTimeoutMs() / 2, TimeUnit.MILLISECONDS);

        verify(task).pause();
        assertPinnedNotification(
                1,
                R.string.actor_notification_title_will_stop_task,
                R.string.actor_notification_body_will_stop_task_long_running,
                taskTitle,
                R.string.actor_notification_live_status_review);

        ShadowLooper.idleMainLooper(
                ActorTaskTimeoutParameters.getWarningTimeoutMs(), TimeUnit.MILLISECONDS);

        verify(mKeyedService).stopTask(1, StoppedReason.TIMEOUT);
        assertPinnedNotification(
                1,
                R.string.actor_notification_title_task_stopped,
                R.string.actor_notification_body_stopped,
                taskTitle,
                R.string.actor_notification_live_status_stopped);
    }
}
