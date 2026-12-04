// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.site_settings;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.hamcrest.Matchers.allOf;

import android.content.DialogInterface;
import android.content.Intent;
import android.os.SystemClock;
import android.view.InputDevice;
import android.view.MotionEvent;

import androidx.appcompat.app.AlertDialog;
import androidx.test.core.app.ApplicationProvider;
import androidx.test.espresso.Espresso;
import androidx.test.espresso.assertion.ViewAssertions;
import androidx.test.filters.MediumTest;
import androidx.test.filters.SmallTest;
import androidx.test.platform.app.InstrumentationRegistry;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.RequiresRestart;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.browsing_data.BrowsingDataBridge;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.net.test.EmbeddedTestServer;

import java.util.concurrent.TimeoutException;

/** Tests for ManageSpaceActivity. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
public class ManageSpaceActivityTest {
    @Rule
    public AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    private EmbeddedTestServer mTestServer;

    @Before
    public void setUp() throws Exception {
        mTestServer =
                EmbeddedTestServer.createAndStartServer(
                        ApplicationProvider.getApplicationContext());
    }

    private ManageSpaceActivity startManageSpaceActivity() {
        Intent intent =
                new Intent(ApplicationProvider.getApplicationContext(), ManageSpaceActivity.class);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        intent.addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP);
        return (ManageSpaceActivity)
                InstrumentationRegistry.getInstrumentation().startActivitySync(intent);
    }

    public void waitForClearButtonEnabled(final ManageSpaceActivity activity) {
        CriteriaHelper.pollUiThread(
                () -> activity.getClearUnimportantButtonForTesting().isEnabled());
    }

    public Runnable getClickClearRunnable(final ManageSpaceActivity activity) {
        return new Runnable() {
            @Override
            public void run() {
                activity.onClick(activity.getClearUnimportantButtonForTesting());
            }
        };
    }

    public void waitForDialogShowing(final ManageSpaceActivity activity) {
        CriteriaHelper.pollUiThread(
                () -> {
                    AlertDialog dialog = activity.getUnimportantConfirmDialogForTesting();
                    return dialog != null && dialog.isShowing();
                });
    }

    public Runnable getPressClearRunnable(final AlertDialog dialog) {
        return new Runnable() {
            @Override
            public void run() {
                dialog.getButton(AlertDialog.BUTTON_POSITIVE).performClick();
            }
        };
    }

    @Test
    @SmallTest
    public void testLaunchActivity() {
        mActivityTestRule.startOnBlankPage();
        ApplicationTestUtils.finishActivity(startManageSpaceActivity());
    }

    @Test
    @MediumTest
    @Feature({"SiteEngagement"})
    @EnableFeatures(ChromeFeatureList.BROWSING_DATA_MODEL)
    public void testClearUnimportantOnlyWithBDM() throws Exception {
        mActivityTestRule.startOnBlankPage();
        shouldClearUnimportantDomainDataOnly();
    }

    @Test
    @MediumTest
    @Feature({"SiteEngagement"})
    @DisableFeatures(ChromeFeatureList.BROWSING_DATA_MODEL)
    public void testClearUnimportantOnlyWithoutBDM() throws Exception {
        mActivityTestRule.startOnBlankPage();
        shouldClearUnimportantDomainDataOnly();
    }

    private void shouldClearUnimportantDomainDataOnly() throws TimeoutException {
        final String cookiesUrl =
                mTestServer.getURL("/chrome/test/data/android/storage_persistance.html");
        final String serverOrigin = mTestServer.getURL("/");

        mActivityTestRule.loadUrl(cookiesUrl + "#clear");
        Assert.assertEquals(
                "false", mActivityTestRule.runJavaScriptCodeInCurrentTab("hasAllStorage()"));
        mActivityTestRule.runJavaScriptCodeInCurrentTab("setStorage()");
        Assert.assertEquals(
                "true", mActivityTestRule.runJavaScriptCodeInCurrentTab("hasAllStorage()"));
        mActivityTestRule.loadUrl("about:blank");

        // Now we set the origin as important, and check that we don't clear it.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    BrowsingDataBridge.getForProfile(mActivityTestRule.getProfile(false))
                            .markOriginAsImportantForTesting(serverOrigin);
                });

        ManageSpaceActivity manageSpaceActivity = startManageSpaceActivity();
        // Click 'clear' in the CBD screen.
        waitForClearButtonEnabled(manageSpaceActivity);
        ThreadUtils.runOnUiThreadBlocking(getClickClearRunnable(manageSpaceActivity));
        // Press 'clear' in our dialog.
        waitForDialogShowing(manageSpaceActivity);
        ThreadUtils.runOnUiThreadBlocking(
                getPressClearRunnable(manageSpaceActivity.getUnimportantConfirmDialogForTesting()));
        waitForClearButtonEnabled(manageSpaceActivity);
        ApplicationTestUtils.finishActivity(manageSpaceActivity);

        mActivityTestRule.loadUrl(cookiesUrl);
        Assert.assertEquals(
                "true", mActivityTestRule.runJavaScriptCodeInCurrentTab("hasAllStorage()"));
    }

    @Test
    @MediumTest
    @Feature({"SiteEngagement"})
    @RequiresRestart(
            "Tests ManageSpaceActivity startup without prior browser process initialization")
    public void testClearUnimporantWithoutChromeStart() {
        ManageSpaceActivity manageSpaceActivity = startManageSpaceActivity();
        // Click 'clear' in the CBD screen.
        waitForClearButtonEnabled(manageSpaceActivity);
        ThreadUtils.runOnUiThreadBlocking(getClickClearRunnable(manageSpaceActivity));
        // Press 'clear' in our dialog.
        waitForDialogShowing(manageSpaceActivity);
        ThreadUtils.runOnUiThreadBlocking(
                getPressClearRunnable(manageSpaceActivity.getUnimportantConfirmDialogForTesting()));
        waitForClearButtonEnabled(manageSpaceActivity);
        ApplicationTestUtils.finishActivity(manageSpaceActivity);
    }

    @Test
    @MediumTest
    @Feature({"SiteEngagement"})
    public void testManageSiteStorage() {
        mActivityTestRule.startOnBlankPage();
        ManageSpaceActivity manageSpaceActivity = startManageSpaceActivity();
        waitForClearButtonEnabled(manageSpaceActivity);
        onView(withId(R.id.manage_site_data_storage)).perform(click());
        Espresso.onView(allOf(withText("Data stored"), isDisplayed()))
                .check(ViewAssertions.matches(isDisplayed()));
        ApplicationTestUtils.finishActivity(manageSpaceActivity);
    }

    // Uses the 14-parameter MotionEvent.obtain overload to synthesize touch events with specific
    // flags for testing.
    private static MotionEvent createMotionEventWithFlags(int action, int flags) {
        long now = SystemClock.uptimeMillis();
        MotionEvent.PointerProperties props = new MotionEvent.PointerProperties();
        props.id = 0;
        MotionEvent.PointerCoords coords = new MotionEvent.PointerCoords();
        coords.x = 0.0f;
        coords.y = 0.0f;
        coords.pressure = 1.0f;
        coords.size = 1.0f;
        return MotionEvent.obtain(
                /* downTime= */ now,
                /* eventTime= */ now,
                /* action= */ action,
                /* pointerCount= */ 1,
                new MotionEvent.PointerProperties[] {props},
                new MotionEvent.PointerCoords[] {coords},
                /* metaState= */ 0,
                /* buttonState= */ 0,
                /* xPrecision= */ 1.0f,
                /* yPrecision= */ 1.0f,
                /* deviceId= */ 0,
                /* edgeFlags= */ 0,
                /* source= */ InputDevice.SOURCE_CLASS_POINTER,
                /* flags= */ flags);
    }

    // Tests that obscured touches on sensitive buttons are blocked to prevent tapjacking.
    @Test
    @MediumTest
    @Feature({"SiteEngagement"})
    public void testObscuredTouchFiltered() {
        mActivityTestRule.startOnBlankPage();
        ManageSpaceActivity manageSpaceActivity = startManageSpaceActivity();
        waitForClearButtonEnabled(manageSpaceActivity);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    var clearAllDataButton = manageSpaceActivity.getClearAllDataButtonForTesting();
                    var clearUnimportantButton =
                            manageSpaceActivity.getClearUnimportantButtonForTesting();

                    MotionEvent obscuredDown =
                            createMotionEventWithFlags(
                                    MotionEvent.ACTION_DOWN, MotionEvent.FLAG_WINDOW_IS_OBSCURED);
                    MotionEvent obscuredUp =
                            createMotionEventWithFlags(
                                    MotionEvent.ACTION_UP, MotionEvent.FLAG_WINDOW_IS_OBSCURED);

                    // Verify fully obscured touch is handled/blocked by custom touch listener.
                    clearAllDataButton.dispatchTouchEvent(obscuredDown);
                    clearAllDataButton.dispatchTouchEvent(obscuredUp);
                    Assert.assertFalse(clearAllDataButton.isPressed());

                    clearUnimportantButton.dispatchTouchEvent(obscuredDown);
                    clearUnimportantButton.dispatchTouchEvent(obscuredUp);
                    Assert.assertFalse(clearUnimportantButton.isPressed());

                    obscuredDown.recycle();
                    obscuredUp.recycle();
                });

        // Run assertions in a subsequent UI-thread task so any PerformClick runnable posted during
        // ACTION_UP executes first.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertNull(manageSpaceActivity.getClearAllDataDialogForTesting());
                    Assert.assertNull(manageSpaceActivity.getUnimportantConfirmDialogForTesting());
                });

        if (!manageSpaceActivity.isOverlayWindowsHiddenForTesting()) {
            // On pre-S (or if setHideOverlayWindows failed), partial obscuration is also blocked.
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        var clearAllDataButton =
                                manageSpaceActivity.getClearAllDataButtonForTesting();
                        var clearUnimportantButton =
                                manageSpaceActivity.getClearUnimportantButtonForTesting();

                        MotionEvent partialDown =
                                createMotionEventWithFlags(
                                        MotionEvent.ACTION_DOWN,
                                        MotionEvent.FLAG_WINDOW_IS_PARTIALLY_OBSCURED);
                        MotionEvent partialUp =
                                createMotionEventWithFlags(
                                        MotionEvent.ACTION_UP,
                                        MotionEvent.FLAG_WINDOW_IS_PARTIALLY_OBSCURED);

                        clearAllDataButton.dispatchTouchEvent(partialDown);
                        clearAllDataButton.dispatchTouchEvent(partialUp);
                        Assert.assertFalse(clearAllDataButton.isPressed());

                        clearUnimportantButton.dispatchTouchEvent(partialDown);
                        clearUnimportantButton.dispatchTouchEvent(partialUp);
                        Assert.assertFalse(clearUnimportantButton.isPressed());

                        partialDown.recycle();
                        partialUp.recycle();
                    });

            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        Assert.assertNull(manageSpaceActivity.getClearAllDataDialogForTesting());
                        Assert.assertNull(
                                manageSpaceActivity.getUnimportantConfirmDialogForTesting());
                    });
        } else {
            // On Android 12+ when setHideOverlayWindows(true) is active, non-system overlays are
            // already hidden by the OS, so FLAG_WINDOW_IS_PARTIALLY_OBSCURED is not filtered
            // (preserving compatibility with PiP and multi-window overlaps).
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        var clearUnimportantButton =
                                manageSpaceActivity.getClearUnimportantButtonForTesting();
                        MotionEvent partialDown =
                                createMotionEventWithFlags(
                                        MotionEvent.ACTION_DOWN,
                                        MotionEvent.FLAG_WINDOW_IS_PARTIALLY_OBSCURED);
                        MotionEvent partialUp =
                                createMotionEventWithFlags(
                                        MotionEvent.ACTION_UP,
                                        MotionEvent.FLAG_WINDOW_IS_PARTIALLY_OBSCURED);

                        Assert.assertTrue(clearUnimportantButton.dispatchTouchEvent(partialDown));
                        Assert.assertTrue(clearUnimportantButton.dispatchTouchEvent(partialUp));

                        partialDown.recycle();
                        partialUp.recycle();
                    });
            waitForDialogShowing(manageSpaceActivity);
        }

        ApplicationTestUtils.finishActivity(manageSpaceActivity);
    }

    // Tests the pre-S / fallback touch filter path where FLAG_WINDOW_IS_PARTIALLY_OBSCURED is
    // actively filtered.
    @Test
    @MediumTest
    @Feature({"SiteEngagement"})
    public void testPartiallyObscuredTouchFilteredFallback() {
        mActivityTestRule.startOnBlankPage();
        ManageSpaceActivity manageSpaceActivity = startManageSpaceActivity();
        waitForClearButtonEnabled(manageSpaceActivity);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    var clearAllDataButton = manageSpaceActivity.getClearAllDataButtonForTesting();
                    var clearUnimportantButton =
                            manageSpaceActivity.getClearUnimportantButtonForTesting();
                    manageSpaceActivity.setupFilterTouchForViewForTesting(clearAllDataButton, true);
                    manageSpaceActivity.setupFilterTouchForViewForTesting(
                            clearUnimportantButton, true);

                    MotionEvent partialDown =
                            createMotionEventWithFlags(
                                    MotionEvent.ACTION_DOWN,
                                    MotionEvent.FLAG_WINDOW_IS_PARTIALLY_OBSCURED);
                    MotionEvent partialUp =
                            createMotionEventWithFlags(
                                    MotionEvent.ACTION_UP,
                                    MotionEvent.FLAG_WINDOW_IS_PARTIALLY_OBSCURED);

                    clearAllDataButton.dispatchTouchEvent(partialDown);
                    clearAllDataButton.dispatchTouchEvent(partialUp);
                    Assert.assertFalse(clearAllDataButton.isPressed());

                    clearUnimportantButton.dispatchTouchEvent(partialDown);
                    clearUnimportantButton.dispatchTouchEvent(partialUp);
                    Assert.assertFalse(clearUnimportantButton.isPressed());

                    partialDown.recycle();
                    partialUp.recycle();
                });

        // Run assertions in a subsequent UI-thread task so any PerformClick runnable posted during
        // ACTION_UP executes first.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertNull(manageSpaceActivity.getClearAllDataDialogForTesting());
                    Assert.assertNull(manageSpaceActivity.getUnimportantConfirmDialogForTesting());
                });

        ApplicationTestUtils.finishActivity(manageSpaceActivity);
    }

    // Tests that normal, unobscured touches are allowed, preserving compatibility with
    // non-interfering overlays.
    @Test
    @MediumTest
    @Feature({"SiteEngagement"})
    public void testUnobscuredTouchesAllowedOnSensitiveButtons() {
        mActivityTestRule.startOnBlankPage();
        ManageSpaceActivity manageSpaceActivity = startManageSpaceActivity();
        waitForClearButtonEnabled(manageSpaceActivity);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    var clearAllDataButton = manageSpaceActivity.getClearAllDataButtonForTesting();
                    var clearUnimportantButton =
                            manageSpaceActivity.getClearUnimportantButtonForTesting();

                    // Normal unobscured touch event (flags = 0).
                    MotionEvent normalDown = createMotionEventWithFlags(MotionEvent.ACTION_DOWN, 0);
                    MotionEvent normalUp = createMotionEventWithFlags(MotionEvent.ACTION_UP, 0);

                    // Unobscured touches must NOT be blocked, preserving compatibility for
                    // legitimate user interactions.
                    Assert.assertTrue(clearAllDataButton.dispatchTouchEvent(normalDown));
                    Assert.assertTrue(clearAllDataButton.dispatchTouchEvent(normalUp));

                    Assert.assertTrue(clearUnimportantButton.dispatchTouchEvent(normalDown));
                    Assert.assertTrue(clearUnimportantButton.dispatchTouchEvent(normalUp));

                    normalDown.recycle();
                    normalUp.recycle();
                });

        // View#onTouchEvent posts PerformClick to the UI thread handler on ACTION_UP.
        // Wait for the posted click handler to run and display the confirmation dialog.
        waitForDialogShowing(manageSpaceActivity);

        ApplicationTestUtils.finishActivity(manageSpaceActivity);
    }

    // Tests that dialog confirmation buttons block obscured touches while allowing normal touches.
    @Test
    @MediumTest
    @Feature({"SiteEngagement"})
    public void testDialogTouchProtectionAndCompatibility() {
        mActivityTestRule.startOnBlankPage();
        ManageSpaceActivity manageSpaceActivity = startManageSpaceActivity();
        waitForClearButtonEnabled(manageSpaceActivity);

        // Open the confirmation dialog.
        ThreadUtils.runOnUiThreadBlocking(getClickClearRunnable(manageSpaceActivity));
        waitForDialogShowing(manageSpaceActivity);

        int[] blockedFlags =
                manageSpaceActivity.isOverlayWindowsHiddenForTesting()
                        ? new int[] {MotionEvent.FLAG_WINDOW_IS_OBSCURED}
                        : new int[] {
                            MotionEvent.FLAG_WINDOW_IS_OBSCURED,
                            MotionEvent.FLAG_WINDOW_IS_PARTIALLY_OBSCURED
                        };

        for (int flag : blockedFlags) {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        var dialog = manageSpaceActivity.getUnimportantConfirmDialogForTesting();
                        Assert.assertNotNull(dialog);
                        var positiveButton = dialog.getButton(DialogInterface.BUTTON_POSITIVE);
                        Assert.assertNotNull(positiveButton);

                        MotionEvent obscuredDown =
                                createMotionEventWithFlags(MotionEvent.ACTION_DOWN, flag);
                        MotionEvent obscuredUp =
                                createMotionEventWithFlags(MotionEvent.ACTION_UP, flag);

                        // Obscured touches are blocked on dialog positive button and do not trigger
                        // click or dismiss the dialog.
                        positiveButton.dispatchTouchEvent(obscuredDown);
                        positiveButton.dispatchTouchEvent(obscuredUp);
                        Assert.assertFalse(positiveButton.isPressed());

                        obscuredDown.recycle();
                        obscuredUp.recycle();
                    });

            // Drain any PerformClick runnable (hop 1) and AlertController's MSG_DISMISS_DIALOG
            // message (hop 2) before verifying the dialog is still showing.
            ThreadUtils.runOnUiThreadBlocking(() -> {});
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        var dialog = manageSpaceActivity.getUnimportantConfirmDialogForTesting();
                        Assert.assertNotNull(dialog);
                        Assert.assertTrue(dialog.isShowing());
                    });
        }

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    var dialog = manageSpaceActivity.getUnimportantConfirmDialogForTesting();
                    Assert.assertNotNull(dialog);
                    var positiveButton = dialog.getButton(DialogInterface.BUTTON_POSITIVE);
                    Assert.assertNotNull(positiveButton);

                    // Normal unobscured touches are allowed on dialog positive button.
                    MotionEvent normalEvent =
                            createMotionEventWithFlags(MotionEvent.ACTION_DOWN, 0);
                    Assert.assertTrue(positiveButton.dispatchTouchEvent(normalEvent));
                    normalEvent.recycle();
                });

        ApplicationTestUtils.finishActivity(manageSpaceActivity);
    }

    // TODO(dmurph): Test the other buttons. One should go to the site storage list, and the other
    //               should reset all app data.
}
