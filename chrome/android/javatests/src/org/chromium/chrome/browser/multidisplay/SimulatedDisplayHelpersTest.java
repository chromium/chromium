// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.multidisplay;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.app.ActivityOptions;
import android.content.Context;
import android.content.Intent;
import android.graphics.Rect;
import android.os.Build;
import android.view.Display;

import androidx.test.filters.MediumTest;

import org.junit.After;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ApplicationStatus;
import org.chromium.base.ContextUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.test.util.BlankUiTestActivity;
import org.chromium.ui.test.util.multidisplay.DisplaySpec;
import org.chromium.ui.test.util.multidisplay.SimulatedDisplay;
import org.chromium.ui.test.util.multidisplay.SimulatedDisplayRule;
import org.chromium.ui.test.util.multidisplay.SimulatedDisplayTestUtils;

import java.util.ArrayList;
import java.util.List;

/**
 * Tests the generic helpers in {@link SimulatedDisplayTestUtils} against {@link
 * BlankUiTestActivity}. That activity handles density changes itself, so these moves never recreate
 * it; {@link #testWaitForTaskOnDisplayAfterRecreate} recreates it on purpose.
 */
@RunWith(ChromeJUnit4ClassRunner.class)
@DoNotBatch(reason = "Adds and removes displays and moves tasks between them")
@Restriction(DeviceFormFactor.DESKTOP_FREEFORM)
@MinAndroidSdkLevel(Build.VERSION_CODES.CINNAMON_BUN)
public class SimulatedDisplayHelpersTest {
    /**
     * Unscaled time to wait for the test's windows to close. A window can't close until the
     * transition that moved it has finished, which can take longer than the default timeout.
     */
    private static final long TEARDOWN_TIMEOUT_MS = 15000;

    private static final long CHECK_INTERVAL_MS = 50;

    @Rule public SimulatedDisplayRule mDisplays = new SimulatedDisplayRule();

