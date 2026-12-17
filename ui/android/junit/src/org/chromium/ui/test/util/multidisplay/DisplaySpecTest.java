// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.test.util.multidisplay;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.annotation.Config;

import org.chromium.base.test.BaseRobolectricTestRunner;

/** Unit tests for {@link DisplaySpec}. */
@RunWith(BaseRobolectricTestRunner.class)
public class DisplaySpecTest {
    @Test
    public void toOverlaySetting_encodesSizeDensityAndFlags() {
        DisplaySpec spec = new DisplaySpec(1920, 1080, 160);

        assertEquals(
                "1920x1080/160,external,unique_id=mdtest_1,disable_window_interaction",
                spec.toOverlaySetting("mdtest_1"));
    }

    @Test
    public void toOverlaySetting_acceptsLowerCaseDigitsAndUnderscores() {
        DisplaySpec spec = new DisplaySpec(1280, 720, 213);

        assertEquals(
                "1280x720/213,external,unique_id=abc_019_xyz,disable_window_interaction",
                spec.toOverlaySetting("abc_019_xyz"));
    }

    @Test
    public void toOverlaySetting_rejectsInvalidUniqueIds() {
        DisplaySpec spec = DisplaySpec.FHD_LANDSCAPE_160;
        String[] invalidIds = {
            "", "Upper", "with-hyphen", "with space", "with,comma", "with;semicolon", "with=equals"
        };
        for (String id : invalidIds) {
            assertFalse("Should be invalid: \"" + id + "\"", DisplaySpec.isValidUniqueId(id));
            assertThrows(
                    "Should throw for \"" + id + "\"",
                    IllegalArgumentException.class,
                    () -> spec.toOverlaySetting(id));
        }
        assertTrue(DisplaySpec.isValidUniqueId("mdtest_0_a9"));
    }

    @Test
    public void constructor_acceptsLimits() {
        DisplaySpec smallest =
                new DisplaySpec(
                        DisplaySpec.MIN_SIZE_PX,
                        DisplaySpec.MIN_SIZE_PX,
                        DisplaySpec.MIN_DENSITY_DPI);
        DisplaySpec largest =
                new DisplaySpec(
                        DisplaySpec.MAX_SIZE_PX,
                        DisplaySpec.MAX_SIZE_PX,
                        DisplaySpec.MAX_DENSITY_DPI);

        assertEquals(100, smallest.getWidthPx());
        assertEquals(100, smallest.getHeightPx());
        assertEquals(120, smallest.getDensityDpi());
        assertEquals(4096, largest.getWidthPx());
        assertEquals(4096, largest.getHeightPx());
        assertEquals(640, largest.getDensityDpi());
    }

    @Test
    public void constructor_rejectsValuesOutsideLimits() {
        assertThrows(IllegalArgumentException.class, () -> new DisplaySpec(99, 1080, 160));
        assertThrows(IllegalArgumentException.class, () -> new DisplaySpec(4097, 1080, 160));
        assertThrows(IllegalArgumentException.class, () -> new DisplaySpec(1920, 99, 160));
        assertThrows(IllegalArgumentException.class, () -> new DisplaySpec(1920, 4097, 160));
        assertThrows(IllegalArgumentException.class, () -> new DisplaySpec(1920, 1080, 119));
        assertThrows(IllegalArgumentException.class, () -> new DisplaySpec(1920, 1080, 641));
    }

    @Test
    public void presets_haveDocumentedGeometry() {
        assertEquals(new DisplaySpec(1920, 1080, 160), DisplaySpec.FHD_LANDSCAPE_160);
        assertEquals(new DisplaySpec(1080, 2400, 420), DisplaySpec.PHONE_SIZED);
        assertEquals(new DisplaySpec(1440, 2560, 149), DisplaySpec.QHD_PORTRAIT_149);
    }

    @Test
    public void phoneSized_isBelowTabletThreshold() {
        DisplaySpec spec = DisplaySpec.PHONE_SIZED;
        int smallestWidthPx = Math.min(spec.getWidthPx(), spec.getHeightPx());
        float smallestWidthDp = smallestWidthPx * 160f / spec.getDensityDpi();

        assertTrue("Smallest width " + smallestWidthDp + " dp", smallestWidthDp < 600);
    }

    @Test
    public void equalsAndHashCode_compareAllFields() {
        DisplaySpec spec = new DisplaySpec(1920, 1080, 160);

        assertEquals(new DisplaySpec(1920, 1080, 160), spec);
        assertEquals(new DisplaySpec(1920, 1080, 160).hashCode(), spec.hashCode());
        assertNotEquals(new DisplaySpec(1921, 1080, 160), spec);
        assertNotEquals(new DisplaySpec(1920, 1081, 160), spec);
        assertNotEquals(new DisplaySpec(1920, 1080, 161), spec);
    }

    @Test
    @Config(qualifiers = "w1000dp-h500dp-hdpi", sdk = BaseRobolectricTestRunner.MAX_SDK)
    public void sameAsPrimary_readsPrimaryDisplay() {
        // hdpi is 240 dpi, so 1000x500 dp is 1500x750 px.
        assertEquals(new DisplaySpec(1500, 750, 240), DisplaySpec.sameAsPrimary());
    }

    @Test
    @Config(qualifiers = "hdpi", sdk = BaseRobolectricTestRunner.MAX_SDK)
    public void differentDensityFromPrimary_usesMdpiIfPrimaryIsNotMdpi() {
        assertEquals(new DisplaySpec(1920, 1080, 160), DisplaySpec.differentDensityFromPrimary());
    }

    @Test
    @Config(qualifiers = "mdpi", sdk = BaseRobolectricTestRunner.MAX_SDK)
    public void differentDensityFromPrimary_usesHdpiIfPrimaryIsMdpi() {
        assertEquals(new DisplaySpec(1920, 1080, 240), DisplaySpec.differentDensityFromPrimary());
    }
}
