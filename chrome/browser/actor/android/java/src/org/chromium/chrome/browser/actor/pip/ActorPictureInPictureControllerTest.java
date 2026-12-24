// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor.pip;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.AdditionalMatchers.aryEq;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.PictureInPictureParams;
import android.app.RemoteAction;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.res.Configuration;
import android.os.Build;
import android.util.Size;
import android.widget.FrameLayout;

import androidx.activity.ComponentActivity;
import androidx.core.pip.PictureInPictureDelegate;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.UserDataHost;
import org.chromium.base.task.PostTask;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.actor.ActorKeyedService;
import org.chromium.chrome.browser.actor.ActorKeyedServiceFactory;
import org.chromium.chrome.browser.actor.ActorKeyedServiceFactoryJni;
import org.chromium.chrome.browser.actor.ActorMetrics;
import org.chromium.chrome.browser.actor.ActorTask;
import org.chromium.chrome.browser.actor.ActorTaskState;
import org.chromium.chrome.browser.actor.StoppedReason;
import org.chromium.chrome.browser.actor.foreground_service.ActorForegroundServiceManager;
import org.chromium.chrome.browser.actor.notifications.ActorBroadcastReceiver;
import org.chromium.chrome.browser.actor.notifications.ActorNotificationFactory;
import org.chromium.chrome.browser.actor.ui.R;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicKeyedService;
import org.chromium.chrome.browser.glic.GlicKeyedServiceFactory;
import org.chromium.chrome.browser.notifications.NotificationConstants;
import org.chromium.chrome.browser.notifications.channels.ChromeChannelDefinitions;
import org.chromium.chrome.browser.notifications.permissions.NotificationPermissionChangeNotifier;
import org.chromium.chrome.browser.notifications.permissions.NotificationPermissionChangeReceiver;
import org.chromium.chrome.browser.offscreen_rendering.OffscreenRenderingCaller;
import org.chromium.chrome.browser.offscreen_rendering.OffscreenRenderingManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileResolver;
import org.chromium.chrome.browser.profiles.ProfileResolverJni;
import org.chromium.chrome.browser.profiles.ProfileTokenUtils;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.components.browser_ui.notifications.NotificationProxyUtils;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.WindowAndroid;

import java.util.ArrayDeque;
import java.util.Collections;
import java.util.List;
import java.util.Queue;
import java.util.concurrent.TimeUnit;
import java.util.function.Supplier;

