// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.test.util.multidisplay;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.graphics.Rect;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;

/** Unit tests for {@link SimulatedDisplayTestUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class SimulatedDisplayTestUtilsTest {
    @Test
    public void launchOnDisplay_withoutLauncher_throwsClearError() {
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();

        IllegalStateException error =
                assertThrows(
                        IllegalStateException.class,
                        () -> SimulatedDisplayTestUtils.launchOnDisplay(0, activity, 2));

        assertTrue(error.getMessage(), error.getMessage().contains("WindowLauncher"));
        assertTrue(
                error.getMessage(),
                error.getMessage()
                        .contains("@ServiceImpl(SimulatedDisplayTestUtils.WindowLauncher.class)"));
    }

    @Test
    public void computeDefaultBoundsInPx_insetsByAnEighth() {
        assertEquals(
                new Rect(240, 135, 1680, 945),
                SimulatedDisplayTestUtils.computeDefaultBoundsInPx(
                        new Rect(0, 0, 1920, 1080), 220));
    }

    @Test
    public void computeDefaultBoundsInPx_roundsMarginsDown() {
        // An eighth of 1366x768 is 170.75x96, which rounds down to a 170x96 margin.
        assertEquals(
                new Rect(170, 96, 1196, 672),
                SimulatedDisplayTestUtils.computeDefaultBoundsInPx(new Rect(0, 0, 1366, 768), 220));
    }

    @Test
    public void computeDefaultBoundsInPx_neverSmallerThanMinimum() {
        // Three quarters of 400x300 is 300x226, below a 330 px minimum in both dimensions. The
        // width grows to the minimum; the height stops at the display's 300 px.
        assertEquals(
                new Rect(35, 0, 365, 300),
                SimulatedDisplayTestUtils.computeDefaultBoundsInPx(new Rect(0, 0, 400, 300), 330));
    }
}
