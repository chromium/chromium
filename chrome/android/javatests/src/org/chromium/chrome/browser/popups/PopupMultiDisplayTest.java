// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.popups;

import static org.chromium.ui.test.util.multidisplay.SimulatedDisplayTestUtils.startMoveToDisplay;

import android.graphics.Rect;
import android.os.Build;

import androidx.test.filters.LargeTest;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.transit.Condition;
import org.chromium.base.test.transit.UiThreadCondition;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.browser.popups.testhtmls.PopupLauncherPageStation;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.page.BasePageStation.Builder;
import org.chromium.chrome.test.transit.page.CctPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.UiAndroidFeatures;
import org.chromium.ui.display.DisplayAndroid;
import org.chromium.ui.display.DisplayAndroidManager;
import org.chromium.ui.test.util.multidisplay.DisplaySpec;
import org.chromium.ui.test.util.multidisplay.SimulatedDisplayRule;

/** Tests which display {@code window.open()} popups open on when there is more than one. */
@RunWith(ChromeJUnit4ClassRunner.class)
@DoNotBatch(reason = "Opens windows on, and moves tasks between, simulated displays")
@Restriction(DeviceFormFactor.DESKTOP_FREEFORM)
@MinAndroidSdkLevel(Build.VERSION_CODES.CINNAMON_BUN)
public class PopupMultiDisplayTest {
    /** Timeout of the Trips that move a window or open one on a simulated display. */
    private static final long WINDOW_TIMEOUT_MS = 15000;

    @Rule(order = 0)
    public SimulatedDisplayRule mDisplays = new SimulatedDisplayRule();

    @Rule(order = 1)
    public FreshCtaTransitTestRule mCtaRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    private int mExternalDisplayId;
    private PopupLauncherPageStation mOpener;

    @Before
    public void setUp() {
        WebPageStation blankPage = mCtaRule.startOnBlankPage();
        // The same density keeps the Activity, and so the Station, across the move.
        mExternalDisplayId = mDisplays.addDisplay(DisplaySpec.sameAsPrimary()).getDisplayId();
        blankPage
                .runTo(() -> startMoveToDisplay(blankPage.getActivity(), mExternalDisplayId))
                .withTimeout(WINDOW_TIMEOUT_MS)
                .waitFor(
                        blankPage.onDisplay(mExternalDisplayId),
                        createOpenerDisplayKnownCondition(blankPage));
        mOpener =
                PopupLauncherPageStation.loadInCurrentTab(
                        mCtaRule.getActivityTestRule(), blankPage);
    }

    /**
     * A popup with a size but no position opens on its opener's display.
     *
     * <p>Regression test for b/548254249.
     */
    @Test
    @LargeTest
    public void testPopupWithoutPosition_opensOnOpenerDisplay() {
        mOpener.clickOpenPopupWithSizeOnly()
                .withTimeout(WINDOW_TIMEOUT_MS)
                .reach(newPopup().inNewWindow().inDisplay(mExternalDisplayId));
    }

    /**
     * A popup with a position on another display opens on its opener's display, since the page has
     * no permission to place windows on other displays.
     */
    @Test
    @LargeTest
    public void testPopupWithPosition_opensOnOpenerDisplay() {
        mOpener.clickOpenPopupWithBounds()
                .withTimeout(WINDOW_TIMEOUT_MS)
                .reach(newPopup().inNewWindow().inDisplay(mExternalDisplayId));
    }

    /**
     * A popup opens on its opener's display when Chrome doesn't know how the displays are arranged.
     * Every display then starts at (0, 0), so the popup's position doesn't identify a display.
     */
    @Test
    @LargeTest
    @DisableFeatures(UiAndroidFeatures.ANDROID_USE_DISPLAY_TOPOLOGY)
    public void testPopupWithPosition_topologyDisabled_opensOnOpenerDisplay() {
        mOpener.clickOpenPopupWithBounds()
                .withTimeout(WINDOW_TIMEOUT_MS)
                .reach(newPopup().inNewWindow().inDisplay(mExternalDisplayId));
    }

    private static Builder<CctPageStation> newPopup() {
        return CctPageStation.newBuilder()
                .withExpectedUrlSubstring("simple.html")
                .withExpectedTitle("Simple");
    }

    /**
     * Fulfilled when Chrome has the external display's place in the topology, which it learns
     * asynchronously. Until then, a popup could open on the wrong display for that reason alone.
     *
     * <p>If the topology is unavailable, Chrome never learns it, so this only checks the display.
     */
    private Condition createOpenerDisplayKnownCondition(WebPageStation opener) {
        return UiThreadCondition.from(
                "Chrome places the opener's display away from the global origin, if it can",
                () -> {
                    DisplayAndroid display = opener.getActivity().getWindowAndroid().getDisplay();
                    Rect bounds = display.getBounds();
                    return Condition.whether(
                            display.getDisplayId() == mExternalDisplayId
                                    && (!DisplayAndroidManager.isDisplayTopologyAvailable()
                                            || !bounds.contains(0, 0)),
                            "displayId=%d, bounds=%s",
                            display.getDisplayId(),
                            bounds);
                });
    }
}
