// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.fusebox;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;

import android.app.Activity;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.View;
import android.view.View.MeasureSpec;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.ui.base.MotionEventTestUtils;
import org.chromium.ui.base.TestActivity;

/** Unit tests for {@link FuseboxScrollView}. */
@RunWith(BaseRobolectricTestRunner.class)
public class FuseboxScrollViewUnitTest {
    private static final int WIDTH = 500;
    private static final int HEIGHT = 1000;
    // Shorter than HEIGHT, so the content can't scroll.
    private static final int ROW_HEIGHT = 800;

    private FuseboxScrollView mScrollView;
    private View mRow;
    private int mSwipeDownCount;
    private int mRowClickCount;
    private long mEventTime;

    @Before
    public void setUp() {
        Activity activity = Robolectric.buildActivity(TestActivity.class).setup().get();
        mRow = new View(activity);
        mRow.setMinimumHeight(ROW_HEIGHT);
        mRow.setOnClickListener(v -> mRowClickCount++);
        mScrollView = new FuseboxScrollView(activity, /* attrs= */ null);
        mScrollView.addView(mRow);
        mScrollView.setOnSwipeDownListener(() -> mSwipeDownCount++);

        // Attaching to a window creates the GestureDetector.
        activity.setContentView(mScrollView);
        ShadowLooper.idleMainLooper();
        mScrollView.measure(
                MeasureSpec.makeMeasureSpec(WIDTH, MeasureSpec.EXACTLY),
                MeasureSpec.makeMeasureSpec(HEIGHT, MeasureSpec.EXACTLY));
        mScrollView.layout(0, 0, WIDTH, HEIGHT);
    }

    /** Flings down with one finger, starting and ending on the row. */
    private void flingDown() {
        dispatch(MotionEvent.ACTION_DOWN, /* pointerCount= */ 1, /* y= */ 100);
        dispatch(MotionEvent.ACTION_MOVE, /* pointerCount= */ 1, /* y= */ 160);
        dispatch(MotionEvent.ACTION_MOVE, /* pointerCount= */ 1, /* y= */ 300);
        dispatch(MotionEvent.ACTION_MOVE, /* pointerCount= */ 1, /* y= */ 500);
        dispatch(MotionEvent.ACTION_UP, /* pointerCount= */ 1, /* y= */ 500);
    }

    /** Dispatches an event with {@code pointerCount} fingers at {@code y}. */
    private void dispatch(int action, int pointerCount, float y) {
        mEventTime += 16;
        MotionEvent event =
                MotionEvent.obtain(
                        /* downTime= */ 0,
                        mEventTime,
                        action,
                        pointerCount,
                        MotionEventTestUtils.getToolTypeFingerProperties(pointerCount),
                        MotionEventTestUtils.getPointerCoords(pointerCount, /* x= */ 100, y),
                        /* metaState= */ 0,
                        /* buttonState= */ 0,
                        /* xPrecision= */ 1f,
                        /* yPrecision= */ 1f,
                        /* deviceId= */ 0,
                        /* edgeFlags= */ 0,
                        InputDevice.SOURCE_TOUCHSCREEN,
                        /* flags= */ 0);
        mScrollView.dispatchTouchEvent(event);
        event.recycle();
    }

    @Test
    public void testFlingDown_dismissesWithoutClickingRow() {
        flingDown();
        ShadowLooper.idleMainLooper();

        assertEquals(1, mSwipeDownCount);
        assertEquals(0, mRowClickCount);
    }

    @Test
    public void testFlingDown_childDisallowsIntercept_doesNotDismiss() {
        // The child claims the drag and stops the scroll view from intercepting it.
        mRow.setOnTouchListener(
                (v, event) -> {
                    v.getParent().requestDisallowInterceptTouchEvent(true);
                    return true;
                });

        flingDown();

        assertEquals(0, mSwipeDownCount);
    }

    @Test
    public void testSlowDragDown_doesNotClickRow() {
        dispatch(MotionEvent.ACTION_DOWN, /* pointerCount= */ 1, /* y= */ 100);
        dispatch(MotionEvent.ACTION_MOVE, /* pointerCount= */ 1, /* y= */ 160);
        dispatch(MotionEvent.ACTION_MOVE, /* pointerCount= */ 1, /* y= */ 220);
        // Hold still before lifting so that the release isn't a fling.
        mEventTime += 500;
        dispatch(MotionEvent.ACTION_MOVE, /* pointerCount= */ 1, /* y= */ 220);
        dispatch(MotionEvent.ACTION_UP, /* pointerCount= */ 1, /* y= */ 220);
        ShadowLooper.idleMainLooper();

        assertEquals(0, mSwipeDownCount);
        assertEquals(0, mRowClickCount);
    }

    @Test
    public void testTwoFingerSwipeDown_contentCannotScroll_dismissesWithoutCrash() {
        // The crash needs content that can't scroll.
        assertFalse(mScrollView.canScrollVertically(/* direction= */ 1));

        // Marks an action as being about the second finger.
        int secondPointer = 1 << MotionEvent.ACTION_POINTER_INDEX_SHIFT;

        // Two fingers land on the row and drag down.
        dispatch(MotionEvent.ACTION_DOWN, /* pointerCount= */ 1, /* y= */ 100);
        dispatch(
                MotionEvent.ACTION_POINTER_DOWN | secondPointer,
                /* pointerCount= */ 2,
                /* y= */ 100);
        dispatch(MotionEvent.ACTION_MOVE, /* pointerCount= */ 2, /* y= */ 200);
        dispatch(MotionEvent.ACTION_MOVE, /* pointerCount= */ 2, /* y= */ 400);

        // The second finger lifts. ScrollView used to throw here: it was sent a gesture it wasn't
        // tracking.
        dispatch(
                MotionEvent.ACTION_POINTER_UP | secondPointer, /* pointerCount= */ 2, /* y= */ 400);

        // The first finger flings down.
        dispatch(MotionEvent.ACTION_MOVE, /* pointerCount= */ 1, /* y= */ 600);
        dispatch(MotionEvent.ACTION_UP, /* pointerCount= */ 1, /* y= */ 600);

        assertEquals(1, mSwipeDownCount);
    }
}