    @After
    public void tearDown() {
        // Close the test's windows while their displays still exist.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    for (Activity activity : blankActivities()) activity.finishAndRemoveTask();
                });
        CriteriaHelper.pollUiThread(
                () -> blankActivities().isEmpty(),
                "BlankUiTestActivity windows are left after finishing them",
                TEARDOWN_TIMEOUT_MS,
                CHECK_INTERVAL_MS);
    }

    @Test
    @MediumTest
    public void testWaitForActivityOnDisplay() {
        SimulatedDisplay display = mDisplays.addDisplay(DisplaySpec.FHD_LANDSCAPE_160);
        assertEquals(
                "No BlankUiTestActivity should be running before the test starts one",
                List.of(),
                ThreadUtils.runOnUiThreadBlocking(SimulatedDisplayHelpersTest::blankActivities));

        startBlankActivity(display.getDisplayId());
        BlankUiTestActivity activity =
                SimulatedDisplayTestUtils.waitForActivityOnDisplay(
                        BlankUiTestActivity.class, display.getDisplayId());

        assertEquals(display.getDisplayId(), displayIdOf(activity));
    }

    @Test
    @MediumTest
    public void testWaitForTaskOnDisplayAfterRecreate() {
        Activity activity = startBlankActivityOnDefaultDisplay();
        int taskId = ThreadUtils.runOnUiThreadBlocking(activity::getTaskId);

        // recreate() only queues the relaunch, so the old instance is still resumed after this.
        ThreadUtils.runOnUiThreadBlocking(activity::recreate);
        Activity current =
                SimulatedDisplayTestUtils.waitForTaskOnDisplay(taskId, Display.DEFAULT_DISPLAY);

        assertNotSame("The wait should return the recreated activity", activity, current);
        assertEquals(Display.DEFAULT_DISPLAY, displayIdOf(current));
    }

    @Test
    @MediumTest
    public void testMoveToDisplayWithDifferentDensity() {
        Activity activity = startBlankActivityOnDefaultDisplay();
        int primaryDensity = primaryDensityDpi();
        DisplaySpec spec = DisplaySpec.differentDensityFromPrimary();
        SimulatedDisplay display = mDisplays.addDisplay(spec);
        assertNotEquals(
                "The target's density should differ from the primary's",
                primaryDensity,
                densityOf(display));

        Activity moved = SimulatedDisplayTestUtils.moveToDisplay(activity, display.getDisplayId());

        assertEquals(display.getDisplayId(), displayIdOf(moved));
    }

    @Test
    @MediumTest
    public void testMoveToDisplayWithSameDensity() {
        Activity activity = startBlankActivityOnDefaultDisplay();
        SimulatedDisplay display = mDisplays.addDisplay(DisplaySpec.sameAsPrimary());
        assertEquals(
                "The target's density should equal the primary's",
                primaryDensityDpi(),
                densityOf(display));

        Activity moved = SimulatedDisplayTestUtils.moveToDisplay(activity, display.getDisplayId());

        assertEquals(display.getDisplayId(), displayIdOf(moved));
    }

    @Test
    @MediumTest
    public void testStartMoveToDisplay() {
        Activity activity = startBlankActivityOnDefaultDisplay();
        int taskId = ThreadUtils.runOnUiThreadBlocking(activity::getTaskId);
        SimulatedDisplay display = mDisplays.addDisplay(DisplaySpec.sameAsPrimary());

        // Returns without waiting, so wait for the move here.
        SimulatedDisplayTestUtils.startMoveToDisplay(activity, display.getDisplayId());
        Activity moved =
                SimulatedDisplayTestUtils.waitForTaskOnDisplay(taskId, display.getDisplayId());

        assertEquals(display.getDisplayId(), displayIdOf(moved));
    }

    @Test
    @MediumTest
    public void testMoveToRemovedDisplayFails() {
        Activity activity = startBlankActivityOnDefaultDisplay();
        SimulatedDisplay display = mDisplays.addDisplay(DisplaySpec.FHD_LANDSCAPE_160);
        int displayId = display.getDisplayId();
        mDisplays.remove(display);
        assertNull(
                "The display should have been removed",
                SimulatedDisplayRuleTestUtils.getDisplayManager().getDisplay(displayId));

        Rect bounds = new Rect(100, 100, 900, 700);
        assertThrows(
                AssertionError.class,
                () -> SimulatedDisplayTestUtils.moveToDisplay(activity, displayId, bounds));
    }

    /** Starts a BlankUiTestActivity in a new task on the display, without waiting for it. */
    private static void startBlankActivity(int displayId) {
        Context context = ContextUtils.getApplicationContext();
        Intent intent = new Intent(context, BlankUiTestActivity.class);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
        ActivityOptions options = ActivityOptions.makeBasic().setLaunchDisplayId(displayId);
        context.startActivity(intent, options.toBundle());
    }

    private static Activity startBlankActivityOnDefaultDisplay() {
        startBlankActivity(Display.DEFAULT_DISPLAY);
        Activity activity =
                SimulatedDisplayTestUtils.waitForActivityOnDisplay(
                        BlankUiTestActivity.class, Display.DEFAULT_DISPLAY);
        assertEquals(
                "The activity should start on the default display",
                Display.DEFAULT_DISPLAY,
                displayIdOf(activity));
        assertTrue(
                "The activity should start in multi-window (freeform) mode so it is movable",
                ThreadUtils.runOnUiThreadBlocking(activity::isInMultiWindowMode));
        return activity;
    }

    private static List<Activity> blankActivities() {
        List<Activity> activities = new ArrayList<>();
        for (Activity activity : ApplicationStatus.getRunningActivities()) {
            if (activity instanceof BlankUiTestActivity) activities.add(activity);
        }
        return activities;
    }

    private static int displayIdOf(Activity activity) {
        return ThreadUtils.runOnUiThreadBlocking(() -> activity.getDisplay().getDisplayId());
    }

    private static int primaryDensityDpi() {
        Display primary =
                SimulatedDisplayRuleTestUtils.getDisplayManager()
                        .getDisplay(Display.DEFAULT_DISPLAY);
        return SimulatedDisplayRuleTestUtils.getDensityDpi(primary);
    }

    private static int densityOf(SimulatedDisplay display) {
        Display platformDisplay = display.getDisplay();
        assertNotNull("The display should exist", platformDisplay);
        return SimulatedDisplayRuleTestUtils.getDensityDpi(platformDisplay);
    }
}
