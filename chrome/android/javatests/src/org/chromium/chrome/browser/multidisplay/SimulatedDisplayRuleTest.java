// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.multidisplay;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import android.os.Build;
import android.view.Display;

import androidx.test.filters.MediumTest;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.test.util.multidisplay.DisplaySpec;
import org.chromium.ui.test.util.multidisplay.SimulatedDisplay;
import org.chromium.ui.test.util.multidisplay.SimulatedDisplayRule;

import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

/** Tests {@link SimulatedDisplayRule} declared with {@code @Rule}, in method scope. */
@RunWith(ChromeJUnit4ClassRunner.class)
@DoNotBatch(reason = "Adds and removes displays")
@Restriction(DeviceFormFactor.DESKTOP_FREEFORM)
@MinAndroidSdkLevel(Build.VERSION_CODES.CINNAMON_BUN)
public class SimulatedDisplayRuleTest {
    @Rule public SimulatedDisplayRule mDisplays = new SimulatedDisplayRule();

    @Test
    @MediumTest
    public void testAddAndRemoveOneDisplay() {
        assertEquals(
                "No overlay display should exist before the test adds one",
                List.of(),
                SimulatedDisplayRuleTestUtils.getOverlayDisplays());

        DisplaySpec spec = DisplaySpec.FHD_LANDSCAPE_160;
        SimulatedDisplay simulated = mDisplays.addDisplay(spec);

        Display display =
                SimulatedDisplayRuleTestUtils.getDisplayManager()
                        .getDisplay(simulated.getDisplayId());
        assertNotNull("DisplayManager should have the added display", display);
        assertEquals(spec.getWidthPx(), display.getMode().getPhysicalWidth());
        assertEquals(spec.getHeightPx(), display.getMode().getPhysicalHeight());
        assertEquals(spec.getDensityDpi(), SimulatedDisplayRuleTestUtils.getDensityDpi(display));
        assertEquals(List.of(simulated), mDisplays.getDisplays());

        mDisplays.remove(simulated);

        assertEquals(List.of(), SimulatedDisplayRuleTestUtils.getOverlayDisplays());
        assertNull(
                SimulatedDisplayRuleTestUtils.getDisplayManager()
                        .getDisplay(simulated.getDisplayId()));
        assertEquals(List.of(), mDisplays.getDisplays());
    }

    @Test
    @MediumTest
    public void testRemovingOneOfTwoDisplaysKeepsTheOther() {
        SimulatedDisplay first = mDisplays.addDisplay(DisplaySpec.FHD_LANDSCAPE_160);
        SimulatedDisplay second = mDisplays.addDisplay(DisplaySpec.QHD_PORTRAIT_149);
        assertNotEquals(first.getDisplayId(), second.getDisplayId());
        assertEquals(Set.of(first.getDisplayId(), second.getDisplayId()), overlayDisplayIds());

        mDisplays.remove(first);

        Display remaining =
                SimulatedDisplayRuleTestUtils.getDisplayManager().getDisplay(second.getDisplayId());
        assertNotNull("The other display should keep its id", remaining);
        assertTrue("The other display should still be valid", remaining.isValid());
        assertEquals(Set.of(second.getDisplayId()), overlayDisplayIds());
        assertEquals(List.of(second), mDisplays.getDisplays());
    }

    @Test
    @MediumTest
    public void testFifthDisplayThrows() {
        List<SimulatedDisplay> added = new ArrayList<>();
        for (int i = 0; i < SimulatedDisplayRule.MAX_DISPLAYS; i++) {
            added.add(mDisplays.addDisplay(new DisplaySpec(800, 600, 160)));
        }
        assertEquals(4, overlayDisplayIds().size());

        assertThrows(
                IllegalStateException.class,
                () -> mDisplays.addDisplay(DisplaySpec.FHD_LANDSCAPE_160));

        assertEquals(4, overlayDisplayIds().size());
        assertEquals(added, mDisplays.getDisplays());
    }

    private static Set<Integer> overlayDisplayIds() {
        Set<Integer> ids = new HashSet<>();
        for (Display display : SimulatedDisplayRuleTestUtils.getOverlayDisplays()) {
            ids.add(display.getDisplayId());
        }
        return ids;
    }
}