/** Unit tests for {@link ActorPictureInPictureController}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ActorPictureInPictureControllerTest {
    private static class TestActivity extends ComponentActivity {
        PictureInPictureParams mPictureInPictureParams;
        Runnable mOnSetPictureInPictureParams;
        int mSetPictureInPictureParamsCount;

        @Override
        public void setPictureInPictureParams(PictureInPictureParams params) {
            super.setPictureInPictureParams(params);
            mPictureInPictureParams = params;
            mSetPictureInPictureParamsCount++;
            if (mOnSetPictureInPictureParams != null) {
                Runnable callback = mOnSetPictureInPictureParams;
                mOnSetPictureInPictureParams = null;
                callback.run();
            }
        }
    }

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private Profile mProfile;
    @Mock private ActorKeyedService mActorService;
    @Mock private ActorKeyedServiceFactory.Natives mActorKeyedServiceFactoryJni;
    @Mock private GlicKeyedService mGlicKeyedService;
    @Mock private ActorPictureInPictureOverlayCoordinator mMockCoordinator;
    @Mock private ProfileResolver.Natives mProfileResolverJni;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private Callback<Boolean> mToggleGlicCallback;
    @Mock private OffscreenRenderingManager mOffscreenRenderingManager;
    @Mock private OffscreenRenderingManager.Hold mOffscreenHold;
    @Mock private Callback<Boolean> mOnPipChangedCallback;
    @Mock private Tab mTab;
    @Mock private WebContents mWebContents;
    @Mock private WindowAndroid mWindowAndroid;

    private ActivityController<TestActivity> mActivityController;
    private TestActivity mActivity;
    private Supplier<Profile> mProfileSupplier;
    private ActorPictureInPictureController mController;

    @Before
    public void setUp() {
        NotificationProxyUtils.setNotificationEnabledForTest(false);
        ActorKeyedServiceFactoryJni.setInstanceForTesting(mActorKeyedServiceFactoryJni);
        GlicKeyedServiceFactory.setForTesting(mGlicKeyedService);
        OffscreenRenderingManager.setInstanceForTesting(mOffscreenRenderingManager);

        Shadows.shadowOf(ContextUtils.getApplicationContext().getPackageManager())
                .setSystemFeature(PackageManager.FEATURE_PICTURE_IN_PICTURE, true);

        mActivityController = Robolectric.buildActivity(TestActivity.class).create();
        mActivity = mActivityController.get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);

        FrameLayout contentView = new FrameLayout(mActivity);
        contentView.setId(android.R.id.content);
        mActivity.setContentView(contentView);

        mProfileSupplier = () -> mProfile;

        mController =
                new ActorPictureInPictureController(
                        mActivity,
                        mProfileSupplier,
                        () -> mActivity.findViewById(android.R.id.content),
                        () -> mTabModelSelector,
                        () -> {},
                        mToggleGlicCallback,
                        new Size(1920, 1080),
                        mOnPipChangedCallback);
        mController.setOverlayCoordinatorForTesting(mMockCoordinator);

        ProfileResolverJni.setInstanceForTesting(mProfileResolverJni);
        when(mProfile.getBaseName()).thenReturn("Default");

        ActorKeyedServiceFactory.setForTesting(mActorService);

        when(mTab.getWebContents()).thenReturn(mWebContents);
        when(mTab.getUserDataHost()).thenReturn(new UserDataHost());
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(mWindowAndroid);
        when(mTabModelSelector.getTabById(anyInt())).thenReturn(mTab);
        when(mOffscreenRenderingManager.acquire(
                        eq(mWebContents),
                        anyInt(),
                        anyInt(),
                        eq(OffscreenRenderingCaller.ACTOR_PIP)))
                .thenReturn(mOffscreenHold);

        mActivityController.start().resume();
    }

    @After
    public void tearDown() {
        mController.destroy();
        DeviceInfo.resetIsDesktopForTesting();
        OffscreenRenderingManager.setInstanceForTesting(null);
    }

    private static void broadcastChannelBlockState(String channelId, boolean blocked) {
        Intent intent =
                new Intent(NotificationManager.ACTION_NOTIFICATION_CHANNEL_BLOCK_STATE_CHANGED);
        intent.putExtra(NotificationManager.EXTRA_NOTIFICATION_CHANNEL_ID, channelId);
        intent.putExtra(NotificationManager.EXTRA_BLOCKED_STATE, blocked);
        new NotificationPermissionChangeReceiver()
                .onReceive(ContextUtils.getApplicationContext(), intent);
    }

    private ActorTask createMockActorTask(int taskId, String title, @ActorTaskState int state) {
        ActorTask mockTask = mock(ActorTask.class);
        when(mockTask.getId()).thenReturn(taskId);
        when(mockTask.getTitle()).thenReturn(title);
        when(mockTask.getState()).thenReturn(state);
        when(mockTask.getLastActuatedTabId()).thenReturn(1);
        when(mActorService.getCurrentActiveTask()).thenReturn(mockTask);
        when(mActorService.getActiveTasksCount()).thenReturn(1);
        when(mActorService.getTask(taskId)).thenReturn(mockTask);
        return mockTask;
    }

    @Test
    public void testShouldEnterPip_Desktop_ReturnsFalse() {
        DeviceInfo.setIsDesktopForTesting(true);
        when(mActorService.getActiveTasksCount()).thenReturn(1);

        assertFalse(mController.shouldEnterPip());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testShouldEnterPip_Tablet_ReturnsTrue() {
        when(mActorService.getActiveTasksCount()).thenReturn(1);

        assertTrue(mController.shouldEnterPip());
    }

    @Test
    public void testShouldEnterPip_NoService() {
        ActorKeyedServiceFactory.setForTesting(null);
        assertFalse(mController.shouldEnterPip());
    }

    @Test
    public void testShouldEnterPip_NoActiveTasks() {
        when(mActorService.getActiveTasksCount()).thenReturn(0);
        assertFalse(mController.shouldEnterPip());
    }

    @Test
    public void testShouldEnterPip_ActiveTasks() {
        when(mActorService.getActiveTasksCount()).thenReturn(1);

        assertTrue(mController.shouldEnterPip());
    }

    @Test
    public void testOnPictureInPictureEvent_Entered_NoActiveTasks_DoesNotShowOverlay() {
        when(mActorService.getActiveTasksCount()).thenReturn(0);
        mController.onPictureInPictureEvent(PictureInPictureDelegate.Event.ENTERED, null);

        verify(mMockCoordinator, never()).setVisibility(true);
    }

    @Test
    public void testOnPictureInPictureEvent_Entered_ShowsOverlay() {
        ActorForegroundServiceManager manager = mock(ActorForegroundServiceManager.class);
        ActorForegroundServiceManager.setInstanceForTesting(manager);

        createMockActorTask(101, "Test Title", ActorTaskState.ACTING);
        mController.onPictureInPictureEvent(PictureInPictureDelegate.Event.ENTERED, null);

        verify(mMockCoordinator).setVisibility(true);
        verify(mMockCoordinator).updateTitle("Test Title");
        verify(mMockCoordinator).updateStatus(ActorTaskState.ACTING);
        verify(mMockCoordinator, never()).destroy();
        verify(manager).resendWorkingNotifications();
    }

    @Test
    public void testOnPictureInPictureEvent_Exited_HidesOverview() {
        Runnable mockHideTabSwitcher = mock(Runnable.class);
        mController.destroy();
        mController =
                new ActorPictureInPictureController(
                        mActivity,
                        mProfileSupplier,
                        () -> mActivity.findViewById(android.R.id.content),
                        () -> mTabModelSelector,
                        mockHideTabSwitcher,
                        mToggleGlicCallback,
                        new Size(1920, 1080),
                        mOnPipChangedCallback);

        createMockActorTask(101, "Task", ActorTaskState.ACTING);
        Tab mockTab = mock(Tab.class);
        when(mTabModelSelector.getTabById(1)).thenReturn(mockTab);

        mController.setInActorPiPForTesting(true);
        mController.onPictureInPictureEvent(PictureInPictureDelegate.Event.EXITED, null);

        // Allow the delayed tab selection task to run.
        ShadowLooper.idleMainLooper();

        verify(mockHideTabSwitcher).run();
        verify(mToggleGlicCallback).onResult(true);
    }

    @Test
    public void testOnPictureInPictureEvent_Exited_HidesOverlay() {
        mController.setInActorPiPForTesting(true);
        mController.onPictureInPictureEvent(PictureInPictureDelegate.Event.EXITED, null);
        verify(mMockCoordinator).setVisibility(false);
    }

    @Test
    public void testExitPip_WithNonActorIntent_SkipsTabSelection() {
        Runnable mockHideTabSwitcher = mock(Runnable.class);
        mController.destroy();
        mController =
                new ActorPictureInPictureController(
                        mActivity,
                        mProfileSupplier,
                        () -> mActivity.findViewById(android.R.id.content),
                        () -> mTabModelSelector,
                        mockHideTabSwitcher,
                        mToggleGlicCallback,
                        new Size(1920, 1080),
                        mOnPipChangedCallback);

        // Enter PiP
        mController.setInActorPiPForTesting(true);

        // Receive a non-actor intent while in PiP
        Intent nonActorIntent = new Intent();
        nonActorIntent.putExtra(ActorNotificationFactory.EXTRA_SHOW_ACTOR_CONTROL, false);
        mController.onNewIntent(nonActorIntent);

        // Exit PiP
        mController.onPictureInPictureEvent(PictureInPictureDelegate.Event.EXITED, null);

        // Run delayed task
        ShadowLooper.idleMainLooper();

        // Verify tab selection was skipped
        verify(mockHideTabSwitcher, never()).run();
        verify(mToggleGlicCallback, never()).onResult(any());
    }

    @Test
    public void testExitPip_ManualExpand_PerformsTabSelection() {
        Runnable mockHideTabSwitcher = mock(Runnable.class);
        mController.destroy();
        mController =
                new ActorPictureInPictureController(
                        mActivity,
                        mProfileSupplier,
                        () -> mActivity.findViewById(android.R.id.content),
                        () -> mTabModelSelector,
                        mockHideTabSwitcher,
                        mToggleGlicCallback,
                        new Size(1920, 1080),
                        mOnPipChangedCallback);

        createMockActorTask(101, "Task", ActorTaskState.ACTING);

        // Enter PiP
        mController.setInActorPiPForTesting(true);

        // Exit PiP (No intent received -> Manual expand)
        mController.onPictureInPictureEvent(PictureInPictureDelegate.Event.EXITED, null);

        // Run delayed task
        ShadowLooper.idleMainLooper();

        // Verify tab selection was performed
        verify(mockHideTabSwitcher).run();
        verify(mToggleGlicCallback).onResult(true);
    }

    @Test
    public void testExitPip_WithActorIntent_PerformsTabSelection() {
        Runnable mockHideTabSwitcher = mock(Runnable.class);
        mController.destroy();
        mController =
                new ActorPictureInPictureController(
                        mActivity,
                        mProfileSupplier,
                        () -> mActivity.findViewById(android.R.id.content),
                        () -> mTabModelSelector,
                        mockHideTabSwitcher,
                        mToggleGlicCallback,
                        new Size(1920, 1080),
                        mOnPipChangedCallback);

        createMockActorTask(101, "Task", ActorTaskState.ACTING);

        // Enter PiP
        mController.setInActorPiPForTesting(true);

        // Receive an actor intent while in PiP
        Intent actorIntent = new Intent();
        actorIntent.putExtra(ActorNotificationFactory.EXTRA_SHOW_ACTOR_CONTROL, true);
        mController.onNewIntent(actorIntent);

        // Exit PiP
        mController.onPictureInPictureEvent(PictureInPictureDelegate.Event.EXITED, null);

        // Run delayed task
        ShadowLooper.idleMainLooper();

        // Verify tab selection was performed
        verify(mockHideTabSwitcher).run();
        verify(mToggleGlicCallback).onResult(true);
    }

    @Test
    public void testEnterPip_CancelsPendingTabSelection() {
        Runnable mockHideTabSwitcher = mock(Runnable.class);
        mController.destroy();
        mController =
                new ActorPictureInPictureController(
                        mActivity,
                        mProfileSupplier,
                        () -> mActivity.findViewById(android.R.id.content),
                        () -> mTabModelSelector,
                        mockHideTabSwitcher,
                        mToggleGlicCallback,
                        new Size(1920, 1080),
                        mOnPipChangedCallback);

        createMockActorTask(101, "Task", ActorTaskState.ACTING);

        // Enter PiP
        mController.setInActorPiPForTesting(true);

        // Exit PiP -> Posts tab selection
        mController.onPictureInPictureEvent(PictureInPictureDelegate.Event.EXITED, null);

        // Immediately Enter PiP again
        mController.onPictureInPictureEvent(PictureInPictureDelegate.Event.ENTERED, null);

        // Run delayed tasks
        ShadowLooper.idleMainLooper();

        // Verify tab selection was NOT performed
        verify(mockHideTabSwitcher, never()).run();
        verify(mToggleGlicCallback, never()).onResult(any());
    }

    @Test
    public void testOnTaskStateChanged_UpdatesOverlayWhenInPip() {
        createMockActorTask(101, "Shopping Task", ActorTaskState.CREATED);

        mController.onPictureInPictureEvent(PictureInPictureDelegate.Event.ENTERED, null);

        verify(mMockCoordinator).updateTitle("Shopping Task");
        clearInvocations(mActorService);

        // Change state
        int newState = ActorTaskState.ACTING;
        mController.onTaskStateChanged(123, newState);

        verify(mMockCoordinator).updateStatus(newState);
        verify(mMockCoordinator, times(1)).updateTitle(any());
        // Verify updatePipState() runs once per state change (not duplicated by overlay update).
        verify(mActorService, times(1)).getCurrentActiveTask();
    }

    @Test
    public void testAttemptPictureInPicture_Success() {
        when(mActorService.getActiveTasksCount()).thenReturn(1);

        mController.attemptPictureInPicture();

        assertTrue(mActivity.isInPictureInPictureMode());
    }

    @Test
    public void testAttemptPictureInPicture_NoTasks() {
        mController.attemptPictureInPicture();

        assertFalse(mActivity.isInPictureInPictureMode());
    }

    @Test
    public void testDestroy_StopsTasksAndRemovesObserver() {
        mController.shouldEnterPip(); // Initialize service
        ActorTask mockTask = createMockActorTask(101, "Test Title", ActorTaskState.ACTING);
        when(mActorService.getActiveTasks()).thenReturn(Collections.singletonList(mockTask));

        mController.onPictureInPictureEvent(PictureInPictureDelegate.Event.ENTERED, null);
        mController.destroy();

        verify(mMockCoordinator).destroy();
        verify(mActorService).stopTask(101, StoppedReason.SHUTDOWN);
        verify(mActorService).removeObserver(mController);
    }

    @Test
    public void testOnTaskStateChanged_ExitsPipWhenNoTasks_Delayed() {
        mController.setOverlayCoordinatorForTesting(mMockCoordinator);

        // Setup active task before entering PiP so shouldEnterPip() is true
        ActorTask mockTask = createMockActorTask(101, "Test Title", ActorTaskState.ACTING);

        // Enter PiP
        mController.onPictureInPictureEvent(PictureInPictureDelegate.Event.ENTERED, null);

        // Task finishes
        when(mockTask.isCompleted()).thenReturn(true);
        when(mockTask.getState()).thenReturn(ActorTaskState.FINISHED);
        when(mActorService.getActiveTasksCount()).thenReturn(0);

        var exitWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Actor.Pip.ExitReason", ActorMetrics.ActorPipExitReason.COMPLETED);
        var durationWatcher =
                HistogramWatcher.newBuilder().expectAnyRecord("Actor.Pip.Duration").build();

        mController.onTaskStateChanged(101, ActorTaskState.FINISHED);

        // Should NOT exit immediately
        assertFalse(Shadows.shadowOf(mActivity).isTaskMovedToBack());

        // Advance time by 1 hour
        ShadowLooper.idleMainLooper(1, TimeUnit.MINUTES);

        exitWatcher.assertExpected();
        durationWatcher.assertExpected();

        // Now it should exit
        assertTrue(Shadows.shadowOf(mActivity).isTaskMovedToBack());
        verify(mMockCoordinator).setVisibility(false);
    }

    @Test
    public void testDestroy_RemovesPipEventListener() {
        createMockActorTask(101, "Test Title", ActorTaskState.ACTING);

        // Precondition: PiP mode callbacks from the Activity reach the controller before destroy().
        mActivity.onPictureInPictureModeChanged(true, new Configuration());
        ShadowLooper.idleMainLooper();
        verify(mOnPipChangedCallback, times(1)).onResult(true);
        verify(mOffscreenRenderingManager, times(1))
                .acquire(mWebContents, 1920, 1080, OffscreenRenderingCaller.ACTOR_PIP);
        verify(mActorService, times(1)).addObserver(mController);

        mController.destroy();

        mActivity.onPictureInPictureModeChanged(true, new Configuration());
        ShadowLooper.idleMainLooper();
        verify(mOnPipChangedCallback, times(1)).onResult(true);
        verify(mOffscreenRenderingManager, times(1))
                .acquire(mWebContents, 1920, 1080, OffscreenRenderingCaller.ACTOR_PIP);
        verify(mActorService, times(1)).addObserver(mController);
    }

    @Test
    public void testCreateIntentForPauseResumeAction() {
        int taskId = 42;
        String action = "test_action";

        Intent intent = mController.createIntentForPauseResumeAction(taskId, action);

        assertEquals(action, intent.getAction());
        assertNotNull(intent.getComponent());
        assertEquals(mActivity.getPackageName(), intent.getComponent().getPackageName());
        assertEquals(ActorBroadcastReceiver.class.getName(), intent.getComponent().getClassName());
        assertEquals(taskId, intent.getIntExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, -1));
        assertEquals(
                ActorMetrics.ActorPauseResumeSource.PIP,
                intent.getIntExtra(NotificationConstants.EXTRA_ACTOR_PAUSE_RESUME_SOURCE, -1));
        assertTrue(ProfileTokenUtils.hasProfileToken(intent));
        assertNotNull(intent.getIdentifier());
        assertEquals(ProfileTokenUtils.getProfileToken(intent), intent.getIdentifier());
    }

    @Test
    public void testRapidTaskStateChanges_SerializesCommitsInOrder() {
        // Drain the constructor's initial commit before intercepting background tasks.
        RobolectricUtil.runAllBackgroundAndUi();

        Queue<Runnable> queuedTasks = new ArrayDeque<>();
        PostTask.setPrenativeThreadPoolExecutorForTesting(queuedTasks::add);

        createMockActorTask(101, "Task", ActorTaskState.ACTING);
        mController.onTaskStateChanged(101, ActorTaskState.ACTING);
        assertEquals(1, queuedTasks.size());

        boolean[] reentrantUpdateTriggered = new boolean[1];
        mActivity.mOnSetPictureInPictureParams =
                () -> {
                    reentrantUpdateTriggered[0] = true;
                    createMockActorTask(101, "Task", ActorTaskState.PAUSED_BY_USER);
                    mController.onTaskStateChanged(101, ActorTaskState.PAUSED_BY_USER);
                    // A sequenced runner must wait for the in-flight setPictureInPictureParams
                    // call to finish before dispatching the next commit to the thread pool.
                    assertTrue(queuedTasks.isEmpty());
                };

        queuedTasks.remove().run();
        assertTrue(reentrantUpdateTriggered[0]);
        assertNotNull(mActivity.mPictureInPictureParams);
        List<RemoteAction> actingActions = mActivity.mPictureInPictureParams.getActions();
        assertEquals(1, actingActions.size());
        assertEquals(
                mActivity.getString(R.string.actor_pip_working_status),
                actingActions.get(0).getTitle());

        assertEquals(1, queuedTasks.size());
        queuedTasks.remove().run();
        assertTrue(queuedTasks.isEmpty());

        List<RemoteAction> pausedActions = mActivity.mPictureInPictureParams.getActions();
        assertEquals(1, pausedActions.size());
        assertEquals(
                mActivity.getString(R.string.actor_pip_paused_status),
                pausedActions.get(0).getTitle());
    }

    @Test
    public void testUpdatePausePlayActions_DistinctPendingIntentsPerTask() {
        createMockActorTask(101, "Task 1", ActorTaskState.ACTING);
        mController.updatePipState();
        RobolectricUtil.runAllBackgroundAndUi();
        PendingIntent pendingIntent1 =
                mActivity.mPictureInPictureParams.getActions().get(0).getActionIntent();

        createMockActorTask(202, "Task 2", ActorTaskState.ACTING);
        mController.updatePipState();
        RobolectricUtil.runAllBackgroundAndUi();
        PendingIntent pendingIntent2 =
                mActivity.mPictureInPictureParams.getActions().get(0).getActionIntent();

        assertNotEquals(pendingIntent1, pendingIntent2);
        assertEquals(101, Shadows.shadowOf(pendingIntent1).getRequestCode());
        assertEquals(202, Shadows.shadowOf(pendingIntent2).getRequestCode());
        assertEquals(
                101,
                Shadows.shadowOf(pendingIntent1)
                        .getSavedIntent()
                        .getIntExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, -1));
        assertEquals(
                202,
                Shadows.shadowOf(pendingIntent2)
                        .getSavedIntent()
                        .getIntExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, -1));

        // Updating the same task and action reuses the existing PendingIntent.
        mController.updatePipState();
        RobolectricUtil.runAllBackgroundAndUi();
        PendingIntent pendingIntent2Again =
                mActivity.mPictureInPictureParams.getActions().get(0).getActionIntent();
        assertSame(pendingIntent2, pendingIntent2Again);

        // Switching the same task between pause and resume produces distinct PendingIntents.
        createMockActorTask(202, "Task 2", ActorTaskState.PAUSED_BY_USER);
        mController.updatePipState();
        RobolectricUtil.runAllBackgroundAndUi();
        PendingIntent resumePendingIntent =
                mActivity.mPictureInPictureParams.getActions().get(0).getActionIntent();
        assertNotEquals(pendingIntent2, resumePendingIntent);
        assertEquals(202, Shadows.shadowOf(resumePendingIntent).getRequestCode());
        assertEquals(
                NotificationConstants.ACTION_ACTOR_PAUSE,
                Shadows.shadowOf(pendingIntent2).getSavedIntent().getAction());
        assertEquals(
                NotificationConstants.ACTION_ACTOR_RESUME,
                Shadows.shadowOf(resumePendingIntent).getSavedIntent().getAction());
    }

    @Test
    public void testUpdatePausePlayActions_DistinctPendingIntentsPerProfile() {
        Profile otherProfile = mock(Profile.class);
        when(otherProfile.getBaseName()).thenReturn("Profile 1");
        byte[] profileToken = new byte[] {0x0a, 0x07, 'D', 'e', 'f', 'a', 'u', 'l', 't'};
        byte[] otherProfileToken =
                new byte[] {0x0a, 0x09, 'P', 'r', 'o', 'f', 'i', 'l', 'e', ' ', '1'};

        ActivityController<TestActivity> otherActivityController =
                Robolectric.buildActivity(TestActivity.class).create();
        TestActivity otherActivity = otherActivityController.get();
        otherActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        FrameLayout otherContentView = new FrameLayout(otherActivity);
        otherContentView.setId(android.R.id.content);
        otherActivity.setContentView(otherContentView);
        ActorPictureInPictureController otherController =
                new ActorPictureInPictureController(
                        otherActivity,
                        () -> otherProfile,
                        () -> otherActivity.findViewById(android.R.id.content),
                        () -> mTabModelSelector,
                        () -> {},
                        mToggleGlicCallback,
                        new Size(1920, 1080),
                        mOnPipChangedCallback);
        otherActivityController.start().resume();

        try {
            createMockActorTask(101, "Task", ActorTaskState.ACTING);
            mController.updatePipState();
            RobolectricUtil.runAllBackgroundAndUi();
            PendingIntent pendingIntent1 =
                    mActivity.mPictureInPictureParams.getActions().get(0).getActionIntent();

            otherController.updatePipState();
            RobolectricUtil.runAllBackgroundAndUi();
            PendingIntent pendingIntent2 =
                    otherActivity.mPictureInPictureParams.getActions().get(0).getActionIntent();

            assertNotEquals(pendingIntent1, pendingIntent2);
            assertEquals(101, Shadows.shadowOf(pendingIntent1).getRequestCode());
            assertEquals(101, Shadows.shadowOf(pendingIntent2).getRequestCode());

            Intent savedIntent1 = Shadows.shadowOf(pendingIntent1).getSavedIntent();
            Intent savedIntent2 = Shadows.shadowOf(pendingIntent2).getSavedIntent();
            assertNotNull(savedIntent1.getIdentifier());
            assertNotNull(savedIntent2.getIdentifier());
            assertNotEquals(savedIntent1.getIdentifier(), savedIntent2.getIdentifier());
            ProfileTokenUtils.retrieveProfileFromIntent(savedIntent1, p -> {});
            ProfileTokenUtils.retrieveProfileFromIntent(savedIntent2, p -> {});
            verify(mProfileResolverJni).resolveProfileFromBytes(aryEq(profileToken), any());
            verify(mProfileResolverJni).resolveProfileFromBytes(aryEq(otherProfileToken), any());
        } finally {
            otherActivityController.pause().stop().destroy();
            otherController.destroy();
        }
    }

    @Test
    public void testUpdatePausePlayActions_ShowingPause() {
        createMockActorTask(101, "Task", ActorTaskState.ACTING);
        mController.updatePipState();
        RobolectricUtil.runAllBackgroundAndUi();

        assertNotNull(mActivity.mPictureInPictureParams);
        List<RemoteAction> actions = mActivity.mPictureInPictureParams.getActions();
        assertEquals(1, actions.size());
        assertEquals(
                mActivity.getString(R.string.actor_pip_working_status), actions.get(0).getTitle());
    }

    @Test
    public void testUpdatePausePlayActions_ShowingPlay() {
        createMockActorTask(101, "Task", ActorTaskState.PAUSED_BY_USER);

        mController.updatePipState();
        RobolectricUtil.runAllBackgroundAndUi();

        assertNotNull(mActivity.mPictureInPictureParams);
        List<RemoteAction> actions = mActivity.mPictureInPictureParams.getActions();
        assertEquals(1, actions.size());
        assertEquals(
                mActivity.getString(R.string.actor_pip_paused_status), actions.get(0).getTitle());
    }

    @Test
    public void testUpdatePausePlayActions_WaitingOnUser_Hidden() {
        createMockActorTask(101, "Task", ActorTaskState.WAITING_ON_USER);

        mController.updatePipState();
        RobolectricUtil.runAllBackgroundAndUi();

        assertNotNull(mActivity.mPictureInPictureParams);
        List<RemoteAction> actions = mActivity.mPictureInPictureParams.getActions();
        assertTrue(actions.isEmpty());
    }

    @Test
    public void testUpdatePausePlayActions_TaskFinished_ClearsPauseAction() {
        createMockActorTask(101, "Task", ActorTaskState.ACTING);
        mController.updatePipState();
        RobolectricUtil.runAllBackgroundAndUi();
        assertNotNull(mActivity.mPictureInPictureParams);
        assertEquals(1, mActivity.mPictureInPictureParams.getActions().size());

        when(mActorService.getActiveTasksCount()).thenReturn(0);
        when(mActorService.getCurrentActiveTask()).thenReturn(null);
        mController.onTaskStateChanged(101, ActorTaskState.FINISHED);
        RobolectricUtil.runAllBackgroundAndUi();

        assertNotNull(mActivity.mPictureInPictureParams);
        assertTrue(mActivity.mPictureInPictureParams.getActions().isEmpty());
    }

    @Test
    public void testDestroy_LeavesEmptyActions() {
        createMockActorTask(101, "Task", ActorTaskState.ACTING);
        mController.updatePipState();
        RobolectricUtil.runAllBackgroundAndUi();
        assertNotNull(mActivity.mPictureInPictureParams);
        assertEquals(1, mActivity.mPictureInPictureParams.getActions().size());

        mController.destroy();
        RobolectricUtil.runAllBackgroundAndUi();
        assertNotNull(mActivity.mPictureInPictureParams);
        assertTrue(mActivity.mPictureInPictureParams.getActions().isEmpty());
    }

    @Test
    public void testGetActiveTaskLastActuatedTabId() {
        // Service is null.
        ActorKeyedServiceFactory.setForTesting(null);
        assertEquals(Tab.INVALID_TAB_ID, mController.getActiveTaskLastActuatedTabId());
        ActorKeyedServiceFactory.setForTesting(mActorService);

        // No active task.
        when(mActorService.getCurrentActiveTask()).thenReturn(null);
        assertEquals(Tab.INVALID_TAB_ID, mController.getActiveTaskLastActuatedTabId());

        // Task has no last actuated tab.
        ActorTask mockTask = createMockActorTask(101, "Task", ActorTaskState.ACTING);
        when(mockTask.getLastActuatedTabId()).thenReturn(Tab.INVALID_TAB_ID);
        assertEquals(Tab.INVALID_TAB_ID, mController.getActiveTaskLastActuatedTabId());

        // Task has a last actuated tab.
        when(mockTask.getLastActuatedTabId()).thenReturn(1);
        assertEquals(1, mController.getActiveTaskLastActuatedTabId());

        // Task switches to a second actuated tab.
        when(mockTask.getLastActuatedTabId()).thenReturn(2);
        assertEquals(2, mController.getActiveTaskLastActuatedTabId());
    }

    @Test
    public void testEnterPip_StartsOffscreenRendering() {
        createMockActorTask(101, "Test Title", ActorTaskState.ACTING);
        mController.onPictureInPictureEvent(PictureInPictureDelegate.Event.ENTERED, null);

        verify(mOffscreenRenderingManager)
                .acquire(mWebContents, 1920, 1080, OffscreenRenderingCaller.ACTOR_PIP);
        verify(mOnPipChangedCallback).onResult(true);
    }

    @Test
    public void testEnterPip_ConsecutiveEvents_AcquiresNewHoldBeforeClosingPrevious() {
        OffscreenRenderingManager.Hold firstHold = mock(OffscreenRenderingManager.Hold.class);
        OffscreenRenderingManager.Hold secondHold = mock(OffscreenRenderingManager.Hold.class);
        when(mOffscreenRenderingManager.acquire(
                        mWebContents, 1920, 1080, OffscreenRenderingCaller.ACTOR_PIP))
                .thenReturn(firstHold)
                .thenReturn(secondHold);

        createMockActorTask(101, "Test Title", ActorTaskState.ACTING);
        mController.onPictureInPictureEvent(PictureInPictureDelegate.Event.ENTERED, null);
        mController.onPictureInPictureEvent(PictureInPictureDelegate.Event.ENTERED, null);

        InOrder inOrder = inOrder(mOffscreenRenderingManager, firstHold);
        inOrder.verify(mOffscreenRenderingManager, times(2))
                .acquire(mWebContents, 1920, 1080, OffscreenRenderingCaller.ACTOR_PIP);
        inOrder.verify(firstHold).close();
        verify(secondHold, never()).close();
    }

    @Test
    public void testExitPip_StopsOffscreenRendering() {
        createMockActorTask(101, "Test Title", ActorTaskState.ACTING);
        // Enter first to set mActingTab and mOriginalWindow
        mController.onPictureInPictureEvent(PictureInPictureDelegate.Event.ENTERED, null);

        mController.onPictureInPictureEvent(PictureInPictureDelegate.Event.EXITED, null);

        verify(mOffscreenHold).close();
        verify(mOnPipChangedCallback).onResult(false);
    }

    @Test
    public void testDestroy_InPip_StopsOnlyActingTabOffscreenRendering() {
        createMockActorTask(101, "Test Title", ActorTaskState.ACTING);
        mController.onPictureInPictureEvent(PictureInPictureDelegate.Event.ENTERED, null);

        mController.destroy();

        verify(mOffscreenHold).close();
    }

    @Test
    public void testOnTaskStateChanged_Completed_StopsOffscreenRendering() {
        createMockActorTask(101, "Test Title", ActorTaskState.ACTING);
        mController.onPictureInPictureEvent(PictureInPictureDelegate.Event.ENTERED, null);

        // Task finishes
        ActorTask mockTask = createMockActorTask(101, "Test Title", ActorTaskState.FINISHED);
        when(mockTask.isCompleted()).thenReturn(true);
        when(mActorService.getTask(101)).thenReturn(mockTask);

        mController.onTaskStateChanged(101, ActorTaskState.FINISHED);

        verify(mOffscreenHold).close();
        verify(mOnPipChangedCallback).onResult(false);
    }

    @Test
    public void testExitPip_Expand_RecordsMetrics() {
        createMockActorTask(101, "Task", ActorTaskState.ACTING);
        mController.onPictureInPictureEvent(PictureInPictureDelegate.Event.ENTERED, null);

        var exitWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Actor.Pip.ExitReason", ActorMetrics.ActorPipExitReason.EXPAND);
        var durationWatcher =
                HistogramWatcher.newBuilder().expectAnyRecord("Actor.Pip.Duration").build();

        mController.onPictureInPictureEvent(PictureInPictureDelegate.Event.EXITED, null);

        ShadowLooper.idleMainLooper();

        exitWatcher.assertExpected();
        durationWatcher.assertExpected();
    }

    @Test
    public void testExitPip_Close_RecordsMetrics() {
        createMockActorTask(101, "Task", ActorTaskState.ACTING);
        mController.onPictureInPictureEvent(PictureInPictureDelegate.Event.ENTERED, null);

        // Set lifecycle to background to simulate CLOSE
        mActivityController.pause().stop();

        var exitWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Actor.Pip.ExitReason", ActorMetrics.ActorPipExitReason.CLOSE);
        var durationWatcher =
                HistogramWatcher.newBuilder().expectAnyRecord("Actor.Pip.Duration").build();

        mController.onPictureInPictureEvent(PictureInPictureDelegate.Event.EXITED, null);
        ShadowLooper.idleMainLooper();

        exitWatcher.assertExpected();
        durationWatcher.assertExpected();
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S)
    @EnableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
    public void testUpdatePipState_NotificationsRegranted_DisablesPipWithoutStoppingTasks() {
        ActorTask mockTask = createMockActorTask(101, "Task", ActorTaskState.ACTING);
        when(mActorService.getActiveTasks()).thenReturn(Collections.singletonList(mockTask));

        assertTrue(mController.shouldEnterPip());
        mController.updatePipState();
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(mActivity.mPictureInPictureParams.isAutoEnterEnabled());
        assertEquals(1, mActivity.mPictureInPictureParams.getActions().size());

        NotificationProxyUtils.setNotificationEnabledForTest(true);

        assertFalse(mController.shouldEnterPip());
        mController.updatePipState();
        RobolectricUtil.runAllBackgroundAndUi();
        assertFalse(mActivity.mPictureInPictureParams.isAutoEnterEnabled());
        assertTrue(mActivity.mPictureInPictureParams.getActions().isEmpty());
        int disabledParamsCount = mActivity.mSetPictureInPictureParamsCount;
        mController.updatePipState();
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(disabledParamsCount, mActivity.mSetPictureInPictureParamsCount);
        verify(mActorService, never()).stopTask(anyInt(), anyInt());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
    public void testDestroy_BackgroundActuationEnabled_DoesNotStopActiveTasks() {
        mController.shouldEnterPip();
        ActorTask mockTask = createMockActorTask(101, "Task", ActorTaskState.ACTING);
        when(mActorService.getActiveTasks()).thenReturn(Collections.singletonList(mockTask));
        NotificationProxyUtils.setNotificationEnabledForTest(true);

        mController.destroy();

        verify(mActorService, never()).stopTask(anyInt(), anyInt());
        verify(mActorService).removeObserver(mController);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
    public void testDestroy_BackgroundActuationDisabled_StopsActiveTasks() {
        mController.shouldEnterPip();
        ActorTask mockTask = createMockActorTask(101, "Task", ActorTaskState.ACTING);
        when(mActorService.getActiveTasks()).thenReturn(Collections.singletonList(mockTask));

        mController.destroy();

        verify(mActorService).stopTask(101, StoppedReason.SHUTDOWN);
        verify(mActorService).removeObserver(mController);
    }

    @Test
    public void testUpdatePipState_AlreadyDisabled_SkipsPipDelegateCommit() {
        RobolectricUtil.runAllBackgroundAndUi();
        int initialParamsCount = mActivity.mSetPictureInPictureParamsCount;

        mController.updatePipState();
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(initialParamsCount, mActivity.mSetPictureInPictureParamsCount);
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S)
    @EnableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
    public void testNotificationPermissionGranted_DisablesAutoEnterPip() {
        createMockActorTask(101, "Task", ActorTaskState.ACTING);
        mController.onTaskStateChanged(101, ActorTaskState.ACTING);
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(mActivity.mPictureInPictureParams.isAutoEnterEnabled());
        assertEquals(1, mActivity.mPictureInPictureParams.getActions().size());

        NotificationProxyUtils.setNotificationEnabledForTest(true);
        NotificationPermissionChangeNotifier.notifyAppNotificationPermissionChanged(true);
        RobolectricUtil.runAllBackgroundAndUi();

        assertFalse(mActivity.mPictureInPictureParams.isAutoEnterEnabled());
        assertTrue(mActivity.mPictureInPictureParams.getActions().isEmpty());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S)
    @EnableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
    public void testNotificationPermissionGrantedInPip_KeepsPipActions() {
        createMockActorTask(101, "Task", ActorTaskState.ACTING);
        mController.onTaskStateChanged(101, ActorTaskState.ACTING);
        RobolectricUtil.runAllBackgroundAndUi();
        mController.setInActorPiPForTesting(true);
        int paramsCount = mActivity.mSetPictureInPictureParamsCount;

        NotificationProxyUtils.setNotificationEnabledForTest(true);
        NotificationPermissionChangeNotifier.notifyAppNotificationPermissionChanged(true);
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(paramsCount, mActivity.mSetPictureInPictureParamsCount);
        assertEquals(1, mActivity.mPictureInPictureParams.getActions().size());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S)
    @EnableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
    public void testNotificationPermissionRevoked_ReenablesAutoEnterPip() {
        NotificationProxyUtils.setNotificationEnabledForTest(true);
        createMockActorTask(101, "Task", ActorTaskState.ACTING);
        mController.onTaskStateChanged(101, ActorTaskState.ACTING);
        RobolectricUtil.runAllBackgroundAndUi();
        assertFalse(mController.shouldEnterPip());

        NotificationProxyUtils.setNotificationEnabledForTest(false);
        NotificationPermissionChangeNotifier.notifyAppNotificationPermissionChanged(false);
        RobolectricUtil.runAllBackgroundAndUi();

        assertNotNull(mActivity.mPictureInPictureParams);
        assertTrue(mActivity.mPictureInPictureParams.isAutoEnterEnabled());
        assertEquals(1, mActivity.mPictureInPictureParams.getActions().size());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S)
    @EnableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
    public void testOtherChannelChange_DoesNotRefreshPip() {
        createMockActorTask(101, "Task", ActorTaskState.ACTING);
        RobolectricUtil.runAllBackgroundAndUi();
        int paramsCount = mActivity.mSetPictureInPictureParamsCount;

        broadcastChannelBlockState(ChromeChannelDefinitions.ChannelId.BROWSER, /* blocked= */ true);
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(paramsCount, mActivity.mSetPictureInPictureParamsCount);
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S)
    @EnableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
    public void testActorChannelChange_RefreshesPip() {
        createMockActorTask(101, "Task", ActorTaskState.ACTING);
        RobolectricUtil.runAllBackgroundAndUi();

        broadcastChannelBlockState(ChromeChannelDefinitions.ChannelId.ACTOR, /* blocked= */ true);
        RobolectricUtil.runAllBackgroundAndUi();

        assertNotNull(mActivity.mPictureInPictureParams);
        assertTrue(mActivity.mPictureInPictureParams.isAutoEnterEnabled());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S)
    @EnableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
    public void testDestroy_StopsObservingNotificationPermission() {
        createMockActorTask(101, "Task", ActorTaskState.ACTING);
        mController.destroy();
        RobolectricUtil.runAllBackgroundAndUi();
        int paramsCount = mActivity.mSetPictureInPictureParamsCount;

        NotificationPermissionChangeNotifier.notifyAppNotificationPermissionChanged(false);
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(paramsCount, mActivity.mSetPictureInPictureParamsCount);
    }
}
