// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.timeout;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Notification;
import android.app.PendingIntent;
import android.content.Intent;

import androidx.test.filters.LargeTest;
import androidx.test.filters.MediumTest;
import androidx.test.runner.lifecycle.Stage;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.LaunchIntentDispatcher.ExternalTriggerDispatchResult;
import org.chromium.chrome.browser.actor.foreground_service.ActorForegroundServiceManager;
import org.chromium.chrome.browser.actor.notifications.ActorNotificationService;
import org.chromium.chrome.browser.document.ChromeLauncherActivity;
import org.chromium.chrome.browser.firstrun.FirstRunActivity;
import org.chromium.chrome.browser.firstrun.FirstRunActivityBase;
import org.chromium.chrome.browser.firstrun.FirstRunStatus;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.glic.GlicIntentConstants;
import org.chromium.chrome.browser.glic.GlicKeyedService;
import org.chromium.chrome.browser.glic.GlicKeyedService.GlicInvocationSource;
import org.chromium.chrome.browser.glic.GlicKeyedServiceFactory;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.ChromeTabbedActivityTestRule;
import org.chromium.components.browser_ui.notifications.BaseNotificationManagerProxyFactory;
import org.chromium.components.browser_ui.notifications.MockNotificationManagerProxy;
import org.chromium.components.browser_ui.notifications.MockNotificationManagerProxy.NotificationEntry;
import org.chromium.components.externalauth.ExternalAuthUtils;

/**
 * Sends the Gemini app's external trigger through the real {@code ChromeLauncherActivity} and
 * checks how Chrome routes it to a running actor task.
 */
@RunWith(ChromeJUnit4ClassRunner.class)
@EnableFeatures({
    ChromeFeatureList.GLIC,
    ChromeFeatureList.TAB_BOTTOM_SHEET,
    ChromeFeatureList.GLIC_BACKGROUND_TRIGGERING,
    ChromeFeatureList.ACTOR_NOTIFICATION_INTENT_ROUTING,
    // Skips the actuation and experimental triggering opt-ins, which the external trigger needs.
    "GlicExperimentalTriggeringOptInBypass"
})
@DisableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
@DoNotBatch(reason = "Tests intent handling which involves activity startup.")
public class GlicExternalTriggerIntegrationTest {
    private static final int TASK_ID = 51;
    private static final String CONVERSATION_ID = "conv-interrupt-1";
    private static final String DISPATCH_RESULT_HISTOGRAM =
            "Glic.Android.ExternalTriggerIntent.DispatchResult";

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public ChromeTabbedActivityTestRule mActivityTestRule = new ChromeTabbedActivityTestRule();

    @Mock private ActorKeyedService mActorKeyedService;
    @Mock private ActorTask.Natives mActorTaskJni;
    @Mock private GlicKeyedService mGlicKeyedService;
    private final MockNotificationManagerProxy mNotificationManager =
            new MockNotificationManagerProxy();
    private Tab mActingTab;

    @Before
    public void setUp() {
        // Accept any non-null caller so tests verify whether a calling package was supplied.
        ExternalAuthUtils.setInstanceForTesting(
                new ExternalAuthUtils() {
                    @Override
                    public boolean isGoogleSigned(String packageName) {
                        return packageName != null;
                    }
                });
    }

    @After
    public void tearDown() {
        ActorForegroundServiceManager.resetInstanceForTesting();
    }

    @Test
    @LargeTest
    @CommandLineFlags.Add(ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE)
    public void testInterrupt_ActingTask_RoutesToTaskTabOpensGlicAndKeepsNotification() {
        startWithTask(ActorTaskState.ACTING);
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        DISPATCH_RESULT_HISTOGRAM,
                        ExternalTriggerDispatchResult.ROUTED_TASK_INTERRUPT);

        sendTriggerForResult(CONVERSATION_ID);

