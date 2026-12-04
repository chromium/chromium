// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.features.branding;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.customtabs.features.branding.BrandingController.BRANDING_CADENCE_MS;
import static org.chromium.chrome.browser.customtabs.features.branding.BrandingController.MAX_BLANK_TOOLBAR_TIMEOUT_MS;

import android.app.Activity;
import android.content.Context;
import android.os.SystemClock;
import android.widget.TextView;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowSystemClock;
import org.robolectric.shadows.ShadowToast;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.FakeTimeTestRule;
import org.chromium.base.TimeUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.chrome.browser.customtabs.features.branding.proto.AccountMismatchData.CloseType;
import org.chromium.ui.widget.Toast;
import org.chromium.ui.widget.ToastManager;

import java.util.concurrent.TimeUnit;

/** Unit test for {@link BrandingController} and {@link SharedPreferencesBrandingTimeStorage}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(shadows = {ShadowSystemClock.class, ShadowToast.class})
public class BrandingControllerUnitTest {
    @Rule public MockitoRule mTestRule = MockitoJUnit.rule();
    @Rule public FakeTimeTestRule mFakeTimeTestRule = new FakeTimeTestRule();

    @Mock ToolbarBrandingDelegate mToolbarBrandingDelegate;
    @Mock MismatchNotificationChecker mMismatchNotificationChecker;
    @Captor ArgumentCaptor<Callback<MismatchNotificationData>> mCloseCallbackCaptor;
    private BrandingController mBrandingController;
    private boolean mIsControllerDestroyed;
    private ActivityController<Activity> mActivityController;

    @Before
    public void setup() {
        SystemClock.setCurrentTimeMillis(TimeUtils.currentTimeMillis());
    }

    @After
    public void tearDown() {
        destroyActiveControllerIfNeeded();
        mBrandingController = null;
        if (mActivityController != null) {
            if (!mActivityController.get().isDestroyed()) {
                mActivityController.destroy();
            }
            mActivityController = null;
        }
        mFakeTimeTestRule.resetTimes();
        SharedPreferencesBrandingTimeStorage.getInstance().resetSharedPrefForTesting();
        ShadowSystemClock.reset();
        ShadowToast.reset();
        ToastManager.resetForTesting();
    }

    @Test
    public void testBrandingWorkflow_FirstTime() {
        new BrandingCheckTester()
                .newBrandingController()
                .assertBrandingDecisionMade(null)
                .idleMainLooper() // Finish branding checker
                .assertBrandingDecisionMade(BrandingDecision.TOAST)
                .assertShownEmptyLocationBar(false)
                .onToolbarInitialized()
                .assertShownEmptyLocationBar(true)
                .assertShownBrandingLocationBar(false)
                .assertShownRegularLocationBar(true);
    }

    @Test
    public void testBrandingWorkflow_EmptyToolbarWithinCadence() {
        new BrandingCheckTester()
                .newBrandingController()
                .idleMainLooper() // Finish branding checker.
                .onToolbarInitialized()
                .assertShownToastBranding(true)
                .assertShownBrandingLocationBar(false)
                .assertShownRegularLocationBar(true)
                // Start 2nd branding immediately.
                .newBrandingController()
                .idleMainLooper()
                .assertBrandingDecisionMade(BrandingDecision.NONE)
                .onToolbarInitialized()
                .assertShownToastBranding(false)
                .assertShownEmptyLocationBar(true)
                .assertShownBrandingLocationBar(false)
                .assertShownRegularLocationBar(true);
    }

    @Test
    public void testBrandingWorkflow_MismatchPrecedenceOverBranding() {
        new BrandingCheckTester()
                .newBrandingController()
                .setMaybeShowMismatchNotification(true)
                .idleMainLooper()
                .onToolbarInitialized()
                // Mismatch notification overwrites the decision and gets shown instead.
                .assertBrandingDecisionMade(BrandingDecision.MIM)
                .invokeMimCloseCallback()
                .idleMainLooper()
                .assertLastShowTimeGlobalUpdated()
                .assertMimDataUpdated()
                .assertShownToastBranding(false)
                .advanceMills(BRANDING_CADENCE_MS + 1)
                .newBrandingController()
                .setMaybeShowMismatchNotification(false)
                .idleMainLooper()
                .onToolbarInitialized()
                // The branding decision is respected if mismatch notification doesn't show.
                .assertBrandingDecisionMade(BrandingDecision.TOOLBAR)
                .assertShownBrandingLocationBar(true);
    }

    @Test
    public void testBrandingWorkflow_ShowToolbarBranding() {
        new BrandingCheckTester()
                .newBrandingController()
                .idleMainLooper() // Finish branding checker.
                .assertBrandingDecisionMade(BrandingDecision.TOAST)
                .onToolbarInitialized()
                .assertShownToastBranding(true)
                .assertShownRegularLocationBar(true)
                // Start 2nd branding with delay.
                .advanceMills(BRANDING_CADENCE_MS + 1)
                .newBrandingController()
                .idleMainLooper() // Finish branding checker.
                .assertBrandingDecisionMade(BrandingDecision.TOOLBAR)
                .onToolbarInitialized()
                .assertShownBrandingLocationBar(true)
                .assertShownToastBranding(false)
                .advanceMills(BrandingController.TOTAL_BRANDING_DELAY_MS + 1)
                .idleMainLooper() // Finish toolbar branding
                .assertShownRegularLocationBar(true);
    }

    @Test
    public void testBrandingWorkflow_CheckDoneLaterThanToolbar() {
        new BrandingCheckTester()
                .newBrandingController()
                .onToolbarInitialized()
                .assertShownEmptyLocationBar(true)
                .assertBrandingDecisionMade(null)
                .assertShownBrandingLocationBar(false)
                .advanceMills(300)
                .idleMainLooper() // Finish branding checker.
                .assertBrandingDecisionMade(BrandingDecision.TOAST)
                .assertShownToastBranding(true)
                .assertShownRegularLocationBar(true);
    }

    @Test
    public void testBrandingWorkflow_CheckerTimeout() {
        new BrandingCheckTester()
                .newBrandingController()
                .onToolbarInitialized()
                .idleMainLooper()
                .assertBrandingDecisionMade(BrandingDecision.TOAST)
                .assertShownToastBranding(true)
                .newBrandingController()
                .onToolbarInitialized()
                .advanceMills(MAX_BLANK_TOOLBAR_TIMEOUT_MS)
                .idleMainLooper() // Branding checker is finished, but timed out comes first.
                .assertBrandingDecisionMade(BrandingDecision.TOAST)
                .assertShownRegularLocationBar(true);

        // BrandingController.TOTAL_BRANDING_DELAY_MS - MAX_BLANK_TOOLBAR_TIMEOUT_MS = 1300
        assertEquals(
                "Toast duration is different.",
                Toast.LENGTH_LONG,
                ShadowToast.getLatestToast().getDuration());
    }

    @Test
    public void testBrandingWorkflow_AuthTab() {
        new BrandingCheckTester()
                .newAuthTabBrandingController()
                .onToolbarInitialized()
                .idleMainLooper()
                .assertBrandingDecisionMade(BrandingDecision.TOAST)
                .assertShownToastBranding(true)
                .newAuthTabBrandingController()
                .idleMainLooper()
                .assertBrandingDecisionMade(BrandingDecision.TOAST)
                .onToolbarInitialized()
                .assertShownToastBranding(true);
    }

    @Test
    public void testDestroy() {
        // Inspired by https://crbug.com/40864262. Make sure callback are canceled once the branding
        // controller is destroyed.
        new BrandingCheckTester()
                .newBrandingController()
                .onToolbarInitialized()
                .destroyController()
                .idleMainLooper() // Finish Branding checker.
                // No toolbar update / branding toast should be shown.
                .assertShownBrandingLocationBar(false)
                .assertShownRegularLocationBar(false)
                .assertShownToastBranding(false);
    }

    @Test
    public void testDestroyed_ToolbarInitAfterDestroyed() {
        new BrandingCheckTester()
                .newBrandingController()
                .destroyController()
                .idleMainLooper() // Finish Branding checker
                .onToolbarInitialized()
                .assertShownBrandingLocationBar(false)
                .assertShownRegularLocationBar(false)
                .assertShownToastBranding(false);
    }

    @Test
    public void testDestroyed_ToastCanceled() {
        BrandingCheckTester tester =
                new BrandingCheckTester()
                        .newBrandingController()
                        .onToolbarInitialized()
                        .idleMainLooper() // Finish Branding checker.
                        .assertShownToastBranding(true);

        ShadowToast shadowToast = Shadows.shadowOf(ShadowToast.getLatestToast());
        assertFalse(
                "Toast should not be canceled before controller destroyed.",
                shadowToast.isCancelled());

        tester.destroyController();
        assertTrue(
                "Toast should be canceled when controller destroyed.", shadowToast.isCancelled());
    }

    @Test
    public void testToastCanceledAfterTimeout_DoesNotDoubleCancelQueuedToast() {
        Context context = ContextUtils.getApplicationContext();
        BrandingCheckTester tester =
                new BrandingCheckTester()
                        .newBrandingController()
                        .onToolbarInitialized()
                        .idleMainLooper()
                        .assertShownToastBranding(true);

        ShadowToast brandingShadowToast = Shadows.shadowOf(ShadowToast.getLatestToast());
        assertFalse(
                "Branding toast should not be canceled before timeout.",
                brandingShadowToast.isCancelled());

        tester.advanceMills(BrandingController.TOTAL_BRANDING_DELAY_MS).idleMainLooper();
        assertTrue(
                "Branding toast should be canceled after timeout.",
                brandingShadowToast.isCancelled());

        // Flush ToastManager's 500ms inter-toast cooldown on pre-R before showing new toasts.
        tester.advanceMills(600).idleMainLooper();
        ShadowToast.reset();

        // Show an active text toast first so the custom-view toast (text == null) is queued in
        // ToastManager, where a duplicate cancel of the branding toast (also text == null) would
        // erroneously remove it via TextUtils.equals(null, null).
        Toast activeToast = Toast.makeText(context, "Active toast", Toast.LENGTH_LONG);
        activeToast.show();
        assertEquals(1, ShadowToast.shownToastCount());

        TextView queuedView = new TextView(context);
        queuedView.setText("Queued custom toast");
        Toast queuedCustomToast = new Toast(context, queuedView);
        queuedCustomToast.show();
        assertEquals(1, ShadowToast.shownToastCount());

        tester.destroyController();

        // Cancel the active toast (which synchronously clears ToastManager's current toast on all
        // SDK levels) and request a probe toast to trigger showNextToast() on both SDK 29 and 37.
        activeToast.cancel();
        Toast.makeText(context, "Probe toast", Toast.LENGTH_SHORT).show();

        assertEquals(
                "Queued custom toast should be shown next rather than dropped.",
                2,
                ShadowToast.shownToastCount());
        assertEquals(queuedView, ShadowToast.getLatestToast().getView());
        assertFalse(Shadows.shadowOf(ShadowToast.getLatestToast()).isCancelled());
    }

    @Test
    public void testShowToastBranding_ExpiredDurationDropped() {
        new BrandingCheckTester()
                .newBrandingController()
                .onToolbarInitialized()
                .advanceMills(BrandingController.TOTAL_BRANDING_DELAY_MS)
                .idleMainLooper()
                .assertBrandingDecisionMade(BrandingDecision.TOAST)
                .assertShownRegularLocationBar(true)
                .assertShownToastBranding(false);
    }

    @Test
    public void testActivity_ColdStartDefersUntilResumedAndFocused() {
        ActivityController<Activity> controller = createActivityController().create();
        BrandingCheckTester tester =
                new BrandingCheckTester()
                        .newBrandingController(controller.get())
                        .onToolbarInitialized()
                        .idleMainLooper()
                        .assertShownRegularLocationBar(true)
                        .assertShownToastBranding(false);

        controller.start();
        tester.assertShownToastBranding(false);

        // Resumed before initial window focus attaches still defers the toast.
        tester.advanceMills(200);
        controller.resume();
        tester.assertShownToastBranding(false);

        controller.visible().windowFocusChanged(true);
        tester.assertShownToastBranding(true);

        ShadowToast shadowToast = Shadows.shadowOf(ShadowToast.getLatestToast());
        assertFalse(shadowToast.isCancelled());

        tester.advanceMills(BrandingController.TOTAL_BRANDING_DELAY_MS - 1).idleMainLooper();
        assertFalse(
                "Toast should remain active for the full branding duration after focus.",
                shadowToast.isCancelled());

        tester.advanceMills(1).idleMainLooper();
        assertTrue(
                "Toast should be canceled once branding duration elapses.",
                shadowToast.isCancelled());
    }

    @Test
    public void testActivity_ColdStartSlowResumePreservesToastDuration() {
        ActivityController<Activity> controller = createActivityController().create();
        BrandingCheckTester tester =
                new BrandingCheckTester()
                        .newBrandingController(controller.get())
                        .onToolbarInitialized()
                        .idleMainLooper()
                        .assertShownToastBranding(false);

        // Cold-start latency between onCreate and onResume must not drop the branding disclosure.
        tester.advanceMills(BrandingController.TOTAL_BRANDING_DELAY_MS + 500);
        controller.start().resume().visible().windowFocusChanged(true);
        tester.assertShownToastBranding(true);

        ShadowToast shadowToast = Shadows.shadowOf(ShadowToast.getLatestToast());
        assertFalse(shadowToast.isCancelled());

        tester.advanceMills(BrandingController.TOTAL_BRANDING_DELAY_MS).idleMainLooper();
        assertTrue(
                "Toast should still be canceled after its branding duration elapses.",
                shadowToast.isCancelled());
    }

    @Test
    public void testBackToBackAuthTabWithinCooldown_SecondToastStillCanceled() {
        BrandingCheckTester tester =
                new BrandingCheckTester()
                        .newAuthTabBrandingController()
                        .onToolbarInitialized()
                        .idleMainLooper()
                        .assertShownToastBranding(true);

        ShadowToast firstShadowToast = Shadows.shadowOf(ShadowToast.getLatestToast());
        assertFalse(firstShadowToast.isCancelled());

        // AuthTab #1 finishes and cancels its toast, triggering ToastManager's 500ms cooldown.
        mBrandingController.suppressToast();
        assertTrue(firstShadowToast.isCancelled());

        // AuthTab #2 launches within the 500ms cooldown window and shows a second toast.
        tester.advanceMills(100)
                .newAuthTabBrandingController()
                .onToolbarInitialized()
                .idleMainLooper()
                .assertShownToastBranding(true);

        ShadowToast secondShadowToast = Shadows.shadowOf(ShadowToast.getLatestToast());
        assertFalse(secondShadowToast.isCancelled());

        // Letting AuthTab #1's 500ms cooldown fire must not clobber ToastManager.mToast.
        tester.advanceMills(600).idleMainLooper();
        assertFalse(
                "Second toast should remain active before its branding timeout.",
                secondShadowToast.isCancelled());

        mBrandingController.suppressToast();
        assertTrue(
                "Second toast must still be cancelable after prior cooldown expires.",
                secondShadowToast.isCancelled());
    }

    @Test
    public void testActivity_PausedWhileShowing_CancelsToast() {
        ActivityController<Activity> controller =
                createActivityController().create().start().resume().visible();
        controller.windowFocusChanged(true);
        BrandingCheckTester tester =
                new BrandingCheckTester()
                        .newBrandingController(controller.get())
                        .onToolbarInitialized()
                        .idleMainLooper()
                        .assertShownToastBranding(true);

        ShadowToast shadowToast = Shadows.shadowOf(ShadowToast.getLatestToast());
        assertFalse(shadowToast.isCancelled());

        controller.pause();
        assertTrue("Toast should be canceled immediately on pause.", shadowToast.isCancelled());

        ShadowToast.reset();
        controller.resume();
        tester.idleMainLooper().assertShownToastBranding(false);
    }

    @Test
    public void testActivity_PausedBeforeCheckCompletes_DropsAndDoesNotResurrect() {
        ActivityController<Activity> controller =
                createActivityController().create().start().resume().visible();
        controller.windowFocusChanged(true);
        BrandingCheckTester tester =
                new BrandingCheckTester()
                        .newBrandingController(controller.get())
                        .onToolbarInitialized();

        controller.pause();
        tester.idleMainLooper().assertShownRegularLocationBar(true).assertShownToastBranding(false);

        controller.resume();
        tester.idleMainLooper().assertShownToastBranding(false);
    }

    @Test
    public void testActivity_PausedBeforeResumedAfterDefer_DropsPendingToast() {
        ActivityController<Activity> controller = createActivityController().create();
        BrandingCheckTester tester =
                new BrandingCheckTester()
                        .newBrandingController(controller.get())
                        .onToolbarInitialized()
                        .idleMainLooper()
                        .assertShownToastBranding(false);

        controller.start();
        ApplicationStatus.onStateChangeForTesting(controller.get(), ActivityState.PAUSED);
        controller.resume().visible().windowFocusChanged(true);
        tester.idleMainLooper().assertShownToastBranding(false);
    }

    @Test
    public void testActivity_FinishingBeforeShow_DropsToast() {
        ActivityController<Activity> controller =
                createActivityController().create().start().resume().visible();
        controller.windowFocusChanged(true);
        controller.get().finish();

        new BrandingCheckTester()
                .newBrandingController(controller.get())
                .onToolbarInitialized()
                .idleMainLooper()
                .assertShownRegularLocationBar(true)
                .assertShownToastBranding(false);
    }

    @Test
    public void testSuppressToast_CancelsActiveAndBlocksDeferred() {
        ActivityController<Activity> activeController =
                createActivityController().create().start().resume().visible();
        activeController.windowFocusChanged(true);
        BrandingCheckTester tester =
                new BrandingCheckTester()
                        .newBrandingController(activeController.get())
                        .onToolbarInitialized()
                        .idleMainLooper()
                        .assertShownToastBranding(true);

        ShadowToast shadowToast = Shadows.shadowOf(ShadowToast.getLatestToast());
        assertFalse(shadowToast.isCancelled());

        mBrandingController.suppressToast();
        assertTrue(
                "Active toast should be canceled on suppressToast().", shadowToast.isCancelled());

        SharedPreferencesBrandingTimeStorage.getInstance().resetSharedPrefForTesting();
        ActivityController<Activity> deferredController = createActivityController().create();
        tester.newBrandingController(deferredController.get())
                .onToolbarInitialized()
                .idleMainLooper()
                .assertShownToastBranding(false);

        mBrandingController.suppressToast();
        deferredController.start().resume().visible().windowFocusChanged(true);
        tester.idleMainLooper().assertShownToastBranding(false);
    }

    @Test
    public void testWindowFocus_UnfocusedLaunchDefersAndFocusLossCancels() {
        // Unfocused launch (e.g. split-screen / multi-window without window focus) must not show
        // a toast until focus is gained.
        ActivityController<Activity> unfocusedLaunch =
                createActivityController().create().start().resume();
        Shadows.shadowOf(unfocusedLaunch.get()).setInMultiWindowMode(true);
        BrandingCheckTester tester =
                new BrandingCheckTester()
                        .newBrandingController(unfocusedLaunch.get())
                        .onToolbarInitialized()
                        .idleMainLooper()
                        .assertShownRegularLocationBar(true)
                        .assertShownToastBranding(false);

        unfocusedLaunch.visible().windowFocusChanged(true);
        tester.assertShownToastBranding(true);

        // Single-window focus loss (e.g. overlay or PCCT background tap) cancels active toast.
        SharedPreferencesBrandingTimeStorage.getInstance().resetSharedPrefForTesting();
        ActivityController<Activity> singleWindowController =
                createActivityController().create().start().resume().visible();
        singleWindowController.windowFocusChanged(true);
        tester.newBrandingController(singleWindowController.get())
                .onToolbarInitialized()
                .idleMainLooper()
                .assertShownToastBranding(true);

        ShadowToast singleWindowToast = Shadows.shadowOf(ShadowToast.getLatestToast());
        assertFalse(singleWindowToast.isCancelled());
        singleWindowController.windowFocusChanged(false);
        assertTrue(
                "Single-window focus loss should cancel active branding toast.",
                singleWindowToast.isCancelled());

        // Regaining focus after an active toast was canceled must not re-show it.
        ShadowToast.reset();
        singleWindowController.windowFocusChanged(true);
        tester.idleMainLooper().assertShownToastBranding(false);

        // Focus loss while deferred clears the pending toast so refocusing does not show it.
        SharedPreferencesBrandingTimeStorage.getInstance().resetSharedPrefForTesting();
        ActivityController<Activity> deferredFocusLoss = createActivityController().create();
        tester.newBrandingController(deferredFocusLoss.get())
                .onToolbarInitialized()
                .idleMainLooper()
                .assertShownToastBranding(false);

        deferredFocusLoss.start().resume().visible().windowFocusChanged(false);
        deferredFocusLoss.windowFocusChanged(true);
        tester.idleMainLooper().assertShownToastBranding(false);

        // Brief focus interruption before BrandingChecker finishes defers while unfocused and
        // still shows once focus returns.
        SharedPreferencesBrandingTimeStorage.getInstance().resetSharedPrefForTesting();
        ActivityController<Activity> transientFocusLoss =
                createActivityController().create().start().resume().visible();
        transientFocusLoss.windowFocusChanged(true);
        tester.newBrandingController(transientFocusLoss.get()).onToolbarInitialized();

        transientFocusLoss.windowFocusChanged(false);
        tester.idleMainLooper().assertShownRegularLocationBar(true).assertShownToastBranding(false);

        transientFocusLoss.windowFocusChanged(true);
        tester.assertShownToastBranding(true);
    }

    @Test
    public void testNumberOfPackageNames() {
        SharedPreferencesBrandingTimeStorage storage =
                SharedPreferencesBrandingTimeStorage.getInstance();
        storage.put("stubPackageA", 1L);
        storage.put("stubPackageB", 1L);
        storage.put("stubPackageC", 1L);
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals("3 Stub package name should be in the storage.", 3, storage.getSize());

        new BrandingCheckTester()
                .newBrandingController()
                .onToolbarInitialized()
                .idleMainLooper() // Finish Branding checker.
                .assertShownToastBranding(true);
    }

    private void destroyActiveControllerIfNeeded() {
        if (mBrandingController != null && !mIsControllerDestroyed) {
            mBrandingController.destroy();
            mIsControllerDestroyed = true;
        }
    }

    private ActivityController<Activity> createActivityController() {
        if (mActivityController != null && !mActivityController.get().isDestroyed()) {
            mActivityController.destroy();
        }
        mActivityController = Robolectric.buildActivity(Activity.class);
        mActivityController.get().setTheme(R.style.Theme_Chromium_Activity);
        return mActivityController;
    }

    class BrandingCheckTester {
        public BrandingCheckTester newBrandingController() {
            ActivityController<Activity> controller = createActivityController().setup();
            controller.windowFocusChanged(true);
            return newBrandingController(controller.get());
        }

        public BrandingCheckTester newBrandingController(Activity activity) {
            destroyActiveControllerIfNeeded();
            Context appContext = ContextUtils.getApplicationContext();
            mBrandingController =
                    new BrandingController(
                            activity,
                            "appName",
                            appContext.getPackageName(),
                            R.string.twa_running_in_chrome_template,
                            (appId) -> mMismatchNotificationChecker,
                            null);
            mIsControllerDestroyed = false;

            // Always initialize a new mock, as some tests were testing multiple branding runs.
            mToolbarBrandingDelegate = mock(ToolbarBrandingDelegate.class);
            ShadowToast.reset(); // Reset the shadow toast so the toast shown count resets.
            return this;
        }

        public BrandingCheckTester newAuthTabBrandingController() {
            destroyActiveControllerIfNeeded();
            ActivityController<Activity> controller = createActivityController().setup();
            controller.windowFocusChanged(true);
            Activity activity = controller.get();
            mBrandingController =
                    new BrandingController(
                            activity,
                            /* appId= */ null,
                            activity.getPackageName(),
                            R.string.auth_tab_secured_by_chrome_template,
                            (appId) -> null,
                            null);
            mIsControllerDestroyed = false;

            // Always initialize a new mock, as some tests were testing multiple branding runs.
            mToolbarBrandingDelegate = mock(ToolbarBrandingDelegate.class);
            ShadowToast.reset(); // Reset the shadow toast so the toast shown count resets.
            return this;
        }

        public BrandingCheckTester assertShownEmptyLocationBar(boolean shown) {
            verify(mToolbarBrandingDelegate, shown ? times(1) : never()).showEmptyLocationBar();
            return this;
        }

        public BrandingCheckTester assertShownBrandingLocationBar(boolean shown) {
            verify(mToolbarBrandingDelegate, shown ? times(1) : never()).showBrandingLocationBar();
            return this;
        }

        public BrandingCheckTester assertShownRegularLocationBar(boolean shown) {
            verify(mToolbarBrandingDelegate, shown ? times(1) : never()).showRegularToolbar();
            return this;
        }

        public BrandingCheckTester assertBrandingDecisionMade(@BrandingDecision Integer decision) {
            assertEquals(
                    "BrandingDecision is different.",
                    decision,
                    mBrandingController.getBrandingDecision());
            return this;
        }

        public BrandingCheckTester assertShownToastBranding(boolean shown) {
            assertEquals(
                    "Toast shown count does not match.",
                    shown ? 1 : 0,
                    ShadowToast.shownToastCount());
            return this;
        }

        public BrandingCheckTester assertLastShowTimeGlobalUpdated() {
            long ts = SharedPreferencesBrandingTimeStorage.getInstance().getLastShowTimeGlobal();
            assertTrue("Global last-show-time was not updated", ts >= 0);
            return this;
        }

        public BrandingCheckTester onToolbarInitialized() {
            mBrandingController.onToolbarInitialized(mToolbarBrandingDelegate);
            return this;
        }

        public BrandingCheckTester idleMainLooper() {
            RobolectricUtil.runAllBackgroundAndUi();
            return this;
        }

        public BrandingCheckTester advanceMills(long duration) {
            ShadowSystemClock.advanceBy(duration, TimeUnit.MILLISECONDS);
            mFakeTimeTestRule.advanceMillis(duration);
            return this;
        }

        public BrandingCheckTester setMaybeShowMismatchNotification(boolean show) {
            when(mMismatchNotificationChecker.maybeShow(
                            anyString(), anyLong(), any(), mCloseCallbackCaptor.capture()))
                    .thenReturn(show);
            return this;
        }

        public BrandingCheckTester invokeMimCloseCallback() {
            final String appId = "org.cities.gotham";
            final String accountId = "batman@gmail.com";
            var mimData = new MismatchNotificationData();
            var appData = new MismatchNotificationData.AppUiData();
            appData.showCount = 32;
            appData.closeType = CloseType.ACCEPTED.getNumber();
            mimData.setAppData(accountId, appId, appData);
            mCloseCallbackCaptor.getValue().onResult(mimData);
            return this;
        }

        public BrandingCheckTester assertMimDataUpdated() {
            assertNotNull(
                    "MimData should be updated",
                    SharedPreferencesBrandingTimeStorage.getInstance().getMimData());
            return this;
        }

        public BrandingCheckTester destroyController() {
            mBrandingController.destroy();
            mIsControllerDestroyed = true;
            return this;
        }
    }
}
