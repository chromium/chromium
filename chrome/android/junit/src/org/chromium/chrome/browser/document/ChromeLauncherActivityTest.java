// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.document;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.doThrow;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.ActivityManager;
import android.app.ActivityManager.AppTask;
import android.content.Context;
import android.content.Intent;
import android.content.res.Resources;
import android.net.Uri;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;

import org.chromium.base.ApkInfo;
import org.chromium.base.FakeTimeTestRule;
import org.chromium.base.IntentUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.actor.ActorKeyedService;
import org.chromium.chrome.browser.actor.ActorKeyedServiceFactory;
import org.chromium.chrome.browser.actor.ActorTask;
import org.chromium.chrome.browser.actor.ActorTaskState;
import org.chromium.chrome.browser.actor.foreground_service.ActorForegroundServiceController;
import org.chromium.chrome.browser.actor.notifications.ActorNotificationFactory;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.firstrun.FirstRunStatus;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicIntentConstants;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.multiwindow.MultiWindowTestUtils;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.notifications.NotificationConstants;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.SupportedProfileType;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabwindow.TabWindowInfo;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.browser.util.AndroidTaskUtils;
import org.chromium.chrome.browser.webapps.WebappLauncherActivity;
import org.chromium.webapk.lib.common.WebApkConstants;

import java.util.Collections;
import java.util.List;