        CriteriaHelper.pollUiThread(
                () -> mActivityTestRule.getActivityTab() == mActingTab,
                "The task's tab was not selected");
        verify(mGlicKeyedService, timeout(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL))
                .invokeWithConversation(
                        eq(mActingTab),
                        eq(CONVERSATION_ID),
                        eq(GlicInvocationSource.TOOLBAR_BUTTON));
        watcher.pollInstrumentationThreadUntilSatisfied();
        assertNotNull(getTaskNotification());
    }

    @Test
    @LargeTest
    @CommandLineFlags.Add(ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE)
    public void testInterrupt_UnknownConversation_DoesNotRoute() {
        startWithTask(ActorTaskState.FINISHED);
        Tab selectedTab = ThreadUtils.runOnUiThreadBlocking(mActivityTestRule::getActivityTab);
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        DISPATCH_RESULT_HISTOGRAM,
                        ExternalTriggerDispatchResult.TASK_INTERRUPT_TASK_NOT_FOUND);

        sendTriggerForResult("conv-unknown");

        // The launcher records the result and finishes in the same task, without starting
        // ChromeTabbedActivity, so one flush after the record is enough.
        watcher.pollInstrumentationThreadUntilSatisfied();
        ThreadUtils.runOnUiThreadBlocking(() -> {});
        assertEquals(
                selectedTab, ThreadUtils.runOnUiThreadBlocking(mActivityTestRule::getActivityTab));
        verify(mGlicKeyedService, never()).invokeWithConversation(any(), anyString(), anyInt());
        assertNotNull(getTaskNotification());
    }

    @Test
    @MediumTest
    @DisabledTest(message = "https://crbug.com/596232777")
    public void testTriggerBeforeFirstRun_IsReplayedAfterFirstRunWithoutCaller() throws Exception {
        // First run is checked before the external trigger, so the launcher hands the trigger to
        // first run as a PendingIntent and dispatches nothing yet. Chrome sends that PendingIntent
        // once first run completes, and the replay carries no calling package, so it fails the
        // signature check today.
        // TODO(crbug.com/585203398): Update this expectation once the routing migration decides how
        // such a trigger is handled.
        // Clear persisted FRE state left by earlier tests in the shard so FirstRunActivity opens.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    FirstRunStatus.setFirstRunFlowComplete(false);
                    FirstRunStatus.setFirstRunSkippedByPolicy(false);
                });
        FirstRunActivity firstRun = null;
        try {
            var whileFirstRunShows =
                    HistogramWatcher.newBuilder()
                            .expectNoRecords(DISPATCH_RESULT_HISTOGRAM)
                            .build();

            firstRun =
                    ApplicationTestUtils.waitForActivityWithClass(
                            FirstRunActivity.class,
                            Stage.CREATED,
                            () ->
                                    ContextUtils.getApplicationContext()
                                            .startActivity(
                                                    createTrigger(CONVERSATION_ID)
                                                            .addFlags(
                                                                    Intent
                                                                            .FLAG_ACTIVITY_NEW_TASK)));

            whileFirstRunShows.assertExpected();
            PendingIntent replay =
                    IntentUtils.safeGetParcelableExtra(
                            firstRun.getIntent(),
                            FirstRunActivityBase.EXTRA_FRE_COMPLETE_LAUNCH_INTENT);
            assertNotNull(replay);

            var afterFirstRun =
                    HistogramWatcher.newSingleRecordWatcher(
                            DISPATCH_RESULT_HISTOGRAM,
                            ExternalTriggerDispatchResult.REJECTED_NOT_GOOGLE_SIGNED);
            ThreadUtils.runOnUiThreadBlocking(() -> FirstRunStatus.setFirstRunFlowComplete(true));
            // Sent from first run, as FirstRunActivityBase#sendFirstRunCompleteIntent() does.
            replay.send(firstRun, /* code= */ 0, /* intent= */ null);
            afterFirstRun.pollInstrumentationThreadUntilSatisfied();
        } finally {
            if (firstRun != null) {
                ApplicationTestUtils.finishActivity(firstRun);
            }
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        FirstRunStatus.setFirstRunFlowComplete(false);
                        FirstRunStatus.setFirstRunSkippedByPolicy(false);
                    });
        }
    }

    private void startWithTask(@ActorTaskState int state) {
        GlicEnabling.setEnabledForTesting(true, /* forwardToNative= */ true);
        BaseNotificationManagerProxyFactory.setInstanceForTesting(mNotificationManager);
        ActorKeyedServiceFactory.setForTesting(mActorKeyedService);
        GlicKeyedServiceFactory.setForTesting(mGlicKeyedService);
        ActorTaskJni.setInstanceForTesting(mActorTaskJni);
        mActivityTestRule.startMainActivityOnBlankPage();
        mActingTab = mActivityTestRule.loadUrlInNewTab("about:blank");
        mActivityTestRule.loadUrlInNewTab("about:blank");
        postTaskNotification(state);
    }

    /** Posts the notification for a task on {@link #mActingTab}, as the service does. */
    private void postTaskNotification(@ActorTaskState int state) {
        // The task ID doubles as the fake native pointer.
        long nativeTaskPtr = TASK_ID;
        when(mActorTaskJni.getState(nativeTaskPtr)).thenReturn(state);
        when(mActorTaskJni.getLastActuatedTabId(nativeTaskPtr)).thenReturn(mActingTab.getId());
        when(mActorTaskJni.getTabs(nativeTaskPtr)).thenReturn(new int[] {mActingTab.getId()});
        when(mActorTaskJni.getCurrentActionName(nativeTaskPtr)).thenReturn("");
        Profile profile =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mActivityTestRule.getProfile(/* incognito= */ false));
        ActorTask task =
                new ActorTask(
                        nativeTaskPtr,
                        TASK_ID,
                        "Interrupted task",
                        profile,
                        CONVERSATION_ID,
                        /* isExperimentalTriggering= */ false);
        when(mActorKeyedService.getTask(TASK_ID)).thenReturn(task);
        when(mActorKeyedService.getTaskByConversationId(CONVERSATION_ID)).thenReturn(task);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        new ActorNotificationService(mActorKeyedService)
                                .updateNotificationForTask(
                                        TASK_ID,
                                        state,
                                        /* isTabVisible= */ false,
                                        /* isWarning= */ false));
    }

    private Notification getTaskNotification() {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    for (NotificationEntry entry : mNotificationManager.getNotifications()) {
                        if (entry.id == TASK_ID) return entry.notification;
                    }
                    return null;
                });
    }

    // Starting the trigger for a result gives the launcher a calling package to verify, as the
    // Gemini app does.
    private void sendTriggerForResult(String conversationId) {
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mActivityTestRule
                                .getActivity()
                                .startActivityForResult(
                                        createTrigger(conversationId), /* requestCode= */ 0));
    }

    private static Intent createTrigger(String conversationId) {
        return new Intent(GlicIntentConstants.ACTION_EXTERNAL_TRIGGERING)
                .setClass(ContextUtils.getApplicationContext(), ChromeLauncherActivity.class)
                .putExtra(GlicIntentConstants.EXTRA_CONVERSATION_ID, conversationId);
    }
}
