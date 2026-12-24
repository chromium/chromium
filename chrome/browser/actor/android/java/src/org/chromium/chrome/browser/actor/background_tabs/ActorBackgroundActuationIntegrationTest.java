// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor.background_tabs;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.timeout;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Intent;

import androidx.test.filters.MediumTest;
import androidx.test.runner.lifecycle.Stage;

import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ContextUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DisableLeakChecks;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.Restriction;
import org.chromium.base.test.util.UrlUtils;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.actor.ActorBackgroundActuationManager;
import org.chromium.chrome.browser.actor.ActorForegroundServiceControllerImpl;
import org.chromium.chrome.browser.actor.ActorForegroundServiceImpl;
import org.chromium.chrome.browser.actor.ActorKeyedService;
import org.chromium.chrome.browser.actor.ActorKeyedServiceFactory;
import org.chromium.chrome.browser.actor.ActorTask;
import org.chromium.chrome.browser.actor.ActorTaskState;
import org.chromium.chrome.browser.actor.ActorUtils;
import org.chromium.chrome.browser.actor.BackgroundTabPool;
import org.chromium.chrome.browser.actor.BackgroundTabPoolManager;
import org.chromium.chrome.browser.actor.BackgroundTabRestorationHelper;
import org.chromium.chrome.browser.actor.foreground_service.ActorForegroundServiceController;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.glic.GlicKeyedService;
import org.chromium.chrome.browser.glic.GlicKeyedServiceFactory;
import org.chromium.chrome.browser.offscreen_rendering.OffscreenRenderingManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabDelegateFactory;
import org.chromium.chrome.browser.tab.TabState;
import org.chromium.chrome.browser.tab.TabTestUtils;
import org.chromium.chrome.browser.tab.TabWebContentsDelegateAndroid;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabCreatorManager;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.tabmodel.TabOrchestratorType;
import org.chromium.chrome.browser.tabpersistence.TabStateDirectory;
import org.chromium.chrome.browser.tabpersistence.TabStateFileManager;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.util.ChromeApplicationTestUtils;
import org.chromium.chrome.test.util.ChromeTabUtils;
import org.chromium.components.embedder_support.contextmenu.ContextMenuPopulatorFactory;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.content_public.common.ContentUrlConstants;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.WindowAndroid;

import java.io.File;
import java.util.Collections;
import java.util.Set;

/**
 * Integration tests for Actor background actuation when Chrome transitions between foreground and
 * background states across activity lifecycle events.
 */
@RunWith(ChromeJUnit4ClassRunner.class)
@EnableFeatures({
    ChromeFeatureList.GLIC_BACKGROUND_ACTUATION,
    ChromeFeatureList.ACTOR_LIVE_NOTIFICATION,
    ChromeFeatureList.ACTOR_NOTIFICATION_INTENT_ROUTING,
    ChromeFeatureList.ACTOR_STEP_PROGRESS_NOTIFICATION,
})
@Restriction(DeviceFormFactor.PHONE_OR_TABLET)
@DisableIf.Device(DeviceFormFactor.DESKTOP)
@DoNotBatch(reason = "Tests background actuation and tab model state across activity lifecycles.")
@DisableLeakChecks("Activity destruction causes production leak in TabBottomSheetWebUi")
@SuppressWarnings("DirectInvocationOnMock")
public class ActorBackgroundActuationIntegrationTest {
    private static final int TASK_ID = 123;
    private static final String GLIC_CONVERSATION_ID = "background-conversation";

    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private ActorKeyedService mActorService;
    @Mock private ActorTask mActorTask;
    @Mock private ActorForegroundServiceImpl mForegroundService;
    @Mock private ActorForegroundServiceImpl.LocalBinder mBinder;
    @Mock private GlicKeyedService mGlicKeyedService;

    private ActorForegroundServiceControllerImpl mController;
    private ActorBackgroundActuationManager mBackgroundManager;
    private Tab mTab;
    private WindowAndroid mSimulatedNewWindow;