/** Unit tests for {@link ChromeLauncherActivity}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ChromeLauncherActivityTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Rule public FakeTimeTestRule mFakeTimeTestRule = new FakeTimeTestRule();

    private static final int TEST_TAB_ID = 100;
    private static final int TEST_WINDOW_ID = 2;
    private static final int ACTOR_TASK_ID = 7;
    private static final int OTHER_WINDOW_ID = 3;

    private static final String HISTOGRAM_BRING_TAB_TO_FRONT_RESULT =
            "Android.Intent.BringTabToFront.Result";
    private static final String HISTOGRAM_LAUNCH_IN_INSTANCE_EARLY_FAILURE =
            "Android.Intent.LaunchInInstance.EarlyFailureReason";
    private static final String HISTOGRAM_LAUNCH_IN_INSTANCE_APP_TASK_RESULT =
            "Android.Intent.LaunchInInstance.AppTaskStartActivity.Result";

    // We use a real subclass so we can attach it to ApplicationStatus
    public static class MockChromeTabbedActivity extends ChromeTabbedActivity {
        public TabModelSelector mTabModelSelector;
        public boolean mAreTabModelsInitialized = true;
        public boolean mIsActivityFinishingOrDestroyed;
        public boolean mOnNewIntentCalled;
        public ActivityManager mActivityManager;

        public void setActivityManager(ActivityManager activityManager) {
            mActivityManager = activityManager;
        }

        @Override
        public TabModelSelector getTabModelSelector() {
            return mTabModelSelector;
        }

        @Override
        public boolean areTabModelsInitialized() {
            return mAreTabModelsInitialized;
        }

        @Override
        public boolean isActivityFinishingOrDestroyed() {
            return mIsActivityFinishingOrDestroyed;
        }

        @Override
        @SuppressWarnings("MissingSuperCall")
        public void onNewIntent(Intent newIntent, Intent oldIntent) {
            mOnNewIntentCalled = true;
        }

        @Override
        public Object getSystemService(String name) {
            if (Context.ACTIVITY_SERVICE.equals(name) && mActivityManager != null) {
                return mActivityManager;
            }
            return super.getSystemService(name);
        }

        @Override
        protected void onApplyThemeResource(Resources.Theme theme, int resid, boolean first) {
            super.onApplyThemeResource(theme, R.style.Theme_Chromium_Activity, first);
        }
    }

    private MockChromeTabbedActivity mTabbedActivity;

    @Mock private TabModelSelector mTabModelSelector;
    @Mock private Tab mTab;
    @Mock private ActivityManager mActivityManager;
    @Mock private TabWindowManager mTabWindowManager;
    @Mock private TabModel mTabModel;
    @Mock private Profile mProfile;
    @Mock private ActorKeyedService mActorKeyedService;
    @Mock private ActorTask mActorTask;
    @Mock private ActorForegroundServiceController mActorFgsController;

    public static class TestChromeLauncherActivity extends ChromeLauncherActivity {}

    @Before
    public void setUp() {
        // Create a real activity object (shadow)
        // Robolectric automatically registers created activities with ApplicationStatus
        mTabbedActivity = Robolectric.buildActivity(MockChromeTabbedActivity.class).create().get();
        mTabbedActivity.setActivityManager(mActivityManager);
        // State must be initialized before we can receive new intents, but we can't run
        // initializeState without mocking the world.
        mTabbedActivity.setInitializedForTesting(true);

        // Inject mocks into our shadow activity
        mTabbedActivity.mTabModelSelector = mTabModelSelector;

        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);
        MultiWindowUtils.setActivityByWindowIdForTesting(TEST_WINDOW_ID, mTabbedActivity);
        MultiWindowTestUtils.enableMultiInstance();
    }

    @After
    public void tearDown() {
        if (mTabbedActivity != null) {
            mTabbedActivity.finish();
        }
        MultiWindowTestUtils.resetInstanceInfo();
        TabWindowManagerSingleton.resetTabModelSelectorFactoryForTesting();
    }

    @Test
    @EnableFeatures({ChromeFeatureList.MOVE_TO_FRONT_IN_LAUNCH_INTENT_DISPATCHER})
    public void testBringTabToFront_FailsWhenWindowInfoNotFound() {
        Intent intent =
                IntentHandler.createTrustedBringTabToFrontIntent(
                        TEST_TAB_ID, IntentHandler.BringToFrontSource.NOTIFICATION);

        when(mTabWindowManager.getTabWindowInfoById(TEST_TAB_ID)).thenReturn(null);

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                HISTOGRAM_BRING_TAB_TO_FRONT_RESULT,
                                ChromeLauncherActivity.BringTabToFrontResult
                                        .FAILED_WINDOW_INFO_NOT_FOUND)
                        .build();

        ActivityController<TestChromeLauncherActivity> launcherActivityController =
                Robolectric.buildActivity(TestChromeLauncherActivity.class, intent);
        ChromeLauncherActivity launcherActivity = launcherActivityController.create().get();

        Assert.assertTrue(launcherActivity.isFinishing());
        histogramWatcher.assertExpected();
    }

    @Test
    @EnableFeatures({ChromeFeatureList.MOVE_TO_FRONT_IN_LAUNCH_INTENT_DISPATCHER})
    public void testBringTabToFront_FailsWhenActivityNotFound() {
        Intent intent =
                IntentHandler.createTrustedBringTabToFrontIntent(
                        TEST_TAB_ID, IntentHandler.BringToFrontSource.NOTIFICATION);

        TabWindowInfo tabWindowInfo =
                new TabWindowInfo(TEST_WINDOW_ID, mTabModelSelector, mTabModel, mTab);
        when(mTabWindowManager.getTabWindowInfoById(TEST_TAB_ID)).thenReturn(tabWindowInfo);
        when(mTabWindowManager.getIdForWindow(any())).thenReturn(TEST_WINDOW_ID);

        // Remove the activity from MultiWindowUtils so it fails to find it.
        MultiWindowUtils.setActivityByWindowIdForTesting(TEST_WINDOW_ID, null);

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                HISTOGRAM_LAUNCH_IN_INSTANCE_EARLY_FAILURE,
                                MultiWindowUtils.LaunchInInstanceEarlyFailureReason
                                        .ACTIVITY_NOT_FOUND_OR_WRONG_TYPE)
                        .expectIntRecord(
                                HISTOGRAM_BRING_TAB_TO_FRONT_RESULT,
                                ChromeLauncherActivity.BringTabToFrontResult
                                        .FAILED_LAUNCH_IN_INSTANCE)
                        .build();

        ActivityController<TestChromeLauncherActivity> launcherActivityController =
                Robolectric.buildActivity(TestChromeLauncherActivity.class, intent);
        ChromeLauncherActivity launcherActivity = launcherActivityController.create().get();

        Assert.assertTrue(launcherActivity.isFinishing());
        histogramWatcher.assertExpected();
    }

    @Test
    @EnableFeatures({ChromeFeatureList.MOVE_TO_FRONT_IN_LAUNCH_INTENT_DISPATCHER})
    public void testBringTabToFront_Fallback_CallsMoveTaskToFront() {
        Intent intent =
                IntentHandler.createTrustedBringTabToFrontIntent(
                        TEST_TAB_ID, IntentHandler.BringToFrontSource.NOTIFICATION);

        TabWindowInfo tabWindowInfo =
                new TabWindowInfo(TEST_WINDOW_ID, mTabModelSelector, mTabModel, mTab);
        when(mTabWindowManager.getTabWindowInfoById(TEST_TAB_ID)).thenReturn(tabWindowInfo);
        when(mTabWindowManager.getIdForWindow(any())).thenReturn(TEST_WINDOW_ID);

        // Ensure AppTask fallback is triggered by returning no matching tasks.
        when(mActivityManager.getAppTasks()).thenReturn(Collections.emptyList());

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                HISTOGRAM_BRING_TAB_TO_FRONT_RESULT,
                                ChromeLauncherActivity.BringTabToFrontResult.SUCCESS)
                        .build();

        ActivityController<TestChromeLauncherActivity> launcherActivityController =
                Robolectric.buildActivity(TestChromeLauncherActivity.class, intent);
        ChromeLauncherActivity launcherActivity = launcherActivityController.create().get();

        // Verify onNewIntent was called on the target activity
        Assert.assertTrue(mTabbedActivity.mOnNewIntentCalled);

        // Verify moveTaskToFront was called on the correct task ID
        verify(mActivityManager).moveTaskToFront(mTabbedActivity.getTaskId(), 0);

        // Verify we finished the dispatcher activity
        Assert.assertTrue(launcherActivity.isFinishing());

        histogramWatcher.assertExpected();
    }

    @Test
    @EnableFeatures({ChromeFeatureList.IGNORE_NEW_INTENTS_DURING_STARTUP})
    public void testBringTabToFront_IntentDroppedBeforeStateInitialized() {
        mTabbedActivity.setInitializedForTesting(false);
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("about:blank"));
        mTabbedActivity.onNewIntent(intent);

        // Verify onNewIntent was called on the target activity
        Assert.assertFalse(mTabbedActivity.mOnNewIntentCalled);

        intent.setPackage(ApkInfo.getHostPackageName());
        IntentUtils.addTrustedIntentExtras(intent);
        mTabbedActivity.onNewIntent(intent);
        Assert.assertTrue(mTabbedActivity.mOnNewIntentCalled);
    }

    @Test
    @EnableFeatures({ChromeFeatureList.MOVE_TO_FRONT_IN_LAUNCH_INTENT_DISPATCHER})
    public void testBringTabToFront_CallsAppTaskStartActivity() {
        Intent intent =
                IntentHandler.createTrustedBringTabToFrontIntent(
                        TEST_TAB_ID, IntentHandler.BringToFrontSource.NOTIFICATION);

        TabWindowInfo tabWindowInfo =
                new TabWindowInfo(TEST_WINDOW_ID, mTabModelSelector, mTabModel, mTab);
        when(mTabWindowManager.getTabWindowInfoById(TEST_TAB_ID)).thenReturn(tabWindowInfo);
        when(mTabWindowManager.getIdForWindow(any())).thenReturn(TEST_WINDOW_ID);

        // Mock an AppTask for the target activity.
        AppTask mockTask = mock(AppTask.class);
        ActivityManager.RecentTaskInfo taskInfo = new ActivityManager.RecentTaskInfo();
        taskInfo.taskId = mTabbedActivity.getTaskId();
        when(mockTask.getTaskInfo()).thenReturn(taskInfo);
        when(mActivityManager.getAppTasks()).thenReturn(List.of(mockTask));

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(HISTOGRAM_LAUNCH_IN_INSTANCE_APP_TASK_RESULT, true)
                        .expectIntRecord(
                                HISTOGRAM_BRING_TAB_TO_FRONT_RESULT,
                                ChromeLauncherActivity.BringTabToFrontResult.SUCCESS)
                        .build();

        ActivityController<TestChromeLauncherActivity> launcherActivityController =
                Robolectric.buildActivity(TestChromeLauncherActivity.class, intent);
        ChromeLauncherActivity launcherActivity = launcherActivityController.create().get();

        // Verify startActivity was called on the AppTask
        ArgumentCaptor<Intent> intentCaptor = ArgumentCaptor.forClass(Intent.class);
        verify(mockTask).startActivity(any(), intentCaptor.capture(), any());
        Assert.assertEquals(0, intentCaptor.getValue().getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK);

        // Verify fallback was NOT called
        Assert.assertFalse(mTabbedActivity.mOnNewIntentCalled);
        verify(mActivityManager, never()).moveTaskToFront(anyInt(), anyInt());

        // Verify we finished the dispatcher activity
        Assert.assertTrue(launcherActivity.isFinishing());

        histogramWatcher.assertExpected();
    }

    @Test
    @EnableFeatures({ChromeFeatureList.MOVE_TO_FRONT_IN_LAUNCH_INTENT_DISPATCHER})
    public void testBringTabToFront_AppTaskException_CallsMoveTaskToFront() {
        Intent intent =
                IntentHandler.createTrustedBringTabToFrontIntent(
                        TEST_TAB_ID, IntentHandler.BringToFrontSource.NOTIFICATION);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);

        TabWindowInfo tabWindowInfo =
                new TabWindowInfo(TEST_WINDOW_ID, mTabModelSelector, mTabModel, mTab);
        when(mTabWindowManager.getTabWindowInfoById(TEST_TAB_ID)).thenReturn(tabWindowInfo);
        when(mTabWindowManager.getIdForWindow(any())).thenReturn(TEST_WINDOW_ID);

        // Mock an AppTask that throws an exception.
        AppTask mockTask = mock(AppTask.class);
        ActivityManager.RecentTaskInfo taskInfo = new ActivityManager.RecentTaskInfo();
        taskInfo.taskId = mTabbedActivity.getTaskId();
        when(mockTask.getTaskInfo()).thenReturn(taskInfo);
        when(mActivityManager.getAppTasks()).thenReturn(List.of(mockTask));
        doThrow(new RuntimeException("API failure"))
                .when(mockTask)
                .startActivity(any(), any(), any());

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(HISTOGRAM_LAUNCH_IN_INSTANCE_APP_TASK_RESULT, false)
                        .expectIntRecord(
                                HISTOGRAM_BRING_TAB_TO_FRONT_RESULT,
                                ChromeLauncherActivity.BringTabToFrontResult.SUCCESS)
                        .build();

        ActivityController<TestChromeLauncherActivity> launcherActivityController =
                Robolectric.buildActivity(TestChromeLauncherActivity.class, intent);
        ChromeLauncherActivity launcherActivity = launcherActivityController.create().get();

        // Verify fallback was called
        Assert.assertTrue(mTabbedActivity.mOnNewIntentCalled);
        verify(mActivityManager).moveTaskToFront(mTabbedActivity.getTaskId(), 0);

        // Verify the original intent was NOT mutated (still has the flag we added)
        Assert.assertEquals(
                Intent.FLAG_ACTIVITY_NEW_TASK, intent.getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK);

        // Verify we finished the dispatcher activity
        Assert.assertTrue(launcherActivity.isFinishing());

        histogramWatcher.assertExpected();
    }

    @Test
    @EnableFeatures({ChromeFeatureList.MOVE_TO_FRONT_IN_LAUNCH_INTENT_DISPATCHER})
    public void testActorNotificationIntent_ProfileNotInitialized_LeavesTabUnresolved() {
        Assert.assertFalse(ProfileManager.isInitialized());
        Intent intent = createActorNotificationIntent();
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(HISTOGRAM_BRING_TAB_TO_FRONT_RESULT)
                        .build();

        ChromeLauncherActivity launcherActivity =
                Robolectric.buildActivity(TestChromeLauncherActivity.class, intent).create().get();

        Assert.assertEquals(
                Tab.INVALID_TAB_ID,
                launcherActivity
                        .getIntent()
                        .getIntExtra(IntentHandler.BRING_TAB_TO_FRONT_EXTRA, Tab.INVALID_TAB_ID));
        verify(mTabWindowManager, never()).getTabWindowInfoById(anyInt());
        histogramWatcher.assertExpected();
    }

    @Test
    @EnableFeatures({ChromeFeatureList.MOVE_TO_FRONT_IN_LAUNCH_INTENT_DISPATCHER})
    public void testActorNotificationIntent_ProfileInitialized_StampsAndRoutesToTaskTab() {
        Intent intent = createActorNotificationIntent();
        stubTaskTabInWindow(TEST_WINDOW_ID);
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        HISTOGRAM_BRING_TAB_TO_FRONT_RESULT,
                        ChromeLauncherActivity.BringTabToFrontResult.SUCCESS);

        ChromeLauncherActivity launcherActivity =
                Robolectric.buildActivity(TestChromeLauncherActivity.class, intent).create().get();

        Assert.assertEquals(
                TEST_TAB_ID,
                launcherActivity
                        .getIntent()
                        .getIntExtra(IntentHandler.BRING_TAB_TO_FRONT_EXTRA, Tab.INVALID_TAB_ID));
        Assert.assertTrue(mTabbedActivity.mOnNewIntentCalled);
        histogramWatcher.assertExpected();
    }

    @Test
    @EnableFeatures({ChromeFeatureList.MOVE_TO_FRONT_IN_LAUNCH_INTENT_DISPATCHER})
    public void testActorNotificationIntent_TwoWindows_RoutesOnlyToTabWindow() {
        MockChromeTabbedActivity decoyWindowActivity =
                Robolectric.buildActivity(MockChromeTabbedActivity.class).create().get();
        try {
            MultiWindowUtils.setActivityByWindowIdForTesting(OTHER_WINDOW_ID, decoyWindowActivity);
            stubTaskTabInWindow(TEST_WINDOW_ID);
            var histogramWatcher =
                    HistogramWatcher.newSingleRecordWatcher(
                            HISTOGRAM_BRING_TAB_TO_FRONT_RESULT,
                            ChromeLauncherActivity.BringTabToFrontResult.SUCCESS);

            Robolectric.buildActivity(
                            TestChromeLauncherActivity.class, createActorNotificationIntent())
                    .create();

            Assert.assertTrue(mTabbedActivity.mOnNewIntentCalled);
            Assert.assertFalse(decoyWindowActivity.mOnNewIntentCalled);
            histogramWatcher.assertExpected();
        } finally {
            decoyWindowActivity.finish();
        }
    }

    @Test
    @EnableFeatures({ChromeFeatureList.MOVE_TO_FRONT_IN_LAUNCH_INTENT_DISPATCHER})
    public void testActorNotificationIntent_DetachedBackgroundTab_RoutesToRecordedWindow() {
        MockChromeTabbedActivity decoyWindowActivity =
                Robolectric.buildActivity(MockChromeTabbedActivity.class).create().get();
        try {
            MultiWindowUtils.setActivityByWindowIdForTesting(OTHER_WINDOW_ID, decoyWindowActivity);
            MultiWindowTestUtils.createInstance(
                    TEST_WINDOW_ID, "https://www.example.com", /* tabCount= */ 1, /* taskId= */ 57);
            MultiWindowTestUtils.createInstance(
                    OTHER_WINDOW_ID, "https://www.iana.org", /* tabCount= */ 1, /* taskId= */ 58);

            stubDetachedTaskInWindow(TEST_WINDOW_ID);
            when(mActivityManager.getAppTasks()).thenReturn(Collections.emptyList());

            var histogramWatcher =
                    HistogramWatcher.newSingleRecordWatcher(
                            HISTOGRAM_BRING_TAB_TO_FRONT_RESULT,
                            ChromeLauncherActivity.BringTabToFrontResult.SUCCESS);

            ChromeLauncherActivity launcherActivity =
                    Robolectric.buildActivity(
                                    TestChromeLauncherActivity.class,
                                    createActorNotificationIntent())
                            .create()
                            .get();

            Assert.assertTrue(mTabbedActivity.mOnNewIntentCalled);
            Assert.assertFalse(decoyWindowActivity.mOnNewIntentCalled);
            Assert.assertFalse(
                    launcherActivity.getIntent().hasExtra(BrowserIntentUtils.EXTRA_WINDOW_ID));
            histogramWatcher.assertExpected();
        } finally {
            decoyWindowActivity.finish();
        }
    }

    @Test
    @EnableFeatures({ChromeFeatureList.MOVE_TO_FRONT_IN_LAUNCH_INTENT_DISPATCHER})
    public void testActorNotificationIntent_ClosedWindow_FallsBackWithoutWindowId() {
        MultiWindowTestUtils.createInstance(
                TEST_WINDOW_ID, "https://www.example.com", /* tabCount= */ 1, /* taskId= */ -1);
        stubActorTask(TEST_TAB_ID, TEST_WINDOW_ID);
        TabWindowInfo tabWindowInfo =
                new TabWindowInfo(TEST_WINDOW_ID, mTabModelSelector, mTabModel, mTab);
        when(mTabWindowManager.getTabWindowInfoById(TEST_TAB_ID)).thenReturn(tabWindowInfo);
        MultiWindowUtils.setActivityByWindowIdForTesting(TEST_WINDOW_ID, null);

        Intent intent = createActorNotificationIntent();
        intent.putExtra(BrowserIntentUtils.EXTRA_WINDOW_ID, TEST_WINDOW_ID);

        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        HISTOGRAM_BRING_TAB_TO_FRONT_RESULT,
                        ChromeLauncherActivity.BringTabToFrontResult.FAILED_WINDOW_INFO_NOT_FOUND);

        ChromeLauncherActivity launcherActivity =
                Robolectric.buildActivity(TestChromeLauncherActivity.class, intent).create().get();

        Assert.assertFalse(mTabbedActivity.mOnNewIntentCalled);
        Intent dispatchedIntent = Shadows.shadowOf(launcherActivity).getNextStartedActivity();
        Assert.assertNotNull(dispatchedIntent);
        Assert.assertFalse(dispatchedIntent.hasExtra(BrowserIntentUtils.EXTRA_WINDOW_ID));
        histogramWatcher.assertExpected();
    }

    @Test
    @EnableFeatures({ChromeFeatureList.MOVE_TO_FRONT_IN_LAUNCH_INTENT_DISPATCHER})
    public void
            testActorNotificationIntent_DetachedBackgroundTab_LaunchFails_StampsWindowIdFallback() {
        MultiWindowUtils.setActivityByWindowIdForTesting(TEST_WINDOW_ID, null);
        MultiWindowTestUtils.createInstance(
                TEST_WINDOW_ID, "https://www.example.com", /* tabCount= */ 1, /* taskId= */ 57);
        AppTask persistedAppTask = mock(AppTask.class);
        AndroidTaskUtils.setAppTaskForTesting(persistedAppTask);

        stubDetachedTaskInWindow(TEST_WINDOW_ID);

        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        HISTOGRAM_BRING_TAB_TO_FRONT_RESULT,
                        ChromeLauncherActivity.BringTabToFrontResult.FAILED_LAUNCH_IN_INSTANCE);

        ChromeLauncherActivity launcherActivity =
                Robolectric.buildActivity(
                                TestChromeLauncherActivity.class, createActorNotificationIntent())
                        .create()
                        .get();

        Assert.assertFalse(mTabbedActivity.mOnNewIntentCalled);
        verify(persistedAppTask).finishAndRemoveTask();
        Intent launchedIntent = Shadows.shadowOf(launcherActivity).getNextStartedActivity();
        Assert.assertNotNull(launchedIntent);
        Assert.assertEquals(
                TEST_WINDOW_ID,
                launchedIntent.getIntExtra(
                        BrowserIntentUtils.EXTRA_WINDOW_ID, TabWindowManager.INVALID_WINDOW_ID));
        Assert.assertNotEquals(0, launchedIntent.getFlags() & Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
        histogramWatcher.assertExpected();
    }

    @Test
    @EnableFeatures({ChromeFeatureList.MOVE_TO_FRONT_IN_LAUNCH_INTENT_DISPATCHER})
    public void testActorNotificationIntent_DetachedBackgroundTab_InactiveWindow_DoesNotReuse() {
        MultiWindowTestUtils.createInstance(
                TEST_WINDOW_ID, "https://www.example.com", /* tabCount= */ 1, /* taskId= */ -1);
        AppTask staleAppTask = mock(AppTask.class);
        AndroidTaskUtils.setAppTaskForTesting(staleAppTask);

        stubDetachedTaskInWindow(TEST_WINDOW_ID);

        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        HISTOGRAM_BRING_TAB_TO_FRONT_RESULT,
                        ChromeLauncherActivity.BringTabToFrontResult.FAILED_WINDOW_INFO_NOT_FOUND);

        ChromeLauncherActivity launcherActivity =
                Robolectric.buildActivity(
                                TestChromeLauncherActivity.class, createActorNotificationIntent())
                        .create()
                        .get();

        Assert.assertFalse(mTabbedActivity.mOnNewIntentCalled);
        verify(staleAppTask, never()).finishAndRemoveTask();
        Intent launchedIntent = Shadows.shadowOf(launcherActivity).getNextStartedActivity();
        Assert.assertNotNull(launchedIntent);
        Assert.assertFalse(launchedIntent.hasExtra(BrowserIntentUtils.EXTRA_WINDOW_ID));
        histogramWatcher.assertExpected();
    }

    @Test
    @EnableFeatures({ChromeFeatureList.MOVE_TO_FRONT_IN_LAUNCH_INTENT_DISPATCHER})
    public void
            testActorNotificationIntent_DetachedBackgroundTab_ConversationIdOverridesStaleTaskId() {
        MockChromeTabbedActivity decoyWindowActivity =
                Robolectric.buildActivity(MockChromeTabbedActivity.class).create().get();
        try {
            MultiWindowUtils.setActivityByWindowIdForTesting(OTHER_WINDOW_ID, decoyWindowActivity);
            MultiWindowTestUtils.createInstance(
                    TEST_WINDOW_ID, "https://www.example.com", /* tabCount= */ 1, /* taskId= */ 57);
            MultiWindowTestUtils.createInstance(
                    OTHER_WINDOW_ID, "https://www.iana.org", /* tabCount= */ 1, /* taskId= */ 58);

            int activeTaskId = 99;
            int activeTabId = 200;
            ActorTask activeTask = mock(ActorTask.class);
            when(activeTask.getId()).thenReturn(activeTaskId);
            when(activeTask.getTargetTabId()).thenReturn(activeTabId);

            setUpActorServices();
            when(mActorKeyedService.getTaskByConversationId("conv_active")).thenReturn(activeTask);
            when(mTabWindowManager.getTabWindowInfoById(activeTabId)).thenReturn(null);
            when(mActorFgsController.getWindowIdForTask(activeTaskId)).thenReturn(TEST_WINDOW_ID);
            lenient()
                    .when(mActorFgsController.getWindowIdForTask(ACTOR_TASK_ID))
                    .thenReturn(OTHER_WINDOW_ID);
            when(mActivityManager.getAppTasks()).thenReturn(Collections.emptyList());

            Intent intent = createActorNotificationIntent();
            intent.putExtra(GlicIntentConstants.EXTRA_CONVERSATION_ID, "conv_active");

            var histogramWatcher =
                    HistogramWatcher.newSingleRecordWatcher(
                            HISTOGRAM_BRING_TAB_TO_FRONT_RESULT,
                            ChromeLauncherActivity.BringTabToFrontResult.SUCCESS);

            ChromeLauncherActivity launcherActivity =
                    Robolectric.buildActivity(TestChromeLauncherActivity.class, intent)
                            .create()
                            .get();

            Assert.assertEquals(
                    activeTabId,
                    launcherActivity
                            .getIntent()
                            .getIntExtra(
                                    IntentHandler.BRING_TAB_TO_FRONT_EXTRA, Tab.INVALID_TAB_ID));
            Assert.assertTrue(mTabbedActivity.mOnNewIntentCalled);
            Assert.assertFalse(decoyWindowActivity.mOnNewIntentCalled);
            verify(mActorFgsController, never()).getWindowIdForTask(ACTOR_TASK_ID);
            histogramWatcher.assertExpected();
        } finally {
            decoyWindowActivity.finish();
        }
    }

    @Test
    @EnableFeatures({ChromeFeatureList.MOVE_TO_FRONT_IN_LAUNCH_INTENT_DISPATCHER})
    public void
            testActorNotificationIntent_DetachedBackgroundTab_FinishedTaskFallsBackToTaskIdExtra() {
        MultiWindowTestUtils.createInstance(
                TEST_WINDOW_ID, "https://www.example.com", /* tabCount= */ 1, /* taskId= */ 57);

        setUpActorServices();
        when(mActorKeyedService.getTask(ACTOR_TASK_ID)).thenReturn(null);
        when(mTabWindowManager.getTabWindowInfoById(TEST_TAB_ID)).thenReturn(null);
        when(mActorFgsController.getWindowIdForTask(ACTOR_TASK_ID)).thenReturn(TEST_WINDOW_ID);
        when(mActivityManager.getAppTasks()).thenReturn(Collections.emptyList());

        Intent intent = createActorNotificationIntent();
        IntentHandler.setBringTabToFrontId(intent, TEST_TAB_ID);

        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        HISTOGRAM_BRING_TAB_TO_FRONT_RESULT,
                        ChromeLauncherActivity.BringTabToFrontResult.SUCCESS);

        Robolectric.buildActivity(TestChromeLauncherActivity.class, intent).create();

        Assert.assertTrue(mTabbedActivity.mOnNewIntentCalled);
        histogramWatcher.assertExpected();
    }

    @Test
    @EnableFeatures({ChromeFeatureList.MOVE_TO_FRONT_IN_LAUNCH_INTENT_DISPATCHER})
    public void testActorNotificationIntent_MultiInstanceDisabled_ChecksRunningActivity() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(false);
        stubDetachedTaskInWindow(TEST_WINDOW_ID);
        when(mActivityManager.getAppTasks()).thenReturn(Collections.emptyList());

        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        HISTOGRAM_BRING_TAB_TO_FRONT_RESULT,
                        ChromeLauncherActivity.BringTabToFrontResult.SUCCESS);

        Robolectric.buildActivity(TestChromeLauncherActivity.class, createActorNotificationIntent())
                .create();

        Assert.assertTrue(mTabbedActivity.mOnNewIntentCalled);
        histogramWatcher.assertExpected();
    }

    @Test
    @EnableFeatures({ChromeFeatureList.MOVE_TO_FRONT_IN_LAUNCH_INTENT_DISPATCHER})
    public void testActorNotificationIntent_InvalidTabIdAndNoWindow_DoesNotRecordHistogram() {
        setUpActorServices();
        when(mActorKeyedService.getTask(ACTOR_TASK_ID)).thenReturn(null);
        when(mActorFgsController.getWindowIdForTask(ACTOR_TASK_ID))
                .thenReturn(TabWindowManager.INVALID_WINDOW_ID);

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(HISTOGRAM_BRING_TAB_TO_FRONT_RESULT)
                        .build();

        ChromeLauncherActivity launcherActivity =
                Robolectric.buildActivity(
                                TestChromeLauncherActivity.class, createActorNotificationIntent())
                        .create()
                        .get();

        Assert.assertFalse(mTabbedActivity.mOnNewIntentCalled);
        Assert.assertNotNull(Shadows.shadowOf(launcherActivity).getNextStartedActivity());
        histogramWatcher.assertExpected();
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.MOVE_TO_FRONT_IN_LAUNCH_INTENT_DISPATCHER,
        ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW
    })
    public void
            testActorNotificationIntent_IncognitoAsWindow_MruIncognito_PicksMostRecentRegularWindow() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        int olderRegularWindowId = OTHER_WINDOW_ID;
        int newerRegularWindowId = OTHER_WINDOW_ID + 1;
        MultiWindowTestUtils.createInstances(
                /* numActive= */ 1,
                /* numInactive= */ 0,
                SupportedProfileType.REGULAR,
                olderRegularWindowId);
        mFakeTimeTestRule.advanceMillis(1);
        MultiWindowTestUtils.createInstances(
                /* numActive= */ 1,
                /* numInactive= */ 0,
                SupportedProfileType.REGULAR,
                newerRegularWindowId);
        mFakeTimeTestRule.advanceMillis(1);
        MultiWindowTestUtils.createInstances(
                /* numActive= */ 1,
                /* numInactive= */ 0,
                SupportedProfileType.OFF_THE_RECORD,
                TEST_WINDOW_ID);

        MockChromeTabbedActivity olderRegularActivity =
                Robolectric.buildActivity(MockChromeTabbedActivity.class).create().get();
        MockChromeTabbedActivity newerRegularActivity =
                Robolectric.buildActivity(MockChromeTabbedActivity.class).create().get();
        try {
            MultiWindowUtils.setActivityByWindowIdForTesting(
                    olderRegularWindowId, olderRegularActivity);
            MultiWindowUtils.setActivityByWindowIdForTesting(
                    newerRegularWindowId, newerRegularActivity);
            stubDetachedTaskInWindow(TEST_WINDOW_ID);
            when(mActivityManager.getAppTasks()).thenReturn(Collections.emptyList());

            var histogramWatcher =
                    HistogramWatcher.newSingleRecordWatcher(
                            HISTOGRAM_BRING_TAB_TO_FRONT_RESULT,
                            ChromeLauncherActivity.BringTabToFrontResult.SUCCESS);

            Robolectric.buildActivity(
                            TestChromeLauncherActivity.class, createActorNotificationIntent())
                    .create();

            Assert.assertTrue(newerRegularActivity.mOnNewIntentCalled);
            Assert.assertFalse(olderRegularActivity.mOnNewIntentCalled);
            Assert.assertFalse(mTabbedActivity.mOnNewIntentCalled);
            histogramWatcher.assertExpected();
        } finally {
            olderRegularActivity.finish();
            newerRegularActivity.finish();
        }
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.MOVE_TO_FRONT_IN_LAUNCH_INTENT_DISPATCHER,
        ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW
    })
    public void
            testActorNotificationIntent_IncognitoAsWindow_NoActiveWindows_DoesNotSetPreferNew() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        MultiWindowTestUtils.createInstances(
                /* numActive= */ 0,
                /* numInactive= */ 1,
                SupportedProfileType.REGULAR,
                OTHER_WINDOW_ID);
        stubDetachedTaskInWindow(TabWindowManager.INVALID_WINDOW_ID);

        ChromeLauncherActivity launcherActivity =
                Robolectric.buildActivity(
                                TestChromeLauncherActivity.class, createActorNotificationIntent())
                        .create()
                        .get();

        Intent launchedIntent = Shadows.shadowOf(launcherActivity).getNextStartedActivity();
        Assert.assertNotNull(launchedIntent);
        Assert.assertFalse(
                launchedIntent.getBooleanExtra(BrowserIntentUtils.EXTRA_PREFER_NEW, false));
        Assert.assertEquals(0, launchedIntent.getFlags() & Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.MOVE_TO_FRONT_IN_LAUNCH_INTENT_DISPATCHER,
        ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW
    })
    public void
            testActorNotificationIntent_IncognitoAsWindow_OnlyActiveIncognitoWindow_SetsPreferNew() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        MultiWindowTestUtils.createInstances(
                /* numActive= */ 1,
                /* numInactive= */ 0,
                SupportedProfileType.OFF_THE_RECORD,
                TEST_WINDOW_ID);
        stubDetachedTaskInWindow(TEST_WINDOW_ID);

        ChromeLauncherActivity launcherActivity =
                Robolectric.buildActivity(
                                TestChromeLauncherActivity.class, createActorNotificationIntent())
                        .create()
                        .get();

        Intent launchedIntent = Shadows.shadowOf(launcherActivity).getNextStartedActivity();
        Assert.assertNotNull(launchedIntent);
        Assert.assertTrue(
                launchedIntent.getBooleanExtra(BrowserIntentUtils.EXTRA_PREFER_NEW, false));
        Assert.assertNotEquals(0, launchedIntent.getFlags() & Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
    }

    @Test
    @EnableFeatures({ChromeFeatureList.MOVE_TO_FRONT_IN_LAUNCH_INTENT_DISPATCHER})
    public void testActorNotificationIntent_InvalidTabId_BackgroundWindow_DoesNotRecordHistogram() {
        MultiWindowTestUtils.createInstance(
                TEST_WINDOW_ID, "https://www.example.com", /* tabCount= */ 1, /* taskId= */ 57);
        stubActorTask(Tab.INVALID_TAB_ID, TEST_WINDOW_ID);
        when(mActivityManager.getAppTasks()).thenReturn(Collections.emptyList());

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(HISTOGRAM_BRING_TAB_TO_FRONT_RESULT)
                        .build();

        Robolectric.buildActivity(TestChromeLauncherActivity.class, createActorNotificationIntent())
                .create();

        Assert.assertTrue(mTabbedActivity.mOnNewIntentCalled);
        histogramWatcher.assertExpected();
    }

    @Test
    public void testWebApkIntent_IgnoresBrowsableCategory() {
        FirstRunStatus.setFirstRunFlowComplete(true);
        try {
            Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://www.example.com/"));
            intent.addCategory(Intent.CATEGORY_BROWSABLE);
            intent.putExtra(WebApkConstants.EXTRA_WEBAPK_PACKAGE_NAME, "org.chromium.webapk.test");
            intent.putExtra(WebApkConstants.EXTRA_URL, "https://www.example.com/");

            ChromeLauncherActivity launcherActivity =
                    Robolectric.buildActivity(TestChromeLauncherActivity.class, intent)
                            .create()
                            .get();

            Intent launchedIntent = Shadows.shadowOf(launcherActivity).getNextStartedActivity();
            Assert.assertNotNull(launchedIntent);
            Assert.assertEquals(Intent.ACTION_VIEW, launchedIntent.getAction());
        } finally {
            FirstRunStatus.setFirstRunFlowComplete(false);
        }
    }

    @Test
    public void testWebApkIntent_ForwardsNonBrowsableIntent() {
        FirstRunStatus.setFirstRunFlowComplete(true);
        try {
            Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://www.example.com/"));
            intent.putExtra(WebApkConstants.EXTRA_WEBAPK_PACKAGE_NAME, "org.chromium.webapk.test");
            intent.putExtra(WebApkConstants.EXTRA_URL, "https://www.example.com/");

            ChromeLauncherActivity launcherActivity =
                    Robolectric.buildActivity(TestChromeLauncherActivity.class, intent)
                            .create()
                            .get();

            Intent launchedIntent = Shadows.shadowOf(launcherActivity).getNextStartedActivity();
            Assert.assertNotNull(launchedIntent);
            Assert.assertEquals(
                    WebappLauncherActivity.ACTION_START_WEBAPP, launchedIntent.getAction());
            Assert.assertEquals(
                    "org.chromium.webapk.test",
                    launchedIntent.getStringExtra(WebApkConstants.EXTRA_WEBAPK_PACKAGE_NAME));
        } finally {
            FirstRunStatus.setFirstRunFlowComplete(false);
        }
    }

    private void setUpActorServices() {
        ProfileManager.setLastUsedProfileForTesting(mProfile);
        ActorKeyedServiceFactory.setForTesting(mActorKeyedService);
        ActorForegroundServiceController.setInstanceForTesting(mActorFgsController);
    }

    private void stubActorTask(int targetTabId, int bgWindowId) {
        ProfileManager.setLastUsedProfileForTesting(mProfile);
        ActorKeyedServiceFactory.setForTesting(mActorKeyedService);
        when(mActorKeyedService.getTask(ACTOR_TASK_ID)).thenReturn(mActorTask);
        when(mActorTask.getId()).thenReturn(ACTOR_TASK_ID);
        when(mActorTask.getTargetTabId()).thenReturn(targetTabId);
        when(mActorFgsController.getWindowIdForTask(ACTOR_TASK_ID)).thenReturn(bgWindowId);
        ActorForegroundServiceController.setInstanceForTesting(mActorFgsController);
    }

    private void stubTaskTabInWindow(int windowId) {
        MultiWindowTestUtils.createInstance(
                windowId,
                "https://www.example.com",
                /* tabCount= */ 1,
                /* taskId= */ 100 + windowId);
        stubActorTask(TEST_TAB_ID, windowId);
        TabWindowInfo tabWindowInfo =
                new TabWindowInfo(windowId, mTabModelSelector, mTabModel, mTab);
        when(mTabWindowManager.getTabWindowInfoById(TEST_TAB_ID)).thenReturn(tabWindowInfo);
        when(mActivityManager.getAppTasks()).thenReturn(Collections.emptyList());
    }

    private void stubDetachedTaskInWindow(int windowId) {
        setUpActorServices();
        when(mActorKeyedService.getTask(ACTOR_TASK_ID)).thenReturn(mActorTask);
        when(mActorTask.getId()).thenReturn(ACTOR_TASK_ID);
        when(mActorTask.getTargetTabId()).thenReturn(TEST_TAB_ID);
        when(mTabWindowManager.getTabWindowInfoById(TEST_TAB_ID)).thenReturn(null);
        when(mActorFgsController.getWindowIdForTask(ACTOR_TASK_ID)).thenReturn(windowId);
    }

    private static Intent createActorNotificationIntent() {
        Intent intent =
                IntentHandler.createTrustedBringTabToFrontIntent(
                        Tab.INVALID_TAB_ID, IntentHandler.BringToFrontSource.NOTIFICATION);
        intent.putExtra(ActorNotificationFactory.EXTRA_SHOW_ACTOR_CONTROL, true);
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, ACTOR_TASK_ID);
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_STATE, ActorTaskState.FINISHED);
        return intent;
    }
}
