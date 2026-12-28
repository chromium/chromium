// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.multidisplay;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import static org.chromium.ui.test.util.multidisplay.SimulatedDisplayTestUtils.focusWindow;
import static org.chromium.ui.test.util.multidisplay.SimulatedDisplayTestUtils.launchOnDisplay;
import static org.chromium.ui.test.util.multidisplay.SimulatedDisplayTestUtils.moveToDisplay;
import static org.chromium.ui.test.util.multidisplay.SimulatedDisplayTestUtils.waitForTaskOnDisplay;

import android.app.Activity;
import android.os.Build;
import android.view.Display;

import androidx.test.filters.LargeTest;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ApplicationStatus;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.browser.ui.browser_window.BrowserWindowType;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.UiAndroidFeatures;
import org.chromium.ui.display.DisplayAndroidManager;
import org.chromium.ui.test.util.multidisplay.DisplaySpec;
import org.chromium.ui.test.util.multidisplay.SimulatedDisplay;
import org.chromium.ui.test.util.multidisplay.SimulatedDisplayRule;

import java.util.List;

/**
 * Smoke test of the multi-display framework with Chrome windows. It asserts OS-level facts only:
 * which display and task a window is in. Whether Chrome reacted correctly is for feature tests.
 */
@RunWith(ChromeJUnit4ClassRunner.class)
@DoNotBatch(reason = "Opens windows on, and moves tasks between, simulated displays")
@Restriction(DeviceFormFactor.DESKTOP_FREEFORM)
@MinAndroidSdkLevel(Build.VERSION_CODES.CINNAMON_BUN)
public class SimulatedDisplaySmokeTest {
    @Rule(order = 0)
    public SimulatedDisplayRule mDisplays = new SimulatedDisplayRule();

    @Rule(order = 1)
    public FreshCtaTransitTestRule mCtaRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Test
    @LargeTest
    public void testLaunchNormalWindow() {
        Activity source = startChromeOnDefaultDisplay();
        SimulatedDisplay display = mDisplays.addDisplay(DisplaySpec.FHD_LANDSCAPE_160);

        Activity window = launchOnDisplay(BrowserWindowType.NORMAL, source, display.getDisplayId());

        assertNotEquals(
                "The new window should be in its own task", source.getTaskId(), taskIdOf(window));
        assertEquals(display.getDisplayId(), displayIdOf(window));
    }

    @Test
    @LargeTest
    @EnableFeatures(UiAndroidFeatures.ANDROID_USE_DISPLAY_TOPOLOGY)
    public void testLaunchPopup() {
        Activity source = startChromeOnDefaultDisplay();
        SimulatedDisplay display = mDisplays.addDisplay(DisplaySpec.FHD_LANDSCAPE_160);

        Activity window = launchOnDisplay(BrowserWindowType.POPUP, source, display.getDisplayId());

        assertNotEquals(
                "The popup should be in its own task", source.getTaskId(), taskIdOf(window));
        assertEquals(display.getDisplayId(), displayIdOf(window));
    }

    @Test
    @LargeTest
    @DisableFeatures(UiAndroidFeatures.ANDROID_USE_DISPLAY_TOPOLOGY)
    public void testLaunchPopupWithoutTopologyThrows() {
        Activity source = startChromeOnDefaultDisplay();
        SimulatedDisplay display = mDisplays.addDisplay(DisplaySpec.FHD_LANDSCAPE_160);
        assertFalse(
                "Chrome's display topology should be off",
                ThreadUtils.runOnUiThreadBlocking(
                        DisplayAndroidManager::isDisplayTopologyAvailable));
        List<Activity> existingActivities =
                ThreadUtils.runOnUiThreadBlocking(ApplicationStatus::getRunningActivities);
        int displayId = display.getDisplayId();

        IllegalStateException error =
                assertThrows(
                        IllegalStateException.class,
                        () -> launchOnDisplay(BrowserWindowType.POPUP, source, displayId));

        assertTrue(error.getMessage(), error.getMessage().contains("ANDROID_USE_DISPLAY_TOPOLOGY"));
        assertEquals(
                "No new activity should appear",
                existingActivities,
                ThreadUtils.runOnUiThreadBlocking(ApplicationStatus::getRunningActivities));
    }

    @Test
    @LargeTest
    public void testMoveToDisplayWithDifferentDensity() {
        Activity source = startChromeOnDefaultDisplay();
        int primaryDensity = primaryDensityDpi();
        SimulatedDisplay display = mDisplays.addDisplay(DisplaySpec.differentDensityFromPrimary());
        assertNotEquals(
                "The target's density should differ from the primary's",
                primaryDensity,
                densityOf(display));

        Activity moved = moveToDisplay(source, display.getDisplayId());

        assertEquals(display.getDisplayId(), displayIdOf(moved));
    }

    @Test
    @LargeTest
    public void testMoveToDisplayWithSameDensity() {
        Activity source = startChromeOnDefaultDisplay();
        SimulatedDisplay display = mDisplays.addDisplay(DisplaySpec.sameAsPrimary());
        assertEquals(
                "The target's density should equal the primary's",
                primaryDensityDpi(),
                densityOf(display));

        Activity moved = moveToDisplay(source, display.getDisplayId());

        assertEquals(display.getDisplayId(), displayIdOf(moved));
    }

    @Test
    @LargeTest
    public void testDisplayRemovedUnderWindow() {
        Activity source = startChromeOnDefaultDisplay();
        SimulatedDisplay display = mDisplays.addDisplay(DisplaySpec.FHD_LANDSCAPE_160);
        Activity window = launchOnDisplay(BrowserWindowType.NORMAL, source, display.getDisplayId());
        int taskId = taskIdOf(window);
        assertEquals(display.getDisplayId(), displayIdOf(window));
        assertNotEquals(Display.DEFAULT_DISPLAY, displayIdOf(window));

        // WM Shell brings the window to the front of the default display only if it knows that the
        // window has the focus, which some images don't tell it when a window is launched.
        focusWindow(window);
        mDisplays.remove(display);

        // Wait on the task, so that the source window, which was on the default display all
        // along, cannot satisfy this. Chrome recreates the activity when the density differs, so
        // the activity returned may be a new one.
        Activity survivor = waitForTaskOnDisplay(taskId, Display.DEFAULT_DISPLAY);

        assertEquals(Display.DEFAULT_DISPLAY, displayIdOf(survivor));
    }

    private Activity startChromeOnDefaultDisplay() {
        mCtaRule.startOnBlankPage();
        Activity source = mCtaRule.getActivity();
        assertEquals(
                "The source window should be on the default display",
                Display.DEFAULT_DISPLAY,
                displayIdOf(source));
        return source;
    }

    private static int displayIdOf(Activity activity) {
        return ThreadUtils.runOnUiThreadBlocking(() -> activity.getDisplay().getDisplayId());
    }

    private static int taskIdOf(Activity activity) {
        return ThreadUtils.runOnUiThreadBlocking(activity::getTaskId);
    }

    private static int primaryDensityDpi() {
        Display primaryDisplay =
                SimulatedDisplayRuleTestUtils.getDisplayManager()
                        .getDisplay(Display.DEFAULT_DISPLAY);
        return SimulatedDisplayRuleTestUtils.getDensityDpi(primaryDisplay);
    }

    private static int densityOf(SimulatedDisplay display) {
        Display platformDisplay = display.getDisplay();
        assertNotNull("The display should exist", platformDisplay);
        return SimulatedDisplayRuleTestUtils.getDensityDpi(platformDisplay);
    }
}
