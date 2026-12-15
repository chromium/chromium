// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.web_content_hairline;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.graphics.Rect;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.ui.web_content_hairline.WebContentPaneFrameSpec.OutlineStyle;

/** Unit tests for {@link WebContentPaneFrameSpec}. */
@RunWith(BaseRobolectricTestRunner.class)
public class WebContentPaneFrameSpecTest {
    private static final float EPSILON = 0.001f;
    private static final int EDGE_TOP = 1;
    private static final int EDGE_LEFT = 1 << 1;
    private static final int EDGE_RIGHT = 1 << 2;
    private static final int EDGE_BOTTOM = 1 << 3;
    private static final int ALL_EDGES = EDGE_TOP | EDGE_LEFT | EDGE_RIGHT | EDGE_BOTTOM;

    @Test
    public void testFactoriesAndImmutability() {
        WebContentPaneFrameSpec single =
                WebContentPaneFrameSpec.forSinglePane(
                        /* drawTopEdge= */ true,
                        /* drawLeftEdge= */ true,
                        /* drawRightEdge= */ false,
                        /* topLeftRadiusPx= */ 8f,
                        /* topRightRadiusPx= */ 0f,
                        /* bottomLeftRadiusPx= */ 16f,
                        /* useRailSurfaceForBottomLeft= */ true);
        assertNull(single.getBounds());
        assertTrue(single.shouldDrawTopEdge());
        assertTrue(single.shouldDrawLeftEdge());
        assertFalse(single.shouldDrawRightEdge());
        assertFalse(single.shouldDrawBottomEdge());
        assertEquals(8f, single.getTopLeftRadiusPx(), EPSILON);
        assertEquals(0f, single.getTopRightRadiusPx(), EPSILON);
        assertEquals(16f, single.getBottomLeftRadiusPx(), EPSILON);
        assertEquals(0f, single.getBottomRightRadiusPx(), EPSILON);
        assertTrue(single.shouldUseRailSurfaceForBottomLeft());
        assertEquals(OutlineStyle.DEFAULT, single.getOutlineStyle());
        assertFalse(single.isEmpty());

        Rect inputBounds = new Rect(10, 20, 410, 620);
        WebContentPaneFrameSpec split =
                WebContentPaneFrameSpec.forSplitPane(
                        inputBounds, /* cornerRadiusPx= */ 8f, OutlineStyle.SPLIT_ACTIVE);
        // Mutating the caller's Rect must not mutate the spec.
        inputBounds.set(0, 0, 1, 1);
        assertEquals(new Rect(10, 20, 410, 620), split.getBounds());
        // Mutating the returned Rect must not mutate the spec.
        Rect returned = split.getBounds();
        returned.set(99, 99, 100, 100);
        assertEquals(new Rect(10, 20, 410, 620), split.getBounds());
        assertTrue(split.shouldDrawTopEdge());
        assertTrue(split.shouldDrawLeftEdge());
        assertTrue(split.shouldDrawRightEdge());
        assertTrue(split.shouldDrawBottomEdge());
        assertEquals(8f, split.getTopLeftRadiusPx(), EPSILON);
        assertEquals(8f, split.getTopRightRadiusPx(), EPSILON);
        assertEquals(8f, split.getBottomLeftRadiusPx(), EPSILON);
        assertEquals(8f, split.getBottomRightRadiusPx(), EPSILON);
        assertFalse(split.shouldUseRailSurfaceForBottomLeft());
        assertEquals(OutlineStyle.SPLIT_ACTIVE, split.getOutlineStyle());
    }

