// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ttc;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;

import android.animation.ValueAnimator;
import android.app.Activity;
import android.graphics.Rect;
import android.graphics.drawable.Drawable;
import android.widget.FrameLayout;

import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.test.BaseRobolectricTestRunner;

import java.util.concurrent.TimeUnit;

/** Unit tests for {@link TtcPointerMark}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(manifest = Config.NONE)
public class TtcPointerMarkTest {
    private Activity mActivity;
    private FrameLayout mContainer;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mContainer = new FrameLayout(mActivity);
        mActivity.setContentView(mContainer);
    }

    @After
    public void tearDown() {
        ValueAnimator.setDurationScale(1f);
    }

    private static void idleFor(long millis) {
        ShadowLooper.idleMainLooper(millis, TimeUnit.MILLISECONDS);
    }

    @Test
    public void testShowsRingAroundPoint() {
        Drawable ring = TtcPointerMark.showRing(mContainer, mActivity, 200, 300);

        Rect bounds = ring.getBounds();
        assertEquals(200, bounds.centerX());
        assertEquals(300, bounds.centerY());
        int diameter =
                mActivity.getResources().getDimensionPixelSize(R.dimen.ttc_pointer_mark_diameter);
        assertEquals(diameter, bounds.width());
        assertEquals(diameter, bounds.height());
        // A drawable has a callback while it is in a view's overlay.
        assertNotNull(ring.getCallback());
    }

    @Test
    public void testRingStaysThenFadesOut() {
        Drawable ring = TtcPointerMark.showRing(mContainer, mActivity, 200, 300);

        idleFor(TtcPointerMark.HOLD_DURATION_MS - 1);
        assertEquals(255, ring.getAlpha());
        assertNotNull(ring.getCallback());

        idleFor(1 + TtcPointerMark.FADE_DURATION_MS + 100);
        assertEquals(0, ring.getAlpha());
        assertNull(ring.getCallback());
    }

    @Test
    public void testRingStaysWhenAnimationsAreOff() {
        ValueAnimator.setDurationScale(0f);
        Drawable ring = TtcPointerMark.showRing(mContainer, mActivity, 200, 300);

        idleFor(TtcPointerMark.HOLD_DURATION_MS - 1);
        assertEquals(255, ring.getAlpha());
        assertNotNull(ring.getCallback());

        idleFor(100);
        assertNull(ring.getCallback());
    }

    @Test
    public void testRingIsRemovedFromDetachedContainer() {
        Drawable ring = TtcPointerMark.showRing(mContainer, mActivity, 200, 300);
        mActivity.setContentView(new FrameLayout(mActivity));

        idleFor(TtcPointerMark.HOLD_DURATION_MS + TtcPointerMark.FADE_DURATION_MS + 100);
        assertNull(ring.getCallback());
    }

    @Test
    public void testEachPointGetsARing() {
        Drawable first = TtcPointerMark.showRing(mContainer, mActivity, 100, 100);
        Drawable second = TtcPointerMark.showRing(mContainer, mActivity, 400, 250);

        assertNotNull(first.getCallback());
        assertNotNull(second.getCallback());
        assertEquals(400, second.getBounds().centerX());
    }
}
