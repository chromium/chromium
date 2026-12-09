// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.multidisplay;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

import android.os.Build;
import android.view.Display;

import androidx.test.filters.MediumTest;

import org.junit.ClassRule;
import org.junit.FixMethodOrder;
import org.junit.Test;
import org.junit.rules.RuleChain;
import org.junit.rules.TestRule;
import org.junit.runner.Description;
import org.junit.runner.RunWith;
import org.junit.runners.MethodSorters;
import org.junit.runners.model.Statement;

import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.test.util.multidisplay.DisplaySpec;
import org.chromium.ui.test.util.multidisplay.SimulatedDisplay;
import org.chromium.ui.test.util.multidisplay.SimulatedDisplayRule;

import java.util.List;

/**
 * Tests {@link SimulatedDisplayRule} declared with {@code @ClassRule}, end to end.
 *
 * <p>The methods depend on each other and must run batched and in order. Running one alone fails on
 * its precondition by design.
 */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@FixMethodOrder(MethodSorters.NAME_ASCENDING)
@Restriction(DeviceFormFactor.DESKTOP_FREEFORM)
@MinAndroidSdkLevel(Build.VERSION_CODES.CINNAMON_BUN)
public class SimulatedDisplayClassRuleTest {
    private static final String ORDER_MESSAGE =
            "SimulatedDisplayClassRuleTest must run batched and in order; an earlier method did"
                    + " not run in this process";

    /** Checks, around the display rule, that the device is left as it was found. */
    private static final class StateVerifier implements TestRule {
        @Override
        public Statement apply(Statement base, Description description) {
            return new Statement() {
                @Override
                public void evaluate() throws Throwable {
                    SimulatedDisplayRuleTestUtils.Snapshot before =
                            new SimulatedDisplayRuleTestUtils.Snapshot();
                    base.evaluate();
                    assertEquals(
                            "No overlay display should remain after the class",
                            List.of(),
                            SimulatedDisplayRuleTestUtils.getOverlayDisplays());
                    assertEquals(
                            "The device state should be restored after the class",
                            before,
                            new SimulatedDisplayRuleTestUtils.Snapshot());
                }
            };
        }
    }

    private static final SimulatedDisplayRule sDisplays = new SimulatedDisplayRule();

    @ClassRule
    public static final RuleChain sClassRules =
            RuleChain.outerRule(new StateVerifier()).around(sDisplays);

    private static SimulatedDisplay sFirstDisplay;
    private static SimulatedDisplay sSecondDisplay;

    @Test
    @MediumTest
    public void test1_addDisplay() {
        assertEquals(
                "No overlay display should exist before the first method",
                List.of(),
                SimulatedDisplayRuleTestUtils.getOverlayDisplays());

        sFirstDisplay = sDisplays.addDisplay(DisplaySpec.FHD_LANDSCAPE_160);

        assertNotNull(
                SimulatedDisplayRuleTestUtils.getDisplayManager()
                        .getDisplay(sFirstDisplay.getDisplayId()));
    }

    @Test
    @MediumTest
    public void test2_displayPersists() {
        assertNotNull(ORDER_MESSAGE, sFirstDisplay);

        assertEquals(List.of(sFirstDisplay), sDisplays.getDisplays());
        Display display =
                SimulatedDisplayRuleTestUtils.getDisplayManager()
                        .getDisplay(sFirstDisplay.getDisplayId());
        assertNotNull("The display should persist between methods", display);
        assertTrue("The display should still be valid", display.isValid());

        sSecondDisplay = sDisplays.addDisplay(DisplaySpec.PHONE_SIZED);
        sDisplays.remove(sFirstDisplay);
    }

    @Test
    @MediumTest
    public void test3_removalPersists() {
        assertNotNull(ORDER_MESSAGE, sSecondDisplay);

        assertEquals(List.of(sSecondDisplay), sDisplays.getDisplays());
        List<Display> overlays = SimulatedDisplayRuleTestUtils.getOverlayDisplays();
        assertEquals("Only the second display should exist", 1, overlays.size());
        assertEquals(sSecondDisplay.getDisplayId(), overlays.get(0).getDisplayId());
    }
}