    @Before
    public void setUp() throws Exception {
        ChromeFeatureList.sGlicBackgroundActuationRequireNotifications.setForTesting(false);
        // Must be set before the activity starts so that ActorTaskHelper exists and detaches tabs
        // when the activity stops. Tests that detach tabs by hand are unaffected: their task owns
        // mTab, so the extra detach on stop finds nothing left in the model.
        GlicEnabling.setEnabledForTesting(true);

        mTab = mActivityTestRule.startOnBlankPage().getTab();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    when(mActorTask.getId()).thenReturn(TASK_ID);
                    when(mActorTask.getState()).thenReturn(ActorTaskState.ACTING);
                    when(mActorTask.isActingOnTab(mTab.getId())).thenReturn(true);
                    when(mActorTask.isUnderActorControl()).thenReturn(true);
                    when(mActorTask.getTabs()).thenReturn(Collections.singleton(mTab.getId()));
                    when(mActorTask.getLastActedTabs())
                            .thenReturn(Collections.singleton(mTab.getId()));
                    when(mActorTask.getLastActuatedTabId()).thenReturn(mTab.getId());

                    when(mActorService.getActiveTasks())
                            .thenReturn(Collections.singletonList(mActorTask));
                    when(mActorService.getActiveTasksCount()).thenReturn(1);
                    when(mActorService.getTask(TASK_ID)).thenReturn(mActorTask);
                    when(mActorService.getCurrentActiveTask()).thenReturn(mActorTask);
                    when(mActorService.getActiveTaskIdOnTab(mTab.getId())).thenReturn(TASK_ID);
                    when(mActorService.getActiveTaskIdOnTab(mTab.getId(), false))
                            .thenReturn(TASK_ID);
                    when(mActorService.getActiveTaskIdOnTab(mTab.getId(), true))
                            .thenReturn(TASK_ID);

                    ActorKeyedServiceFactory.setForTesting(mActorService);
                    GlicKeyedServiceFactory.setForTesting(mGlicKeyedService);

                    when(mBinder.getService()).thenReturn(mForegroundService);
                    mController = new ActorForegroundServiceControllerImpl();
                    mBackgroundManager = new ActorBackgroundActuationManager();
                    mController.setBackgroundManagerForTesting(mBackgroundManager);
                    mController.getServiceConnectionForTesting().onServiceConnected(null, mBinder);
                    ActorForegroundServiceController.setInstanceForTesting(mController);
                });
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Tests that finish the Activity hand mTab to background actuation or to a
                    // mock TabModel, so no TabModel destroys it. Destroy it before the pools,
                    // which its LiveBackgroundTab observer still references.
                    if (mTab != null
                            && !mTab.isDestroyed()
                            && mActivityTestRule.getActivity().isFinishing()) {
                        mTab.destroy();
                    }
                    if (mSimulatedNewWindow != null) {
                        mSimulatedNewWindow.destroy();
                        mSimulatedNewWindow = null;
                    }
                    BackgroundTabPoolManager.resetForTesting();
                    if (mBackgroundManager != null) {
                        mBackgroundManager.destroy();
                    }
                    if (mController != null) {
                        mController.destroyBackgroundActuationManager();
                    }
                    OffscreenRenderingManager.getInstance().resetForTesting();
                });
        ActorForegroundServiceController.setInstanceForTesting(null);
        ActorKeyedServiceFactory.setForTesting(null);
        GlicKeyedServiceFactory.setForTesting(null);
    }

    /**
     * Verifies that when Chrome is backgrounded and the activity stops while an Actor task is in
     * progress, the tab transitions to offscreen background rendering, and foregrounding the
     * activity restores the tab while the task continues running.
     */
    @Test
    @MediumTest
    public void
            testChromeToBackground_CtaStops_TaskInProgress_ForegroundRestoresTabAndTaskContinues()
                    throws Exception {
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        TabModelSelector selector = activity.getTabModelSelector();
        TabModel model = selector.getModel(/* incognito= */ false);
        TabDelegateFactory delegateFactory = TabTestUtils.getDelegateFactory(mTab);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    verifyTabInForegroundModel(model, mTab);
                    assertEquals(TASK_ID, (int) mActorService.getActiveTaskIdOnTab(mTab.getId()));
                });

        // Transition active tasks to background when activity stops.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mController.transitionActiveTasksToBackground(selector);
                });

        int placeholderTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> verifyTabTransitionedToBackground(model, mTab));

        // Task remains acting on the tab while in the background.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(TASK_ID, (int) mActorService.getActiveTaskIdOnTab(mTab.getId()));
                });

        // Restore tab back to the active window when activity returns to foreground.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mController.restoreActiveWindowBackgroundTabs(
                            selector, activity.getWindowAndroid(), delegateFactory);
                });

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    verifyTabInForegroundModel(model, mTab);
                    assertNull(model.getTabById(placeholderTabId));
                    assertTrue(mBackgroundManager.getBackgroundSessions().isEmpty());
                    assertEquals(TASK_ID, (int) mActorService.getActiveTaskIdOnTab(mTab.getId()));
                });
    }

    /**
     * Verifies that when Chrome is backgrounded and an Actor task completes while the activity is
     * stopped, the tab is restored back to the activity model and its state is persisted to disk.
     */
    @Test
    @MediumTest
    public void testChromeToBackground_CtaStops_TaskCompleted_TabsRestoredAndSavedToDisk()
            throws Exception {
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        TabModelSelector selector = activity.getTabModelSelector();
        TabModel model = selector.getModel(/* incognito= */ false);

        ThreadUtils.runOnUiThreadBlocking(() -> verifyTabInForegroundModel(model, mTab));

        // Transition active tasks to background when activity stops.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mController.transitionActiveTasksToBackground(selector);
                });

        int placeholderTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> verifyTabTransitionedToBackground(model, mTab));

        // Complete the task while the activity is stopped in background.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    when(mActorTask.getState()).thenReturn(ActorTaskState.FINISHED);
                    when(mActorTask.isCompleted()).thenReturn(true);
                    when(mActorTask.isUnderActorControl()).thenReturn(false);

                    mController.onTaskCompleted(mActorService, TASK_ID);
                });

        // Warm session restoration places the tab back in the model and destroys placeholder.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    verifyTabInForegroundModel(model, mTab);
                    assertNull(model.getTabById(placeholderTabId));
                    assertTrue(mBackgroundManager.getBackgroundSessions().isEmpty());
                });

        // Persist tab state to disk upon backgrounding / completion.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    activity.saveState();
                });

        File stateFolder = TabStateDirectory.getOrCreateTabbedModeStateDirectory();
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    File tabFile =
                            TabStateFileManager.getTabStateFile(
                                    stateFolder,
                                    mTab.getId(),
                                    /* encrypted= */ false,
                                    /* isFlatbuffer= */ true);
                    File legacyFile =
                            TabStateFileManager.getTabStateFile(
                                    stateFolder,
                                    mTab.getId(),
                                    /* encrypted= */ false,
                                    /* isFlatbuffer= */ false);
                    Criteria.checkThat(
                            "Tab state file should exist on disk after saving state",
                            tabFile.exists() || legacyFile.exists(),
                            Matchers.is(true));
                });
    }

    /**
     * Verifies that when Chrome is backgrounded and the activity is destroyed while an Actor task
     * is in progress, the task and background session remain alive, and foregrounding in a new
     * activity restores the tab and allows the task to keep working.
     */
    @Test
    @MediumTest
    public void
            testChromeToBackground_CtaDestroyed_TaskInProgress_ForegroundRestoresTabAndTaskContinues()
                    throws Exception {
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        TabModelSelector selector = activity.getTabModelSelector();
        TabModel model = selector.getModel(/* incognito= */ false);

        ThreadUtils.runOnUiThreadBlocking(() -> verifyTabInForegroundModel(model, mTab));

        // Transition active tasks to background session.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mController.transitionActiveTasksToBackground(selector);
                });

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(1, mBackgroundManager.getBackgroundSessions().size());
                    assertTrue(mTab.getIsOffscreenRenderingSupplier().get());
                });

        int windowId =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                TabWindowManagerSingleton.getInstance()
                                        .getWindowIdForSelector(selector));
        Profile profile = ThreadUtils.runOnUiThreadBlocking(() -> model.getProfile());

        // Destroy previous activity while background actuation keeps the task alive.
        ApplicationTestUtils.finishActivity(activity);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(1, mBackgroundManager.getBackgroundSessions().size());
                });

        // Restore tab into the newly created / restored activity window.
        ThreadUtils.runOnUiThreadBlocking(() -> restoreIntoSimulatedNewWindow(windowId, profile));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertFalse(mTab.getIsOffscreenRenderingSupplier().get());
                    assertTrue(mBackgroundManager.getBackgroundSessions().isEmpty());
                    assertEquals(TASK_ID, (int) mActorService.getActiveTaskIdOnTab(mTab.getId()));
                });
    }

    /**
     * Verifies that when a paused Actor task is backgrounded and the activity is destroyed, the
     * task remains in PAUSED_BY_USER state, the background session remains alive, the background
     * tab pool holds the tab, and the foreground service controller remains connected.
     */
    @Test
    @MediumTest
    public void testPausedTaskPersistsWhenActivityDestroyed() throws Exception {
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        TabModelSelector selector = activity.getTabModelSelector();
        TabModel model = selector.getModel(/* incognito= */ false);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    verifyTabInForegroundModel(model, mTab);
                    when(mActorTask.getState()).thenReturn(ActorTaskState.PAUSED_BY_USER);
                    when(mActorTask.isUnderActorControl()).thenReturn(false);
                    when(mActorTask.isCompleted()).thenReturn(false);
                });

        // Transition active tasks to background while task is paused.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mController.transitionActiveTasksToBackground(selector);
                });

        int placeholderTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> verifyTabTransitionedToBackground(model, mTab));

        // Verify background session and tab pool state before activity destruction.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(1, mBackgroundManager.getBackgroundSessions().size());
                    assertTrue(mTab.getIsOffscreenRenderingSupplier().get());
                    BackgroundTabPool pool = BackgroundTabRestorationHelper.acquirePool(selector);
                    assertNotNull(pool);
                    assertTrue(pool.getAllPlaceholderTabIds().contains(placeholderTabId));
                });

        // Destroy previous activity while background actuation keeps the task alive.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    activity.finish();
                });

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(1, mBackgroundManager.getBackgroundSessions().size());
                    assertEquals(ActorTaskState.PAUSED_BY_USER, mActorTask.getState());
                    assertFalse(mActorTask.isCompleted());
                    assertTrue(mController.isConnected());
                });
    }

    /**
     * Verifies Case 4: When Chrome activity is destroyed and an Actor task completes while no
     * activity is alive, offscreen rendering is stopped immediately, tab state is marked dirty in
     * the cache, the session persists in RAM, and opening a new activity restores the tab cleanly.
     */
    @Test
    @MediumTest
    public void testChromeToBackground_CtaDestroyed_TaskCompleted_IdlePersistenceInRam()
            throws Exception {
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        TabModelSelector selector = activity.getTabModelSelector();
        TabModel model = selector.getModel(/* incognito= */ false);

        ThreadUtils.runOnUiThreadBlocking(() -> verifyTabInForegroundModel(model, mTab));

        // Transition active tasks to background session.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mController.transitionActiveTasksToBackground(selector);
                });

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(1, mBackgroundManager.getBackgroundSessions().size());
                    assertTrue(mTab.getIsOffscreenRenderingSupplier().get());
                });

        int windowId =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                TabWindowManagerSingleton.getInstance()
                                        .getWindowIdForSelector(selector));
        Profile profile = ThreadUtils.runOnUiThreadBlocking(() -> model.getProfile());

        // Destroy previous activity while background actuation keeps the task alive.
        ApplicationTestUtils.finishActivity(activity);

        // Complete the task while no activity is alive.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    when(mActorTask.getState()).thenReturn(ActorTaskState.FINISHED);
                    when(mActorTask.isCompleted()).thenReturn(true);
                    when(mActorTask.isUnderActorControl()).thenReturn(false);

                    mController.onTaskCompleted(mActorService, TASK_ID);
                });

        // Verify offscreen rendering is stopped, but session is preserved in RAM.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertFalse(mTab.getIsOffscreenRenderingSupplier().get());
                    assertEquals(1, mBackgroundManager.getBackgroundSessions().size());
                });

        // When a new activity is launched/restored, restore the session into the new window.
        ThreadUtils.runOnUiThreadBlocking(() -> restoreIntoSimulatedNewWindow(windowId, profile));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertFalse(mTab.getIsOffscreenRenderingSupplier().get());
                    assertTrue(mBackgroundManager.getBackgroundSessions().isEmpty());
                });
    }

    /**
     * Verifies that step progress updates received while an Actor task is running in the background
     * maintain the background actuation session and offscreen rendering state.
     */
    @Test
    @MediumTest
    public void testChromeToBackground_StepProgressUpdated_MaintainsBackgroundActuationState()
            throws Exception {
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        TabModelSelector selector = activity.getTabModelSelector();
        TabModel model = selector.getModel(/* incognito= */ false);
        TabDelegateFactory delegateFactory = TabTestUtils.getDelegateFactory(mTab);

        ThreadUtils.runOnUiThreadBlocking(() -> verifyTabInForegroundModel(model, mTab));

        // Transition active tasks to background.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mController.transitionActiveTasksToBackground(selector);
                });

        int placeholderTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> verifyTabTransitionedToBackground(model, mTab));

        // Simulate step action update while in background.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    when(mActorTask.getCurrentActionName()).thenReturn("Navigating to page...");
                    assertEquals(1, mBackgroundManager.getBackgroundSessions().size());
                    assertTrue(mTab.getIsOffscreenRenderingSupplier().get());
                });

        // Bring Chrome back to foreground and verify clean restoration.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mController.restoreActiveWindowBackgroundTabs(
                            selector, activity.getWindowAndroid(), delegateFactory);
                });

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    verifyTabInForegroundModel(model, mTab);
                    assertNull(model.getTabById(placeholderTabId));
                    assertTrue(mBackgroundManager.getBackgroundSessions().isEmpty());
                    assertEquals(TASK_ID, (int) mActorService.getActiveTaskIdOnTab(mTab.getId()));
                });
    }

    @Test
    @MediumTest
    public void testHomeScreen_TaskWithoutTabs_DetachesGlicPinnedTabAndRestoresOnReturn()
            throws Exception {
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        TabModel model = activity.getTabModelSelector().getModel(/* incognito= */ false);
        ThreadUtils.runOnUiThreadBlocking(() -> stubTaskWithoutTabs());

        sendChromeToHomeScreen(activity);

        int placeholderTabId =
                ThreadUtils.runOnUiThreadBlocking(() -> verifyTabDetachedForTask(model));
        String backgroundUrl = UrlUtils.encodeHtmlDataUri("<title>Detached</title>");
        ChromeTabUtils.loadUrlOnUiThread(mTab, backgroundUrl);
        CriteriaHelper.pollUiThread(
                () -> !mTab.isLoading() && backgroundUrl.equals(mTab.getUrl().getSpec()));

        ChromeApplicationTestUtils.launchChrome(ContextUtils.getApplicationContext());
        ApplicationTestUtils.waitForActivityState(activity, Stage.RESUMED);
        CriteriaHelper.pollUiThread(() -> model.indexOf(mTab) == 0);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    verifyTabInForegroundModel(model, mTab);
                    assertNull(model.getTabById(placeholderTabId));
                    assertTrue(mBackgroundManager.getBackgroundSessions().isEmpty());
                    assertEquals(backgroundUrl, mTab.getUrl().getSpec());
                });
    }

    /**
     * Verifies that tapping the task notification after Chrome was sent to the background, which
     * detaches the task's tab, brings the activity back with that tab focused and Glic invoked on
     * it with the task's conversation.
     */
    @Test
    @MediumTest
    public void testNotificationClick_ActivityStopped_FocusesRestoredTabAndInvokesGlic()
            throws Exception {
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        TabModel model = activity.getTabModelSelector().getModel(/* incognito= */ false);
        Tab otherTab =
                mActivityTestRule.loadUrlInNewTab(ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL);
        Intent intent = createNotificationIntentForTab();

        ChromeApplicationTestUtils.fireHomeScreenIntent(activity);
        ApplicationTestUtils.waitForActivityState(activity, Stage.STOPPED);
        int placeholderTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            assertEquals(2, model.getCount());
                            Tab placeholder = model.getTabAt(0);
                            assertNotNull(placeholder);
                            assertNotEquals(mTab.getId(), placeholder.getId());
                            assertNotEquals(otherTab.getId(), placeholder.getId());
                            assertEquals(TabModel.INVALID_TAB_INDEX, model.indexOf(mTab));
                            assertTrue(mTab.getIsOffscreenRenderingSupplier().get());
                            assertEquals(1, mBackgroundManager.getBackgroundSessions().size());
                            return placeholder.getId();
                        });

        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        ContextUtils.getApplicationContext().startActivity(intent);

        ApplicationTestUtils.waitForActivityState(activity, Stage.RESUMED);
        CriteriaHelper.pollUiThread(
                () -> activity.getActivityTab() == mTab && model.indexOf(mTab) == 0);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(2, model.getCount());
                    assertEquals(mTab, model.getTabAt(0));
                    assertEquals(mTab, model.getTabById(mTab.getId()));
                    assertEquals(otherTab, model.getTabAt(1));
                    assertNull(model.getTabById(placeholderTabId));
                    assertFalse(mTab.getIsOffscreenRenderingSupplier().get());
                });
        verifyGlicInvokedOnceOnTaskTab();
    }

    /**
     * Verifies that when background actuation is disabled, tabs are not detached to background
     * sessions upon background transitions.
     */
    @Test
    @MediumTest
    @DisableFeatures({ChromeFeatureList.GLIC_BACKGROUND_ACTUATION})
    public void testBackgroundActuation_FeatureDisabled_DoesNotDetachTabs() throws Exception {
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        TabModelSelector selector = activity.getTabModelSelector();
        TabModel model = selector.getModel(/* incognito= */ false);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    verifyTabInForegroundModel(model, mTab);
                    assertFalse(ActorUtils.isBackgroundActuationEnabled());
                });

        // When background actuation is disabled, tab remains attached to the model.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    verifyTabInForegroundModel(model, mTab);
                    assertTrue(mBackgroundManager.getBackgroundSessions().isEmpty());
                });
    }

    /**
     * Verifies that when Chrome undergoes a cold startup (session restore) while an actuated tab in
     * a tab group was in the background pool, cold restoration restores the tab with its original
     * tab ID, transfers group properties, removes the placeholder, and ensures no duplicate tabs
     * are created.
     */
    @Test
    @MediumTest
    public void testChromeToBackground_ColdStartup_RestoredCorrectly() throws Exception {
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        TabModelSelector selector = activity.getTabModelSelector();
        TabModel model = selector.getModel(/* incognito= */ false);

        TabGroupId tabGroupId = TabGroupId.generateNew();

        // Set up tab inside a tab group.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    model.createTabGroupForTabGroupSync(
                            Collections.singletonList(mTab), tabGroupId);
                    assertEquals(tabGroupId, mTab.getTabGroupId());
                    verifyTabInForegroundModel(model, mTab);
                    assertEquals(mTab, TabModelUtils.getCurrentTab(model));
                });

        // 1. Transition active task to background (placeholder inherits tab group).
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mController.transitionActiveTasksToBackground(selector);
                });

        int placeholderTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            assertEquals(1, model.getCount());
                            Tab placeholder = model.getTabAt(0);
                            assertNotNull(placeholder);
                            assertEquals(placeholder, TabModelUtils.getCurrentTab(model));
                            assertEquals(tabGroupId, placeholder.getTabGroupId());
                            return placeholder.getId();
                        });

        // 2. Verify Background Tab was ingested into BackgroundTabPool.
        int originalTabId = mTab.getId();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    BackgroundTabPool pool = BackgroundTabRestorationHelper.acquirePool(selector);
                    assertNotNull(pool);
                    assertTrue(pool.getAllPlaceholderTabIds().contains(placeholderTabId));
                });

        // 3. Simulate Cold Startup / Session Restoration via BackgroundTabRestorationHelper.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ActorTabStateHelper.listenAndSelectTabOnAdded(
                            selector,
                            activity.getLayoutManager(),
                            originalTabId,
                            /* onTabSelected= */ null,
                            /* routingSource= */ ActorForegroundServiceController.ActorRoutingSource
                                    .NOTIFICATION);

                    TabState placeholderTabState = new TabState();
                    placeholderTabState.tabGroupId = tabGroupId;

                    Tab restoredTab =
                            BackgroundTabRestorationHelper.maybeRestoreBackgroundTab(
                                    TabOrchestratorType.TABBED,
                                    selector,
                                    placeholderTabId,
                                    /* index= */ 0,
                                    placeholderTabState,
                                    /* isAuthoritativeStore= */ true);
                    assertNotNull(restoredTab);

                    // Verify model state after cold restore:
                    // - Exactly 1 tab exists (no duplicate placeholder tab)
                    // - Tab ID is originalTabId (NOT placeholderTabId)
                    // - Placeholder tab is removed
                    // - Tab is set at index 0 and selected as current tab via
                    // listenAndSelectTabOnAdded
                    // - Offscreen rendering is stopped
                    assertEquals(1, model.getCount());
                    Tab currentTab = model.getTabAt(0);
                    assertNotNull(currentTab);
                    assertEquals(originalTabId, currentTab.getId());
                    assertNotEquals(placeholderTabId, currentTab.getId());
                    assertNull(model.getTabById(placeholderTabId));
                    assertFalse(restoredTab.getIsOffscreenRenderingSupplier().get());
                    assertEquals(currentTab, TabModelUtils.getCurrentTab(model));
                });
    }

    /**
     * Verifies that when Chrome undergoes a cold startup while a pinned background tab was in the
     * pool, cold restoration restores the tab with its original tab ID, transfers pinned state,
     * removes the placeholder, and ensures no duplicate tabs are created.
     */
    @Test
    @MediumTest
    public void testChromeToBackground_ColdStartup_PinnedTab_RestoredCorrectly() throws Exception {
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        TabModelSelector selector = activity.getTabModelSelector();
        TabModel model = selector.getModel(/* incognito= */ false);

        // Set up tab as pinned.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    model.pinTab(mTab.getId(), /* showUngroupDialog= */ false);
                    assertTrue(mTab.getIsPinned());
                    verifyTabInForegroundModel(model, mTab);
                });

        // 1. Transition active task to background (placeholder inherits pinned state).
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mController.transitionActiveTasksToBackground(selector);
                });

        int placeholderTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            assertEquals(1, model.getCount());
                            Tab placeholder = model.getTabAt(0);
                            assertNotNull(placeholder);
                            assertTrue(placeholder.getIsPinned());
                            return placeholder.getId();
                        });

        int originalTabId = mTab.getId();

        // 2. Simulate Cold Startup / Session Restoration via BackgroundTabRestorationHelper.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabState placeholderTabState = new TabState();
                    placeholderTabState.isPinned = true;

                    Tab restoredTab =
                            BackgroundTabRestorationHelper.maybeRestoreBackgroundTab(
                                    TabOrchestratorType.TABBED,
                                    selector,
                                    placeholderTabId,
                                    /* index= */ 0,
                                    placeholderTabState,
                                    /* isAuthoritativeStore= */ true);
                    assertNotNull(restoredTab);

                    assertEquals(1, model.getCount());
                    Tab currentTab = model.getTabAt(0);
                    assertNotNull(currentTab);
                    assertEquals(originalTabId, currentTab.getId());
                    assertNull(model.getTabById(placeholderTabId));
                    assertFalse(restoredTab.getIsOffscreenRenderingSupplier().get());
                });
    }

    private void restoreIntoSimulatedNewWindow(int windowId, Profile profile) {
        TabModel mockNewModel = mock(TabModel.class);
        TabModelSelector mockNewSelector = mock(TabModelSelector.class);
        TabCreatorManager mockCreatorManager = mock(TabCreatorManager.class);
        TabCreator mockTabCreator = mock(TabCreator.class);
        TabDelegateFactory mockDelegateFactory = mock(TabDelegateFactory.class);
        lenient()
                .when(mockDelegateFactory.createWebContentsDelegate(any()))
                .thenReturn(mock(TabWebContentsDelegateAndroid.class));
        lenient()
                .when(mockDelegateFactory.createContextMenuPopulatorFactory(any()))
                .thenReturn(mock(ContextMenuPopulatorFactory.class));
        mSimulatedNewWindow =
                new WindowAndroid(
                        ContextUtils.getApplicationContext(),
                        /* occlusionTrackingAllowed= */ false);

        TabWindowManager mockWindowManager = mock(TabWindowManager.class);
        lenient()
                .when(mockWindowManager.getWindowIdForSelector(mockNewSelector))
                .thenReturn(windowId);
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mockWindowManager);

        lenient().when(mockNewModel.getProfile()).thenReturn(profile);
        lenient().when(mockNewSelector.getModel(false)).thenReturn(mockNewModel);
        lenient().when(mockNewSelector.getTabCreatorManager()).thenReturn(mockCreatorManager);
        lenient().when(mockCreatorManager.getTabCreator(false)).thenReturn(mockTabCreator);
        lenient()
                .when(mockTabCreator.createDefaultTabDelegateFactory())
                .thenReturn(mockDelegateFactory);
        lenient().when(mockNewModel.indexOf(mTab)).thenReturn(TabModel.INVALID_TAB_INDEX);

        mController.restoreActiveWindowBackgroundTabs(
                mockNewSelector, mSimulatedNewWindow, mockDelegateFactory);
    }

    private Intent createNotificationIntentForTab() {
        return ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mController.createTrustedBringTabToFrontIntent(
                                TASK_ID,
                                mTab.getId(),
                                GLIC_CONVERSATION_ID,
                                ActorTaskState.ACTING,
                                ActorForegroundServiceController.ActorRoutingSource.NOTIFICATION));
    }

    /**
     * Verifies that Glic opens on the task's tab exactly once, never on the placeholder that
     * replaced it.
     */
    private void verifyGlicInvokedOnceOnTaskTab() {
        verify(mGlicKeyedService, timeout(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL))
                .invokeWithConversation(eq(mTab), eq(GLIC_CONVERSATION_ID), anyInt());
        verify(mGlicKeyedService).invokeWithConversation(any(), any(), anyInt());
    }

    private void stubTaskWithoutTabs() {
        when(mActorTask.getState()).thenReturn(ActorTaskState.CREATED);
        when(mActorTask.getTabs()).thenReturn(Collections.emptySet());
        when(mActorTask.getGlicPinnedTabs()).thenReturn(Set.of(mTab.getId()));
        when(mActorTask.getLastActedTabs()).thenReturn(Collections.emptySet());
        when(mActorTask.isActingOnTab(mTab.getId())).thenReturn(false);
        when(mActorTask.getLastActuatedTabId()).thenReturn(Tab.INVALID_TAB_ID);
        when(mActorService.getActiveTaskIdOnTab(mTab.getId())).thenReturn(null);
        when(mActorService.getActiveTaskIdOnTab(mTab.getId(), false)).thenReturn(null);
        when(mActorService.getActiveTaskIdOnTab(mTab.getId(), true)).thenReturn(null);
    }

    private static void sendChromeToHomeScreen(ChromeTabbedActivity activity) {
        ChromeApplicationTestUtils.fireHomeScreenIntent(activity);
        ApplicationTestUtils.waitForActivityState(activity, Stage.STOPPED);
    }

    private int verifyTabDetachedForTask(TabModel model) {
        int placeholderTabId = verifyTabTransitionedToBackground(model, mTab);
        assertEquals(TASK_ID, (int) mBackgroundManager.getBackgroundSessions().get(0).getTaskId());
        return placeholderTabId;
    }

    private void verifyTabInForegroundModel(TabModel model, Tab expectedTab) {
        assertEquals(1, model.getCount());
        assertEquals(expectedTab, model.getTabAt(0));
        assertEquals(expectedTab, model.getTabById(expectedTab.getId()));
        assertFalse(expectedTab.getIsOffscreenRenderingSupplier().get());
    }

    private int verifyTabTransitionedToBackground(TabModel model, Tab originalTab) {
        assertEquals(1, model.getCount());
        Tab placeholder = model.getTabAt(0);
        assertNotNull(placeholder);
        assertNotEquals(originalTab.getId(), placeholder.getId());
        assertEquals(TabModel.INVALID_TAB_INDEX, model.indexOf(originalTab));
        assertTrue(originalTab.getIsOffscreenRenderingSupplier().get());
        assertEquals(1, mBackgroundManager.getBackgroundSessions().size());
        return placeholder.getId();
    }
}
