// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.multidisplay;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertSame;

import static org.chromium.ui.test.util.multidisplay.SimulatedDisplayTestUtils.startMoveToDisplay;
import static org.chromium.ui.test.util.multidisplay.SimulatedDisplayTestUtils.waitForTaskOnDisplay;

import android.os.Build;

import androidx.test.filters.LargeTest;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.test.transit.ConditionalState.Phase;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.test.util.multidisplay.DisplaySpec;
import org.chromium.ui.test.util.multidisplay.SimulatedDisplayRule;

/** Tests Public Transit Stations following a Chrome window across simulated displays. */
@RunWith(ChromeJUnit4ClassRunner.class)
@DoNotBatch(reason = "Opens windows on, and moves tasks between, simulated displays")
@Restriction(DeviceFormFactor.DESKTOP_FREEFORM)
@MinAndroidSdkLevel(Build.VERSION_CODES.CINNAMON_BUN)
public class SimulatedDisplayPublicTransitTest {
    /**
     * Timeout of the Trips that move a window, for the Conditions that have no timeout of their
     * own. The recreated Activity keeps ActivityElement.RECREATE_TIMEOUT_MS.
     */
    private static final long MOVE_TIMEOUT_MS = 15000;

    @Rule(order = 0)
    public SimulatedDisplayRule mDisplays = new SimulatedDisplayRule();

    @Rule(order = 1)
    public FreshCtaTransitTestRule mCtaRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Test
    @LargeTest
    public void testMoveToDisplayWithDifferentDensity_followsRecreation() {
        WebPageStation page = mCtaRule.startOnBlankPage();
        ChromeTabbedActivity original = page.getActivity();
        int displayId =
                mDisplays.addDisplay(DisplaySpec.differentDensityFromPrimary()).getDisplayId();

        WebPageStation moved =
                page.runTo(() -> startMoveToDisplay(page.getActivity(), displayId))
                        .withTimeout(MOVE_TIMEOUT_MS)
                        .reach(
                                WebPageStation.newBuilder()
                                        .inRecreatedActivity()
                                        .inDisplay(displayId));

        assertNotSame(original, moved.getActivity());
        assertSame(moved.getActivity(), mCtaRule.getActivity());
    }

    @Test
    @LargeTest
    public void testMoveToDisplayWithSameDensity_keepsStation() {
        WebPageStation page = mCtaRule.startOnBlankPage();
        ChromeTabbedActivity original = page.getActivity();
        int displayId = mDisplays.addDisplay(DisplaySpec.sameAsPrimary()).getDisplayId();

        page.runTo(() -> startMoveToDisplay(page.getActivity(), displayId))
                .withTimeout(MOVE_TIMEOUT_MS)
                .waitFor(page.onDisplay(displayId));

        // The Station stays ACTIVE even if its Activity is gone, so check that the move kept the
        // same Activity, after any relaunch queued on the main thread has had a chance to run.
        assertSame(original, waitForTaskOnDisplay(original.getTaskId(), displayId));
        assertEquals(
                ActivityState.RESUMED, ApplicationStatus.getStateForActivity(page.getActivity()));
        assertEquals(Phase.ACTIVE, page.getPhase());
    }
}
