// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.app.Notification;
import android.app.PictureInPictureParams;
import android.content.Intent;
import android.content.ServiceConnection;

import androidx.core.app.ServiceCompat;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.shadows.ShadowApplication;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.FeatureOverrides;
import org.chromium.base.IntentUtils;
import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.UserDataHost;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.actor.foreground_service.ActorForegroundServiceController;
import org.chromium.chrome.browser.actor.notifications.ActorNotificationFactory;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicIntentConstants;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.notifications.NotificationConstants;
import org.chromium.chrome.browser.offscreen_rendering.OffscreenRenderingCaller;
import org.chromium.chrome.browser.offscreen_rendering.OffscreenRenderingManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.settings.SettingsActivity;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabBuilder;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorSupplier;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.components.browser_ui.notifications.NotificationProxyUtils;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/** Unit tests for {@link ActorForegroundServiceControllerImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ActorForegroundServiceControllerImplTest {
    private static final int CHROME_WINDOW_ID = 1;
    private static final int OTHER_WINDOW_ID = 2;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private ActorBackgroundActuationManager mMockBackgroundManager;
    @Mock private ActorKeyedService mMockActorService;
    @Mock private ActorForegroundServiceImpl mServiceImpl;
    @Mock private ActorForegroundServiceImpl.LocalBinder mBinder;
    @Mock private Notification mNotification;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TabModelSelector mOtherWindowTabModelSelector;
    @Mock private TabWindowManager mTabWindowManager;
    @Mock private Tab mTab;
    @Mock private Profile mProfile;

    private final SettableNonNullObservableSupplier<Boolean> mChromeWindowOcclusionSupplier =
            ObservableSuppliers.createNonNull(false);
    // UnownedUserDataHost holds attached values weakly, so the test keeps them alive.
    private final List<NonNullObservableSupplier<TabModelSelector>> mSelectorSuppliers =
            new ArrayList<>();

    private ActorForegroundServiceControllerImpl mController;
    // Not created: production only checks its type and Activity state, and reads the test
    // WindowAndroid that carries the window's TabModelSelector and occlusion state.
    private TestAsyncInitializationActivity mChromeActivity;
    private ShadowApplication mShadowApplication;

    @Before
    public void setUp() {
        mController = new ActorForegroundServiceControllerImpl();
        mChromeActivity =
                createTabbedWindow(
                        mTabModelSelector, CHROME_WINDOW_ID, mChromeWindowOcclusionSupplier);
        mShadowApplication = shadowOf(RuntimeEnvironment.getApplication());
        when(mBinder.getService()).thenReturn(mServiceImpl);
        ApplicationStatus.destroyForJUnitTests();
        ApplicationStatus.initialize(RuntimeEnvironment.getApplication());
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);
        ActorKeyedServiceFactory.setForTesting(mMockActorService);
    }

    @After
    public void tearDown() {
        DeviceInfo.resetIsDesktopForTesting();
        ActorKeyedServiceFactory.setForTesting(null);
        ApplicationStatus.destroyForJUnitTests();
    }

    @Test
    public void testStartAndBindService() throws Exception {
        CallbackHelper connectedCallback = new CallbackHelper();
        mController.startAndBindService(connectedCallback::notifyCalled);

        // Verify service was started
        Intent startedIntent = mShadowApplication.getNextStartedService();
        assertEquals(
                "Service class name should match.",
                ActorForegroundService.class.getName(),
                startedIntent.getComponent().getClassName());

        // Simulate service connection
        ServiceConnection connection = mController.getServiceConnectionForTesting();
        connection.onServiceConnected(null, mBinder);
        connectedCallback.waitForOnly();
        assertTrue(
                "Controller should be connected after onServiceConnected.",
                mController.isConnected());
    }

    @Test
    public void testOnServiceDisconnected() throws Exception {
        mController.startAndBindService(() -> {});
        ServiceConnection connection = mController.getServiceConnectionForTesting();
        connection.onServiceConnected(null, mBinder);
        assertTrue("Controller should be connected.", mController.isConnected());

        connection.onServiceDisconnected(null);
        assertFalse("Controller should be disconnected.", mController.isConnected());
    }

    @Test
    public void testProxyMethods() {
        mController.startAndBindService(() -> {});
        mController.getServiceConnectionForTesting().onServiceConnected(null, mBinder);

        mController.startOrUpdateForegroundService(/* newNotificationId= */ 1, mNotification);
        verify(mServiceImpl)
                .startOrUpdateForegroundService(/* newNotificationId= */ 1, mNotification);

        mController.stopActorForegroundService(/* flags= */ ServiceCompat.STOP_FOREGROUND_REMOVE);
        verify(mServiceImpl)
                .stopActorForegroundService(/* flags= */ ServiceCompat.STOP_FOREGROUND_REMOVE);
    }

    @Test
    public void testUnbindService() {
        mController.startAndBindService(() -> {});
        mController.getServiceConnectionForTesting().onServiceConnected(null, mBinder);
        assertTrue("Controller should be connected.", mController.isConnected());

        mController.unbindService();
        assertFalse("Controller should be disconnected after unbind.", mController.isConnected());
    }

    @Test
    public void testGetReturnsSingletonInstance() {
        ActorForegroundServiceController.setInstanceForTesting(null);
        ActorForegroundServiceController controller1 = ActorForegroundServiceController.get();
        ActorForegroundServiceController controller2 = ActorForegroundServiceController.get();
        assertSame("get() should return the cached singleton instance.", controller1, controller2);
    }

    @Test
    public void testTransitionActiveTasksToBackground_NotConnected_DoesNothing() {
        mController.setBackgroundManagerForTesting(mMockBackgroundManager);
        mController.transitionActiveTasksToBackground(mTabModelSelector);
        verify(mMockBackgroundManager, never()).transitionActiveTasksToBackground(any());
    }

    @Test
    public void testTransitionActiveTasksToBackground_Connected_DelegatesToManager() {
        mController.startAndBindService(() -> {});
        mController.getServiceConnectionForTesting().onServiceConnected(null, mBinder);
        mController.setBackgroundManagerForTesting(mMockBackgroundManager);

        mController.transitionActiveTasksToBackground(mTabModelSelector);
        verify(mMockBackgroundManager).transitionActiveTasksToBackground(mTabModelSelector);
    }

    @Test
    public void testOnMessageTriggerTaskStopped_DelegatesToBackgroundManager() {
        mController.setBackgroundManagerForTesting(mMockBackgroundManager);
        mController.onMessageTriggerTaskStopped("test_context_id");
        verify(mMockBackgroundManager).cleanupContext("test_context_id");
    }

    @Test
    public void testOnMessageTriggerTaskStopped_NullBackgroundManager_DoesNotCrash() {
        mController.setBackgroundManagerForTesting(null);
        mController.onMessageTriggerTaskStopped("test_context_id");
        verify(mMockBackgroundManager, never()).cleanupContext("test_context_id");
    }

    @Test
    public void testHasBackgroundSessionForTask_DelegatesToBackgroundManager() {
        mController.setBackgroundManagerForTesting(mMockBackgroundManager);
        when(mMockBackgroundManager.hasBackgroundSessionForTask(123)).thenReturn(true);

        assertTrue(mController.hasBackgroundSessionForTask(123));
        verify(mMockBackgroundManager).hasBackgroundSessionForTask(123);
    }

    @Test
    public void testHasBackgroundSessionForTask_NullBackgroundManager() {
        mController.setBackgroundManagerForTesting(null);

        assertFalse(mController.hasBackgroundSessionForTask(123));
    }

    @Test
    public void testGetWindowIdForTask_DelegatesToBackgroundManager() {
        mController.setBackgroundManagerForTesting(mMockBackgroundManager);
        when(mMockBackgroundManager.getWindowIdForTask(456)).thenReturn(3);

        assertEquals(3, mController.getWindowIdForTask(456));
    }

    @Test
    public void testGetWindowIdForTask_NullBackgroundManager() {
        mController.setBackgroundManagerForTesting(null);

        assertEquals(TabWindowManager.INVALID_WINDOW_ID, mController.getWindowIdForTask(456));
    }

    @Test
    public void testCreateTrustedBringTabToFrontIntent() {
        FeatureOverrides.overrideFlag(ChromeFeatureList.ACTOR_NOTIFICATION_INTENT_ROUTING, true);
        int tabId = 123;
        int taskId = 456;
        int taskState = ActorTaskState.ACTING;
        String glicConversationId = "conv_test_123";
        Intent intent =
                mController.createTrustedBringTabToFrontIntent(
                        taskId,
                        tabId,
                        glicConversationId,
                        taskState,
                        ActorForegroundServiceControllerImpl.ActorRoutingSource.NOTIFICATION);
        assertNotNull("Intent should not be null.", intent);
        assertEquals(
                "Intent extra should contain the correct tabId.",
                tabId,
                IntentHandler.getBringTabToFrontId(intent));
        assertEquals(
                "Intent extra should contain EXTRA_CONVERSATION_ID.",
                glicConversationId,
                intent.getStringExtra(GlicIntentConstants.EXTRA_CONVERSATION_ID));
        assertTrue(
                "Intent should have EXTRA_SHOW_ACTOR_CONTROL.",
                intent.getBooleanExtra(ActorNotificationFactory.EXTRA_SHOW_ACTOR_CONTROL, false));
        assertEquals(
                "Intent should have the correct taskId.",
                taskId,
                intent.getIntExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, -1));
        assertEquals(
                "Intent should have the correct task state.",
                taskState,
                intent.getIntExtra(NotificationConstants.EXTRA_ACTOR_TASK_STATE, -1));
        assertEquals(
                "Intent should have NOTIFICATION routing source.",
                ActorForegroundServiceControllerImpl.ActorRoutingSource.NOTIFICATION,
                intent.getIntExtra(
                        NotificationConstants.EXTRA_ACTOR_ROUTING_SOURCE,
                        ActorForegroundServiceControllerImpl.ActorRoutingSource.INVALID));
        assertEquals(
                "Notification intent should stamp BringToFrontSource.NOTIFICATION.",
                IntentHandler.BringToFrontSource.NOTIFICATION,
                intent.getIntExtra(
                        IntentHandler.BRING_TAB_TO_FRONT_SOURCE_EXTRA,
                        IntentHandler.BringToFrontSource.INVALID));
    }

    @Test
    public void testCreateTrustedBringTabToFrontIntent_ExternalTrigger() {
        int tabId = 123;
        int taskId = 456;
        int taskState = ActorTaskState.ACTING;
        Intent intent =
                mController.createTrustedBringTabToFrontIntent(
                        taskId,
                        tabId,
                        "conv_test_123",
                        taskState,
                        ActorForegroundServiceControllerImpl.ActorRoutingSource.EXTERNAL_TRIGGER);
        assertNotNull("Intent should not be null.", intent);
        assertEquals(
                ActorForegroundServiceControllerImpl.ActorRoutingSource.EXTERNAL_TRIGGER,
                intent.getIntExtra(
                        NotificationConstants.EXTRA_ACTOR_ROUTING_SOURCE,
                        ActorForegroundServiceControllerImpl.ActorRoutingSource.INVALID));
        assertFalse(
                "External trigger intent should not stamp BringToFrontSource.NOTIFICATION.",
                intent.hasExtra(IntentHandler.BRING_TAB_TO_FRONT_SOURCE_EXTRA));
    }

    @Test
    public void testCreateTrustedBringTabToFrontIntent_FlagDisabled() {
        FeatureOverrides.overrideFlag(ChromeFeatureList.ACTOR_NOTIFICATION_INTENT_ROUTING, false);
        int tabId = 123;
        int taskId = 456;
        int taskState = ActorTaskState.ACTING;
        String glicConversationId = "conv_test_123";
        Intent intent =
                mController.createTrustedBringTabToFrontIntent(
                        taskId,
                        tabId,
                        glicConversationId,
                        taskState,
                        ActorForegroundServiceControllerImpl.ActorRoutingSource.NOTIFICATION);
        assertNotNull("Intent should not be null.", intent);
        assertEquals(
                "Intent extra should contain the correct tabId.",
                tabId,
                IntentHandler.getBringTabToFrontId(intent));
        assertNull(
                "Intent extra should not contain EXTRA_CONVERSATION_ID when flag is disabled.",
                intent.getStringExtra(GlicIntentConstants.EXTRA_CONVERSATION_ID));
        assertTrue(
                "Intent should have EXTRA_SHOW_ACTOR_CONTROL.",
                intent.getBooleanExtra(ActorNotificationFactory.EXTRA_SHOW_ACTOR_CONTROL, false));
        assertEquals(
                "Intent should have the correct taskId.",
                taskId,
                intent.getIntExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, -1));
        assertEquals(
                "Intent should have the correct task state.",
                taskState,
                intent.getIntExtra(NotificationConstants.EXTRA_ACTOR_TASK_STATE, -1));
    }

    @Test
    public void testCreateTrustedBringTabToFrontIntent_FinishedTaskWithValidTabId() {
        int tabId = 123;
        int taskId = 456;
        int taskState = ActorTaskState.FINISHED;
        Intent intent =
                mController.createTrustedBringTabToFrontIntent(
                        taskId,
                        tabId,
                        /* glicConversationId= */ null,
                        taskState,
                        ActorForegroundServiceControllerImpl.ActorRoutingSource.NOTIFICATION);
        assertNotNull("Intent should not be null.", intent);
        assertEquals(
                "Intent extra should contain the preserved tabId after task completion.",
                tabId,
                IntentHandler.getBringTabToFrontId(intent));
        assertTrue(
                "Intent should have EXTRA_SHOW_ACTOR_CONTROL.",
                intent.getBooleanExtra(ActorNotificationFactory.EXTRA_SHOW_ACTOR_CONTROL, false));
        assertEquals(
                "Intent should have the correct taskId.",
                taskId,
                intent.getIntExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, -1));
        assertEquals(
                "Intent should have the correct task state.",
                taskState,
                intent.getIntExtra(NotificationConstants.EXTRA_ACTOR_TASK_STATE, -1));
    }

    @Test
    public void testCreateTrustedBringTabToFrontIntent_InvalidTabId() {
        int taskId = 456;
        int taskState = ActorTaskState.FINISHED;
        Intent intent =
                mController.createTrustedBringTabToFrontIntent(
                        taskId,
                        Tab.INVALID_TAB_ID,
                        /* glicConversationId= */ null,
                        taskState,
                        ActorForegroundServiceControllerImpl.ActorRoutingSource.NOTIFICATION);
        assertNotNull("Intent should not be null.", intent);
        assertEquals(
                "Intent extra should contain INVALID_TAB_ID for invalid tab ID.",
                Tab.INVALID_TAB_ID,
                IntentHandler.getBringTabToFrontId(intent));
        assertTrue(
                "Intent should have EXTRA_SHOW_ACTOR_CONTROL.",
                intent.getBooleanExtra(ActorNotificationFactory.EXTRA_SHOW_ACTOR_CONTROL, false));
        assertEquals(
                "Intent should have the correct taskId.",
                taskId,
                intent.getIntExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, -1));
        assertEquals(
                "Intent should have the correct task state.",
                taskState,
                intent.getIntExtra(NotificationConstants.EXTRA_ACTOR_TASK_STATE, -1));
    }

    @Test
    public void testIsActivityVisibleForTabs_NoActivities() {
        assertFalse(mController.isActivityVisibleForTabs(Collections.emptySet()));
    }

    @Test
    public void testIsActivityVisibleForTabs_WithTabs_NoSilenceWhenTabNotInActivity() {
        int tabId = 123;
        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.CREATED);
        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.RESUMED);
        when(mTabModelSelector.getTabById(tabId)).thenReturn(null);

        assertFalse(mController.isActivityVisibleForTabs(Collections.singleton(tabId)));
    }

    @Test
    public void testIsActivityVisibleForTabs_NoSilenceWhenInPiP() {
        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.CREATED);
        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.RESUMED);
        assertTrue(mController.isActivityVisibleForTabs(Collections.emptySet()));

        mChromeActivity.enterPictureInPictureMode(new PictureInPictureParams.Builder().build());
        assertTrue(mChromeActivity.isInPictureInPictureMode());

        assertFalse(mController.isActivityVisibleForTabs(Collections.emptySet()));
    }

    @Test
    public void testIsActivityVisibleForTabs_NoSilenceWhenInIncognito() {
        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.CREATED);
        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.RESUMED);
        when(mTabModelSelector.isIncognitoBrandedModelSelected()).thenReturn(true);

        assertFalse(mController.isActivityVisibleForTabs(Collections.singleton(123)));
    }

    @Test
    public void testIsActivityVisibleForTabs_SettingsActivity_NotVisible() {
        SettingsActivity settingsActivity = Robolectric.buildActivity(SettingsActivity.class).get();
        ApplicationStatus.onStateChangeForTesting(settingsActivity, ActivityState.CREATED);
        ApplicationStatus.onStateChangeForTesting(settingsActivity, ActivityState.RESUMED);
        assertFalse(mController.isActivityVisibleForTabs(Collections.singleton(123)));
    }

    @Test
    public void testIsActivityVisibleForTabs_UnfocusedTabbedWindowHostsTab() {
        int tabId = 123;
        when(mTabModelSelector.getTabById(tabId)).thenReturn(mTab);
        Activity focusedWindow = focusOtherTabbedWindowNextToChromeWindow();
        assertEquals(focusedWindow, ApplicationStatus.getLastTrackedFocusedActivity());

        assertTrue(mController.isActivityVisibleForTabs(Collections.singleton(tabId)));
    }

    @Test
    public void testIsActivityVisibleForTabs_StoppedUnfocusedWindowHostsTab() {
        int tabId = 123;
        when(mTabModelSelector.getTabById(tabId)).thenReturn(mTab);
        focusOtherTabbedWindowNextToChromeWindow();
        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.PAUSED);
        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.STOPPED);

        assertFalse(mController.isActivityVisibleForTabs(Collections.singleton(tabId)));
    }

    @Test
    public void testIsActivityVisibleForTabs_EmptyTabsIgnoresUnfocusedWindow() {
        focusOtherTabbedWindowNextToChromeWindow();
        assertTrue(mController.isActivityVisibleForTabs(Collections.emptySet()));

        when(mOtherWindowTabModelSelector.isIncognitoBrandedModelSelected()).thenReturn(true);

        assertFalse(mController.isActivityVisibleForTabs(Collections.emptySet()));
    }

    @Test
    public void testIsActivityVisibleForTabs_OccludedWindow() {
        int tabId = 123;
        when(mTabModelSelector.getTabById(tabId)).thenReturn(mTab);
        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.CREATED);
        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.RESUMED);
        assertTrue(mController.isActivityVisibleForTabs(Collections.singleton(tabId)));

        mChromeWindowOcclusionSupplier.set(true);

        assertFalse(mController.isActivityVisibleForTabs(Collections.singleton(tabId)));
    }

    @Test
    public void testIsActivityVisibleForTabs_CustomTabOrWebappWindow() {
        int tabId = 123;
        when(mTabModelSelector.getTabById(tabId)).thenReturn(mTab);
        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.CREATED);
        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.RESUMED);
        assertTrue(mController.isActivityVisibleForTabs(Collections.emptySet()));

        when(mTabWindowManager.getWindowIdForSelector(mTabModelSelector))
                .thenReturn(TabWindowManager.INVALID_WINDOW_ID);

        assertFalse(mController.isActivityVisibleForTabs(Collections.emptySet()));
        assertFalse(mController.isActivityVisibleForTabs(Collections.singleton(tabId)));
    }

    @Test
    public void testIsActivityVisibleForTabs_NoSilenceWhenActivityStopped() {
        int tabId = 123;
        when(mTabModelSelector.getTabById(tabId)).thenReturn(mTab);

        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.CREATED);
        assertFalse(mController.isActivityVisibleForTabs(Collections.emptySet()));
        assertFalse(mController.isActivityVisibleForTabs(Collections.singleton(tabId)));

        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.STARTED);
        assertTrue(mController.isActivityVisibleForTabs(Collections.emptySet()));
        assertTrue(mController.isActivityVisibleForTabs(Collections.singleton(tabId)));

        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.RESUMED);
        assertTrue(mController.isActivityVisibleForTabs(Collections.emptySet()));
        assertTrue(mController.isActivityVisibleForTabs(Collections.singleton(tabId)));

        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.PAUSED);
        assertTrue(mController.isActivityVisibleForTabs(Collections.emptySet()));
        assertTrue(mController.isActivityVisibleForTabs(Collections.singleton(tabId)));

        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.STOPPED);
        assertFalse(mController.isActivityVisibleForTabs(Collections.emptySet()));
        assertFalse(mController.isActivityVisibleForTabs(Collections.singleton(tabId)));
    }

    @Test
    public void testIsActivityVisibleForTabs_NoSilenceWhenActivityFinishing() {
        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.CREATED);
        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.RESUMED);
        assertTrue(mController.isActivityVisibleForTabs(Collections.emptySet()));

        mChromeActivity.finish();
        assertTrue(mChromeActivity.isFinishing());

        assertFalse(mController.isActivityVisibleForTabs(Collections.emptySet()));
    }

    @Test
    public void testIsActivityVisibleForTabs_NoSilenceWhenActivityDestroyed() {
        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.CREATED);
        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.RESUMED);
        assertTrue(mController.isActivityVisibleForTabs(Collections.emptySet()));

        mChromeActivity.setDestroyedForTesting(true);
        assertTrue(mChromeActivity.isDestroyed());

        assertFalse(mController.isActivityVisibleForTabs(Collections.emptySet()));
    }

    @Test
    public void testIsActivityVisibleForTabs_NoSilenceOnNtp() {
        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.CREATED);
        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.RESUMED);

        GURL ntpUrl = new GURL("chrome-native://newtab/");
        when(mTab.getUrl()).thenReturn(ntpUrl);
        when(mTabModelSelector.getCurrentTab()).thenReturn(mTab);

        assertFalse(mController.isActivityVisibleForTabs(Collections.singleton(123)));
    }

    @Test
    public void testIsActivityVisibleForTabsIncludingNtp_OnNtp() {
        int tabId = 123;
        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.CREATED);
        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.RESUMED);

        GURL ntpUrl = new GURL("chrome-native://newtab/");
        when(mTab.getId()).thenReturn(tabId);
        when(mTab.getUrl()).thenReturn(ntpUrl);
        when(mTabModelSelector.getCurrentTab()).thenReturn(mTab);
        when(mTabModelSelector.getTabById(tabId)).thenReturn(mTab);

        assertFalse(mController.isActivityVisibleForTabs(Collections.emptySet()));
        assertFalse(mController.isActivityVisibleForTabs(Collections.singleton(tabId)));
        assertTrue(mController.isActivityVisibleForTabsIncludingNtp(Collections.emptySet()));
        assertTrue(mController.isActivityVisibleForTabsIncludingNtp(Collections.singleton(tabId)));
        assertFalse(mController.isActivityVisibleForTabsIncludingNtp(Collections.singleton(999)));

        when(mTabModelSelector.isIncognitoBrandedModelSelected()).thenReturn(true);
        assertFalse(mController.isActivityVisibleForTabsIncludingNtp(Collections.singleton(tabId)));
        when(mTabModelSelector.isIncognitoBrandedModelSelected()).thenReturn(false);

        mChromeActivity.enterPictureInPictureMode(new PictureInPictureParams.Builder().build());
        assertFalse(mController.isActivityVisibleForTabsIncludingNtp(Collections.singleton(tabId)));
    }

    @Test
    public void testIsActivityVisibleForTabsIncludingNtp_BackgroundTabWhileOnUnrelatedNtp() {
        int ntpTabId = 123;
        int backgroundTabId = 456;
        Tab backgroundTab = mock(Tab.class);
        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.CREATED);
        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.RESUMED);

        when(mTab.getId()).thenReturn(ntpTabId);
        when(mTab.getUrl()).thenReturn(new GURL("chrome-native://newtab/"));
        when(mTabModelSelector.getCurrentTab()).thenReturn(mTab);
        when(mTabModelSelector.getTabById(backgroundTabId)).thenReturn(backgroundTab);

        assertFalse(
                mController.isActivityVisibleForTabsIncludingNtp(
                        Collections.singleton(backgroundTabId)));
    }

    @Test
    public void testResolveActorIntentTabId() {
        assertEquals(
                "Null intent should return INVALID_TAB_ID.",
                Tab.INVALID_TAB_ID,
                ActorForegroundServiceController.resolveActorIntentTabId(null));

        Intent nonActorIntent = new Intent(Intent.ACTION_VIEW);
        assertEquals(
                "Non-actor intent with invalid tab ID should return INVALID_TAB_ID.",
                Tab.INVALID_TAB_ID,
                ActorForegroundServiceController.resolveActorIntentTabId(nonActorIntent));

        Intent invalidTaskIntent = new Intent(Intent.ACTION_VIEW);
        invalidTaskIntent.putExtra(
                NotificationConstants.EXTRA_ACTOR_TASK_ID, ActorTask.INVALID_TASK_ID);
        assertEquals(
                "Intent with INVALID_TASK_ID should return INVALID_TAB_ID.",
                Tab.INVALID_TAB_ID,
                ActorForegroundServiceController.resolveActorIntentTabId(invalidTaskIntent));

        Intent actorIntent = new Intent(Intent.ACTION_VIEW);
        actorIntent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, 123);

        Profile profile = mock(Profile.class);
        ProfileManager.setLastUsedProfileForTesting(profile);
        ActorKeyedService actorKeyedService = mock(ActorKeyedService.class);
        ActorKeyedServiceFactory.setForTesting(actorKeyedService);

        // When task does not exist, should return INVALID_TAB_ID.
        assertEquals(
                "Non-existent task should return INVALID_TAB_ID.",
                Tab.INVALID_TAB_ID,
                ActorForegroundServiceController.resolveActorIntentTabId(actorIntent));

        ActorTask task = mock(ActorTask.class);
        when(actorKeyedService.getTask(123)).thenReturn(task);
        when(task.getTargetTabId()).thenReturn(789);

        assertEquals(
                "Should resolve tab ID from task.getTargetTabId().",
                789,
                ActorForegroundServiceController.resolveActorIntentTabId(actorIntent));

        Intent conversationIntent = new Intent(Intent.ACTION_VIEW);
        conversationIntent.putExtra(GlicIntentConstants.EXTRA_CONVERSATION_ID, "conv_456");

        assertEquals(
                "Non-existent conversation task should return INVALID_TAB_ID.",
                Tab.INVALID_TAB_ID,
                ActorForegroundServiceController.resolveActorIntentTabId(conversationIntent));

        ActorTask conversationTask = mock(ActorTask.class);
        when(actorKeyedService.getTaskByConversationId("conv_456")).thenReturn(conversationTask);
        when(conversationTask.getTargetTabId()).thenReturn(999);

        assertEquals(
                "Should resolve tab ID from conversationTask.getTargetTabId().",
                999,
                ActorForegroundServiceController.resolveActorIntentTabId(conversationIntent));

        ActorKeyedServiceFactory.setForTesting(null);
    }

    @Test
    public void testResolveActorIntentTaskId_PrefersConversationIdAndFallsBackToTaskId() {
        assertEquals(
                ActorTask.INVALID_TASK_ID,
                ActorForegroundServiceController.resolveActorIntentTaskId(null));

        Profile profile = mock(Profile.class);
        ProfileManager.setLastUsedProfileForTesting(profile);
        ActorKeyedService actorKeyedService = mock(ActorKeyedService.class);
        ActorKeyedServiceFactory.setForTesting(actorKeyedService);

        ActorTask conversationTask = mock(ActorTask.class);
        when(conversationTask.getId()).thenReturn(999);
        ActorTask taskIdTask = mock(ActorTask.class);
        when(taskIdTask.getId()).thenReturn(123);

        Intent bothExtrasIntent = new Intent(Intent.ACTION_VIEW);
        bothExtrasIntent.putExtra(GlicIntentConstants.EXTRA_CONVERSATION_ID, "conv_active");
        bothExtrasIntent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, 123);

        when(actorKeyedService.getTaskByConversationId("conv_active")).thenReturn(conversationTask);
        assertEquals(
                "Conversation ID should take precedence over task ID.",
                999,
                ActorForegroundServiceController.resolveActorIntentTaskId(bothExtrasIntent));
        verify(actorKeyedService, never()).getTask(123);

        when(actorKeyedService.getTaskByConversationId("conv_active")).thenReturn(null);
        when(actorKeyedService.getTask(123)).thenReturn(taskIdTask);
        assertEquals(
                "Should fall back to task ID when conversation lookup returns null.",
                123,
                ActorForegroundServiceController.resolveActorIntentTaskId(bothExtrasIntent));

        Intent taskIdOnlyIntent = new Intent(Intent.ACTION_VIEW);
        taskIdOnlyIntent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, 123);
        assertEquals(
                123, ActorForegroundServiceController.resolveActorIntentTaskId(taskIdOnlyIntent));
        verify(actorKeyedService, never()).getTaskByConversationId(null);

        ActorKeyedServiceFactory.setForTesting(null);
    }

    @Test
    public void testProvisionBackgroundTabForTask_DelegatesToManager() {
        NotificationProxyUtils.setNotificationEnabledForTest(true);
        mController.setBackgroundManagerForTesting(mMockBackgroundManager);
        @SuppressWarnings("unchecked")
        Callback<Tab> callback = mock(Callback.class);

        mController.provisionBackgroundTabForTask(mProfile, 123, callback);

        verify(mMockBackgroundManager).provisionBackgroundTabForTask(mProfile, 123, callback);
    }

    @Test
    public void testDiscardBackgroundTabForTask_DelegatesToManager() {
        mController.setBackgroundManagerForTesting(mMockBackgroundManager);

        mController.discardBackgroundTabForTask(mProfile, 123, mTab);

        verify(mMockBackgroundManager).discardBackgroundTabForTask(mProfile, 123, mTab);
    }

    @Test
    public void testProvisionBackgroundTabForTask_BackgroundActuationDisabled_ReturnsNull() {
        NotificationProxyUtils.setNotificationEnabledForTest(false);
        mController.setBackgroundManagerForTesting(null);
        @SuppressWarnings("unchecked")
        Callback<Tab> callback = mock(Callback.class);

        mController.provisionBackgroundTabForTask(mProfile, 123, callback);

        assertNull(
                "Should not create manager when background actuation is disabled.",
                mController.getBackgroundActuationManager());
        verify(callback).onResult(null);
    }

    @Test
    public void testProvisionBackgroundTabForTask_NullBackgroundManager_CreatesManager() {
        NotificationProxyUtils.setNotificationEnabledForTest(true);
        mController.setBackgroundManagerForTesting(null);
        assertNull(mController.getBackgroundActuationManager());

        OffscreenRenderingManager mockOffscreenManager = mock(OffscreenRenderingManager.class);
        ActivityWindowAndroid mockWindowAndroid = mock(ActivityWindowAndroid.class);
        WebContents mockWebContents = mock(WebContents.class);
        when(mockOffscreenManager.getOffscreenWindow()).thenReturn(mockWindowAndroid);
        when(mTab.getWebContents()).thenReturn(mockWebContents);
        when(mTab.getUserDataHost()).thenReturn(new UserDataHost());
        OffscreenRenderingManager.setInstanceForTesting(mockOffscreenManager);
        TabBuilder.setTabForTesting(mTab);

        try {
            @SuppressWarnings("unchecked")
            Callback<Tab> callback = mock(Callback.class);
            mController.provisionBackgroundTabForTask(mProfile, 123, callback);

            assertNotNull(
                    "provisionBackgroundTabForTask should lazily initialize the manager.",
                    mController.getBackgroundActuationManager());
            verify(mockOffscreenManager)
                    .acquire(
                            eq(mockWebContents),
                            anyInt(),
                            anyInt(),
                            eq(OffscreenRenderingCaller.ACTOR_BACKGROUND));
        } finally {
            TabBuilder.setTabForTesting(null);
            OffscreenRenderingManager.setInstanceForTesting(null);
        }
    }

    @Test
    public void testStartBackgroundActuation_DelegatesToManager() {
        mController.setBackgroundManagerForTesting(mMockBackgroundManager);
        Profile profile = mock(Profile.class);

        mController.startBackgroundActuation(profile, "test-msg-id");

        verify(mMockBackgroundManager).startBackgroundActuation(profile, "test-msg-id");
    }

    @Test
    public void testStartBackgroundActuation_ActivityVisible_DoesNotStartBackgroundActuation() {
        MultiWindowUtils.setLastAccessedWindowIdForTesting(42);
        MultiWindowUtils.setActivityByWindowIdForTesting(42, mChromeActivity);
        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.CREATED);
        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.RESUMED);

        ActorKeyedService mockActorService = mock(ActorKeyedService.class);
        ActorKeyedServiceFactory.setForTesting(mockActorService);
        mController.setBackgroundManagerForTesting(mMockBackgroundManager);

        when(mTabModelSelector.getCurrentTab()).thenReturn(null);

        mController.startBackgroundActuation(mProfile, "test-message-id");

        verify(mMockBackgroundManager, never())
                .startBackgroundActuation(mProfile, "test-message-id");
        verify(mockActorService).notifyBackgroundSetupFailed(eq("test-message-id"));

        ActorKeyedServiceFactory.setForTesting(null);
    }

    @Test
    public void testStartBackgroundActuation_ActivityVisible_ReusesNtpTab() {
        MultiWindowUtils.setLastAccessedWindowIdForTesting(42);
        MultiWindowUtils.setActivityByWindowIdForTesting(42, mChromeActivity);
        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.CREATED);
        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.RESUMED);

        ActorKeyedService mockActorService = mock(ActorKeyedService.class);
        ActorKeyedServiceFactory.setForTesting(mockActorService);
        mController.setBackgroundManagerForTesting(mMockBackgroundManager);

        Tab ntpTab = mock(Tab.class);
        when(ntpTab.getId()).thenReturn(555);
        when(ntpTab.getUrl()).thenReturn(new GURL(UrlConstants.NTP_URL));
        when(ntpTab.isIncognito()).thenReturn(false);
        when(mTabModelSelector.getCurrentTab()).thenReturn(ntpTab);

        mController.startBackgroundActuation(mProfile, "test-message-id");

        verify(mockActorService).setTabReady(eq(ntpTab), eq("test-message-id"));
        verify(mockActorService, never()).notifyBackgroundSetupFailed(any());
        verify(mMockBackgroundManager, never()).startBackgroundActuation(any(), any());

        ActorKeyedServiceFactory.setForTesting(null);
    }

    @Test
    public void testCreateTrustedPendingActorTaskNewTabIntent() {
        Intent intent = mController.createTrustedPendingActorTaskNewTabIntent();

        assertNotNull(intent);
        assertEquals(Intent.ACTION_VIEW, intent.getAction());
        assertEquals(UrlConstants.NTP_URL, intent.getDataString());
        assertTrue((intent.getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK) != 0);
        assertTrue(
                intent.getBooleanExtra(GlicIntentConstants.EXTRA_GLIC_PENDING_ACTOR_TASK, false));
        assertTrue(IntentHandler.wasIntentSenderChrome(intent));
    }

    @Test
    public void testOnTaskCompleted_DelegatesToBackgroundManager() {
        ActorKeyedService service = mock(ActorKeyedService.class);
        mController.setBackgroundManagerForTesting(mMockBackgroundManager);

        mController.onTaskCompleted(service, 123);

        verify(mMockBackgroundManager).onTaskCompleted(service, 123);
    }

    @Test
    public void testGetActorRoutingSource() {
        String packageName = ContextUtils.getApplicationContext().getPackageName();

        assertEquals(
                ActorForegroundServiceController.ActorRoutingSource.INVALID,
                ActorForegroundServiceController.getActorRoutingSource(null));

        Intent untrustedIntent = new Intent(Intent.ACTION_VIEW);
        untrustedIntent.putExtra(
                NotificationConstants.EXTRA_ACTOR_ROUTING_SOURCE,
                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION);
        assertEquals(
                ActorForegroundServiceController.ActorRoutingSource.INVALID,
                ActorForegroundServiceController.getActorRoutingSource(untrustedIntent));

        Intent missingSourceIntent = new Intent(Intent.ACTION_VIEW);
        missingSourceIntent.setPackage(packageName);
        IntentUtils.addTrustedIntentExtras(missingSourceIntent);
        assertEquals(
                ActorForegroundServiceController.ActorRoutingSource.INVALID,
                ActorForegroundServiceController.getActorRoutingSource(missingSourceIntent));

        Intent notificationIntent = new Intent(Intent.ACTION_VIEW);
        notificationIntent.setPackage(packageName);
        notificationIntent.putExtra(
                NotificationConstants.EXTRA_ACTOR_ROUTING_SOURCE,
                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION);
        IntentUtils.addTrustedIntentExtras(notificationIntent);
        assertEquals(
                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION,
                ActorForegroundServiceController.getActorRoutingSource(notificationIntent));

        Intent externalTriggerIntent = new Intent(Intent.ACTION_VIEW);
        externalTriggerIntent.setPackage(packageName);
        externalTriggerIntent.putExtra(
                NotificationConstants.EXTRA_ACTOR_ROUTING_SOURCE,
                ActorForegroundServiceController.ActorRoutingSource.EXTERNAL_TRIGGER);
        IntentUtils.addTrustedIntentExtras(externalTriggerIntent);
        assertEquals(
                ActorForegroundServiceController.ActorRoutingSource.EXTERNAL_TRIGGER,
                ActorForegroundServiceController.getActorRoutingSource(externalTriggerIntent));

        Intent outOfRangeIntent = new Intent(Intent.ACTION_VIEW);
        outOfRangeIntent.setPackage(packageName);
        outOfRangeIntent.putExtra(NotificationConstants.EXTRA_ACTOR_ROUTING_SOURCE, 99);
        IntentUtils.addTrustedIntentExtras(outOfRangeIntent);
        assertEquals(
                ActorForegroundServiceController.ActorRoutingSource.INVALID,
                ActorForegroundServiceController.getActorRoutingSource(outOfRangeIntent));
    }

    @Test
    public void testStartBackgroundActuation_Desktop_ActivityNotVisible_NotifiesFailure() {
        DeviceInfo.setIsDesktopForTesting(true);
        mController.setBackgroundManagerForTesting(null);

        mController.startBackgroundActuation(mProfile, "test-message-id");

        assertNull(
                "Should not create manager on desktop when activity is not visible.",
                mController.getBackgroundActuationManager());
        verify(mMockActorService).notifyBackgroundSetupFailed("test-message-id");
    }

    @Test
    public void testStartBackgroundActuation_Desktop_ActivityVisible_SetsTabReady() {
        DeviceInfo.setIsDesktopForTesting(true);
        MultiWindowUtils.setLastAccessedWindowIdForTesting(42);
        MultiWindowUtils.setActivityByWindowIdForTesting(42, mChromeActivity);
        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.CREATED);
        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.RESUMED);

        mController.setBackgroundManagerForTesting(null);
        when(mTab.getUrl()).thenReturn(new GURL(UrlConstants.NTP_URL));
        when(mTab.isIncognito()).thenReturn(false);
        when(mTabModelSelector.getCurrentTab()).thenReturn(mTab);

        mController.startBackgroundActuation(mProfile, "test-message-id");

        assertNull(
                "Should not create manager when activity is visible.",
                mController.getBackgroundActuationManager());
        verify(mMockActorService).setTabReady(mTab, "test-message-id");
        verify(mMockActorService, never()).notifyBackgroundSetupFailed(any());
    }

    private TestAsyncInitializationActivity createTabbedWindow(
            TabModelSelector selector,
            int windowId,
            SettableNonNullObservableSupplier<Boolean> occlusionSupplier) {
        ActivityWindowAndroid window = mock(ActivityWindowAndroid.class);
        UnownedUserDataHost host = new UnownedUserDataHost();
        when(window.getUnownedUserDataHost()).thenReturn(host);
        when(window.getOcclusionSupplier()).thenReturn(occlusionSupplier);
        NonNullObservableSupplier<TabModelSelector> selectorSupplier =
                ObservableSuppliers.createNonNull(selector);
        mSelectorSuppliers.add(selectorSupplier);
        TabModelSelectorSupplier.attach(host, selectorSupplier);
        when(mTabWindowManager.getWindowIdForSelector(selector)).thenReturn(windowId);

        TestAsyncInitializationActivity activity =
                Robolectric.buildActivity(TestAsyncInitializationActivity.class).get();
        activity.setWindowAndroidForTesting(window);
        return activity;
    }

    private Activity focusOtherTabbedWindowNextToChromeWindow() {
        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.CREATED);
        ApplicationStatus.onStateChangeForTesting(mChromeActivity, ActivityState.RESUMED);
        TestAsyncInitializationActivity otherWindow =
                createTabbedWindow(
                        mOtherWindowTabModelSelector,
                        OTHER_WINDOW_ID,
                        ObservableSuppliers.createNonNull(false));
        ApplicationStatus.onStateChangeForTesting(otherWindow, ActivityState.CREATED);
        ApplicationStatus.onStateChangeForTesting(otherWindow, ActivityState.RESUMED);
        return otherWindow;
    }

    public ServiceConnection getServiceConnectionForTesting() {
        return mController.getServiceConnectionForTesting();
    }
}
