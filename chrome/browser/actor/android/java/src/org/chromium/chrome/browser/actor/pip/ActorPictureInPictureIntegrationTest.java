// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor.pip;

import static org.hamcrest.Matchers.is;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.util.Size;

import androidx.core.pip.PictureInPictureDelegate;
import androidx.lifecycle.Lifecycle;
import androidx.test.filters.MediumTest;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.browser.actor.ActorKeyedService;
import org.chromium.chrome.browser.actor.ActorKeyedServiceFactory;
import org.chromium.chrome.browser.actor.ActorMetrics;
import org.chromium.chrome.browser.actor.ActorTask;
import org.chromium.chrome.browser.actor.ActorTaskState;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.offscreen_rendering.OffscreenRenderingManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.util.ChromeApplicationTestUtils;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.WindowAndroid;

import java.util.Collections;

/**
 * Integration tests for {@link ActorPictureInPictureController} and {@link
 * OffscreenRenderingManager}.
 */
@RunWith(ChromeJUnit4ClassRunner.class)
@Restriction(DeviceFormFactor.PHONE_OR_TABLET)
@DisableIf.Device(DeviceFormFactor.DESKTOP)
@DoNotBatch(reason = "Tests PiP transitions which involve activity level state.")
// Actor PiP is only used when background actuation is unavailable.
@DisableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
public class ActorPictureInPictureIntegrationTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Mock private ActorKeyedService mActorService;
    @Mock private ActorTask mActorTask;

    private ActorPictureInPictureController mController;
    private Tab mTab;

    @Before
    public void setUp() throws Exception {
        GlicEnabling.setEnabledForTesting(true);
        ActorKeyedServiceFactory.setForTesting(mActorService);
        mTab = mActivityTestRule.startOnBlankPage().getTab();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Profile profile = mActivityTestRule.getProfile(/* incognito= */ false);

                    when(mActorTask.getState()).thenReturn(ActorTaskState.ACTING);
                    when(mActorTask.getTabs()).thenReturn(Collections.singleton(mTab.getId()));
                    when(mActorTask.getLastActuatedTabId()).thenReturn(mTab.getId());
                    when(mActorService.getActiveTasks())
                            .thenReturn(Collections.singletonList(mActorTask));
                    when(mActorService.getCurrentActiveTask()).thenReturn(mActorTask);
                    when(mActorService.getActiveTasksCount()).thenReturn(1);

                    mController =
                            new ActorPictureInPictureController(
                                    mActivityTestRule.getActivity(),
                                    () -> profile,
                                    () ->
                                            mActivityTestRule
                                                    .getActivity()
                                                    .findViewById(android.R.id.content),
                                    () -> mActivityTestRule.getActivity().getTabModelSelector(),
                                    () -> {},
                                    (glic) -> {},
                                    new Size(1080, 1920),
                                    (inPip) -> {},
                                    Runnable::run);
                });
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    if (mController != null) {
                        mController.destroy();
                    }
                    OffscreenRenderingManager.getInstance().resetForTesting();
                });
    }

    @Test
    @MediumTest
    public void testOffscreenRenderingTransition() throws Exception {
        WebContents webContents = mTab.getWebContents();
        WindowAndroid originalWindow = webContents.getTopLevelNativeWindow();
        assertNotNull(originalWindow);
        assertFalse(mTab.getIsOffscreenRenderingSupplier().get());

        // Simulate entering PiP.
        // In a real scenario, this is triggered by onPictureInPictureModeChanged,
        // but we can invoke the internal logic directly for the integration test.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mController.onPictureInPictureEvent(
                                PictureInPictureDelegate.Event.ENTERED, /* newConfig= */ null));

        // Verify offscreen rendering is active.
        assertTrue(mTab.getIsOffscreenRenderingSupplier().get());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    WindowAndroid offscreenWindow = webContents.getTopLevelNativeWindow();
                    assertNotNull(offscreenWindow);
                    assertTrue(offscreenWindow != originalWindow);
                });

        // Simulate exiting PiP.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mController.onPictureInPictureEvent(
                                PictureInPictureDelegate.Event.EXITED, /* newConfig= */ null));

        // Verify restoration.
        assertFalse(mTab.getIsOffscreenRenderingSupplier().get());
        ThreadUtils.runOnUiThreadBlocking(
                () -> assertEquals(originalWindow, webContents.getTopLevelNativeWindow()));
    }

    @Test
    @MediumTest
    public void testActorTaskPausedWhenPipClosed() throws Exception {
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mController.onPictureInPictureEvent(
                                PictureInPictureDelegate.Event.ENTERED, /* newConfig= */ null));
        assertTrue(mTab.getIsOffscreenRenderingSupplier().get());

        HistogramWatcher exitReasonWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Actor.Pip.ExitReason", ActorMetrics.ActorPipExitReason.CLOSE);

        // PiP events are driven directly, so keep the framework from entering real PiP when
        // leaving to the home screen. Home then stops the activity, as closing the PiP window does,
        // before PiP exits.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    when(mActorService.getActiveTasksCount()).thenReturn(0);
                    mController.updatePipState();
                });
        ChromeApplicationTestUtils.fireHomeScreenIntent(mActivityTestRule.getActivity());
        CriteriaHelper.pollUiThread(
                () ->
                        Criteria.checkThat(
                                mActivityTestRule.getActivity().getLifecycle().getCurrentState(),
                                is(Lifecycle.State.CREATED)));
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mController.onPictureInPictureEvent(
                                PictureInPictureDelegate.Event.EXITED, /* newConfig= */ null));

        exitReasonWatcher.pollInstrumentationThreadUntilSatisfied();
        assertFalse(mTab.getIsOffscreenRenderingSupplier().get());
        verify(mActorTask).pause();
    }
}
