// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.bubble;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;

/** Unit tests for {@link BubbleSpec}. */
@RunWith(BaseRobolectricTestRunner.class)
public class BubbleSpecUnitTest {
    @Test
    public void testDefaults() {
        BubbleAnchor anchor = BubbleAnchor.fromSlot(BubbleAnchorSlot.SHARE_BUTTON);
        BubbleSpec spec = new BubbleSpec.Builder(anchor).build();

        assertSame(anchor, spec.getAnchor());
        assertTrue(spec.shouldDismissOnNarrowResize());
        assertTrue(spec.isTabScoped());
    }

    @Test
    public void testCustomOptions() {
        BubbleAnchor anchor = BubbleAnchor.fromSlot(BubbleAnchorSlot.LOCATION_BAR_STATUS_ICON);
        BubbleSpec spec =
                new BubbleSpec.Builder(anchor)
                        .setDismissOnNarrowResize(false)
                        .setTabScoped(false)
                        .build();

        assertSame(anchor, spec.getAnchor());
        assertFalse(spec.shouldDismissOnNarrowResize());
        assertFalse(spec.isTabScoped());
    }
}