    @Test
    public void testEqualityAndHashCode() {
        Rect bounds = new Rect(0, 0, 200, 300);
        float[] radii = {8f, 8f, 8f, 8f};
        WebContentPaneFrameSpec base =
                WebContentPaneFrameSpec.forSplitPane(
                        bounds, /* cornerRadiusPx= */ 8f, OutlineStyle.SPLIT_ACTIVE);
        WebContentPaneFrameSpec equalCopy =
                WebContentPaneFrameSpec.forSplitPane(
                        new Rect(0, 0, 200, 300),
                        /* cornerRadiusPx= */ 8f,
                        OutlineStyle.SPLIT_ACTIVE);

        assertEquals(base, equalCopy);
        assertEquals(base.hashCode(), equalCopy.hashCode());

        // Negative and -0.0f radii normalize to 0f.
        WebContentPaneFrameSpec zeroSpec =
                WebContentPaneFrameSpec.forSinglePane(
                        /* drawTopEdge= */ false,
                        /* drawLeftEdge= */ false,
                        /* drawRightEdge= */ false,
                        /* topLeftRadiusPx= */ 0f,
                        /* topRightRadiusPx= */ 0f,
                        /* bottomLeftRadiusPx= */ 0f,
                        /* useRailSurfaceForBottomLeft= */ false);
        WebContentPaneFrameSpec negZeroSpec =
                WebContentPaneFrameSpec.forSinglePane(
                        /* drawTopEdge= */ false,
                        /* drawLeftEdge= */ false,
                        /* drawRightEdge= */ false,
                        /* topLeftRadiusPx= */ -0f,
                        /* topRightRadiusPx= */ -5f,
                        /* bottomLeftRadiusPx= */ -1f,
                        /* useRailSurfaceForBottomLeft= */ false);
        assertTrue(zeroSpec.isEmpty());
        assertTrue(negZeroSpec.isEmpty());
        assertEquals(zeroSpec, negZeroSpec);
        assertEquals(zeroSpec.hashCode(), negZeroSpec.hashCode());

        // Differing any single field breaks equality.
        WebContentPaneFrameSpec[] variants = {
            spec(
                    new Rect(1, 0, 200, 300),
                    ALL_EDGES,
                    radii,
                    /* useRail= */ false,
                    OutlineStyle.SPLIT_ACTIVE),
            spec(
                    bounds,
                    ALL_EDGES & ~EDGE_TOP,
                    radii,
                    /* useRail= */ false,
                    OutlineStyle.SPLIT_ACTIVE),
            spec(
                    bounds,
                    ALL_EDGES & ~EDGE_LEFT,
                    radii,
                    /* useRail= */ false,
                    OutlineStyle.SPLIT_ACTIVE),
            spec(
                    bounds,
                    ALL_EDGES & ~EDGE_RIGHT,
                    radii,
                    /* useRail= */ false,
                    OutlineStyle.SPLIT_ACTIVE),
            spec(
                    bounds,
                    ALL_EDGES & ~EDGE_BOTTOM,
                    radii,
                    /* useRail= */ false,
                    OutlineStyle.SPLIT_ACTIVE),
            spec(
                    bounds,
                    ALL_EDGES,
                    new float[] {4f, 8f, 8f, 8f},
                    /* useRail= */ false,
                    OutlineStyle.SPLIT_ACTIVE),
            spec(
                    bounds,
                    ALL_EDGES,
                    new float[] {8f, 4f, 8f, 8f},
                    /* useRail= */ false,
                    OutlineStyle.SPLIT_ACTIVE),
            spec(
                    bounds,
                    ALL_EDGES,
                    new float[] {8f, 8f, 4f, 8f},
                    /* useRail= */ false,
                    OutlineStyle.SPLIT_ACTIVE),
            spec(
                    bounds,
                    ALL_EDGES,
                    new float[] {8f, 8f, 8f, 4f},
                    /* useRail= */ false,
                    OutlineStyle.SPLIT_ACTIVE),
            spec(bounds, ALL_EDGES, radii, /* useRail= */ true, OutlineStyle.SPLIT_ACTIVE),
            spec(bounds, ALL_EDGES, radii, /* useRail= */ false, OutlineStyle.SPLIT_INACTIVE),
        };
        for (WebContentPaneFrameSpec variant : variants) {
            assertNotEquals(base, variant);
        }
    }

    private static WebContentPaneFrameSpec spec(
            Rect bounds, int edgeMask, float[] radii, boolean useRail, @OutlineStyle int style) {
        return new WebContentPaneFrameSpec(
                bounds,
                (edgeMask & EDGE_TOP) != 0,
                (edgeMask & EDGE_LEFT) != 0,
                (edgeMask & EDGE_RIGHT) != 0,
                (edgeMask & EDGE_BOTTOM) != 0,
                radii[0],
                radii[1],
                radii[2],
                radii[3],
                useRail,
                style);
    }
}
