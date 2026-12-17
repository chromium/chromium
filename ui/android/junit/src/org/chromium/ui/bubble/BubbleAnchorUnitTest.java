// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.bubble;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;

import android.graphics.Rect;
import android.view.View;

import androidx.test.core.app.ApplicationProvider;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.ui.widget.RectProvider;

/** Unit tests for {@link BubbleAnchor}. */
@RunWith(BaseRobolectricTestRunner.class)
public class BubbleAnchorUnitTest {
    @Test
    public void testFromSlot() {
        int[] slots = {
            BubbleAnchorSlot.TOP_CENTER,
            BubbleAnchorSlot.LOCATION_BAR_STATUS_ICON,
            BubbleAnchorSlot.MENU_BUTTON,
            BubbleAnchorSlot.SHARE_BUTTON,
            BubbleAnchorSlot.BOOKMARK_BUTTON,
        };
        for (@BubbleAnchorSlot int slot : slots) {
            BubbleAnchor anchor = BubbleAnchor.fromSlot(slot);
            assertEquals(slot, anchor.getSlot());
            assertNull(anchor.getWindowRectDp());
            assertNull(anchor.getView());
            assertNull(anchor.getRectProvider());
        }
    }

    @Test
    public void testFromWindowRectDp_defensiveCopy() {
        Rect input = new Rect(10, 20, 110, 80);
        BubbleAnchor anchor = BubbleAnchor.fromWindowRectDp(input);

        assertEquals(BubbleAnchorSlot.TOP_CENTER, anchor.getSlot());
        assertNull(anchor.getView());
        assertNull(anchor.getRectProvider());
        assertEquals(new Rect(10, 20, 110, 80), anchor.getWindowRectDp());

        // Mutating the input rect after construction must not affect the stored rect.
        input.set(0, 0, 1, 1);
        Rect returned = anchor.getWindowRectDp();
        assertNotNull(returned);
        assertEquals(new Rect(10, 20, 110, 80), returned);

        // Mutating the returned rect must not affect subsequent reads.
        returned.set(5, 5, 6, 6);
        assertEquals(new Rect(10, 20, 110, 80), anchor.getWindowRectDp());
    }

    @Test
    public void testFromView() {
        View view = new View(ApplicationProvider.getApplicationContext());
        BubbleAnchor anchor = BubbleAnchor.fromView(view);

        assertEquals(BubbleAnchorSlot.TOP_CENTER, anchor.getSlot());
        assertNull(anchor.getWindowRectDp());
        assertSame(view, anchor.getView());
        assertNull(anchor.getRectProvider());
    }

    @Test
    public void testFromRectProvider() {
        RectProvider provider = new RectProvider(new Rect(1, 2, 3, 4));
        BubbleAnchor anchor = BubbleAnchor.fromRectProvider(provider);

        assertEquals(BubbleAnchorSlot.TOP_CENTER, anchor.getSlot());
        assertNull(anchor.getWindowRectDp());
        assertNull(anchor.getView());
        assertSame(provider, anchor.getRectProvider());
    }
}
