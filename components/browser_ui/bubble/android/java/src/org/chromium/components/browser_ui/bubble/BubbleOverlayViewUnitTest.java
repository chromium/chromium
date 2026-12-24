// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.bubble;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.robolectric.Robolectric.buildActivity;

import android.app.Activity;
import android.os.Build;
import android.os.Looper;
import android.os.SystemClock;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.PointerIcon;
import android.view.View;
import android.view.View.MeasureSpec;
import android.widget.FrameLayout;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Shadows;

import org.chromium.base.test.BaseRobolectricTestRunner;

import java.util.ArrayList;
import java.util.List;

/** Unit tests for {@link BubbleOverlayView}. */
@RunWith(BaseRobolectricTestRunner.class)
public class BubbleOverlayViewUnitTest {
    private static final int OVERLAY_WIDTH = 800;
    private static final int OVERLAY_HEIGHT = 600;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private BubbleOverlayView.OverlayTouchListener mListener;

    private Activity mActivity;
    private BubbleOverlayView mOverlay;

    @Before
    public void setUp() {
        var activityController = buildActivity(Activity.class);
        activityController.get().setTheme(R.style.Theme_BrowserUI_DayNight);
        mActivity = activityController.setup().get();
        mOverlay = new BubbleOverlayView(mActivity, null);
        mOverlay.setOverlayTouchListener(mListener);
        mActivity.setContentView(
                mOverlay, new FrameLayout.LayoutParams(OVERLAY_WIDTH, OVERLAY_HEIGHT));
        layoutOverlay();
    }

    @Test
    public void testStackedChildren_TopCardContainsTouchAndDoesNotFallThroughToBottom() {
        View bottomChild = addChild(100, 100, 200, 200);
        boolean[] bottomClicked = {false};
        bottomChild.setOnClickListener(v -> bottomClicked[0] = true);
        View topChild = addChild(150, 150, 200, 200);

        MotionEvent overlapDown = obtainEvent(MotionEvent.ACTION_DOWN, 200, 200);
        MotionEvent overlapUp = obtainEvent(MotionEvent.ACTION_UP, 200, 200);
        MotionEvent bottomOnlyDown = obtainEvent(MotionEvent.ACTION_DOWN, 120, 120);
        MotionEvent bottomOnlyUp = obtainEvent(MotionEvent.ACTION_UP, 120, 120);
        try {
            assertTrue(mOverlay.dispatchTouchEvent(overlapDown));
            assertTrue(mOverlay.dispatchTouchEvent(overlapUp));
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            assertFalse(bottomClicked[0]);
            verify(mListener).onBubbleTouched(topChild);
            verify(mListener, never()).onBubbleTouched(bottomChild);
            verify(mListener, never()).onOutsideTouched();

            assertTrue(mOverlay.dispatchTouchEvent(bottomOnlyDown));
            assertTrue(mOverlay.dispatchTouchEvent(bottomOnlyUp));
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            assertTrue(bottomClicked[0]);
            verify(mListener).onBubbleTouched(bottomChild);
            verify(mListener, never()).onOutsideTouched();
        } finally {
            overlapDown.recycle();
            overlapUp.recycle();
            bottomOnlyDown.recycle();
            bottomOnlyUp.recycle();
        }
    }

    @Test
    public void testChildHit_SkipsGoneAndInvisibleTopChildren() {
        View visibleChild = addChild(100, 100, 200, 200);
        View invisibleTopChild = addChild(100, 100, 200, 200);
        View goneTopChild = addChild(100, 100, 200, 200);
        // Set visibility after layout so both hidden children still hold overlapping hit rects.
        invisibleTopChild.setVisibility(View.INVISIBLE);
        goneTopChild.setVisibility(View.GONE);

        MotionEvent down = obtainEvent(MotionEvent.ACTION_DOWN, 200, 200);
        MotionEvent up = obtainEvent(MotionEvent.ACTION_UP, 200, 200);
        MotionEvent allHiddenDown = obtainEvent(MotionEvent.ACTION_DOWN, 200, 200);
        try {
            assertTrue(mOverlay.dispatchTouchEvent(down));
            assertTrue(mOverlay.dispatchTouchEvent(up));
            verify(mListener).onBubbleTouched(visibleChild);
            verify(mListener, never()).onBubbleTouched(invisibleTopChild);
            verify(mListener, never()).onBubbleTouched(goneTopChild);
            verify(mListener, never()).onOutsideTouched();

            // When all children are non-visible, a tap at the same point counts as outside.
            visibleChild.setVisibility(View.INVISIBLE);
            assertFalse(mOverlay.dispatchTouchEvent(allHiddenDown));
            verify(mListener).onOutsideTouched();
        } finally {
            down.recycle();
            up.recycle();
            allHiddenDown.recycle();
        }
    }

    @Test
    public void testCardGesture_ConsumedThroughMoveAndUp_ThenOutsideTapPassesThrough() {
        View child = addChild(100, 100, 200, 200);

        MotionEvent down = obtainEvent(MotionEvent.ACTION_DOWN, 200, 200);
        MotionEvent move = obtainEvent(MotionEvent.ACTION_MOVE, 210, 210);
        MotionEvent up = obtainEvent(MotionEvent.ACTION_UP, 210, 210);
        MotionEvent outsideDown = obtainEvent(MotionEvent.ACTION_DOWN, 20, 20);
        try {
            assertTrue(mOverlay.dispatchTouchEvent(down));
            assertTrue(mOverlay.dispatchTouchEvent(move));
            assertTrue(mOverlay.dispatchTouchEvent(up));
            verify(mListener).onBubbleTouched(child);

            // Subsequent outside tap passes through and notifies listener.
            assertFalse(mOverlay.dispatchTouchEvent(outsideDown));
            verify(mListener).onOutsideTouched();
        } finally {
            down.recycle();
            move.recycle();
            up.recycle();
            outsideDown.recycle();
        }
    }

    @Test
    public void testCardGesture_ConsumedThroughCancel_ThenOutsideTapPassesThrough() {
        View child = addChild(100, 100, 200, 200);

        MotionEvent down = obtainEvent(MotionEvent.ACTION_DOWN, 200, 200);
        MotionEvent move = obtainEvent(MotionEvent.ACTION_MOVE, 205, 205);
        MotionEvent cancel = obtainEvent(MotionEvent.ACTION_CANCEL, 205, 205);
        MotionEvent outsideDown = obtainEvent(MotionEvent.ACTION_DOWN, 20, 20);
        try {
            assertTrue(mOverlay.dispatchTouchEvent(down));
            assertTrue(mOverlay.dispatchTouchEvent(move));
            assertTrue(mOverlay.dispatchTouchEvent(cancel));
            verify(mListener).onBubbleTouched(child);

            assertFalse(mOverlay.dispatchTouchEvent(outsideDown));
            verify(mListener).onOutsideTouched();
        } finally {
            down.recycle();
            move.recycle();
            cancel.recycle();
            outsideDown.recycle();
        }
    }

    @Test
    public void testRightClickInsideChild_ConsumedByOverlayAndResetsState() {
        View child = addChild(100, 100, 200, 200);

        MotionEvent rightDown = obtainMouseEvent(MotionEvent.ACTION_DOWN, 200, 200);
        rightDown.setButtonState(MotionEvent.BUTTON_SECONDARY);
        MotionEvent rightUp = obtainMouseEvent(MotionEvent.ACTION_UP, 200, 200);
        MotionEvent outsideDown = obtainEvent(MotionEvent.ACTION_DOWN, 20, 20);
        try {
            assertTrue(mOverlay.dispatchTouchEvent(rightDown));
            assertTrue(mOverlay.dispatchTouchEvent(rightUp));
            verify(mListener).onBubbleTouched(child);
            verify(mListener, never()).onOutsideTouched();

            assertFalse(mOverlay.dispatchTouchEvent(outsideDown));
            verify(mListener).onOutsideTouched();
        } finally {
            rightDown.recycle();
            rightUp.recycle();
            outsideDown.recycle();
        }
    }

    @Test
    public void testClickableChildGesture_DeliveredToChildAndClearsFlagOnUpAndCancel() {
        View clickableChild = addChild(100, 100, 200, 200);
        boolean[] clicked = {false};
        clickableChild.setOnClickListener(v -> clicked[0] = true);

        MotionEvent down1 = obtainEvent(MotionEvent.ACTION_DOWN, 200, 200);
        MotionEvent up1 = obtainEvent(MotionEvent.ACTION_UP, 200, 200);
        MotionEvent down2 = obtainEvent(MotionEvent.ACTION_DOWN, 200, 200);
        MotionEvent cancel2 = obtainEvent(MotionEvent.ACTION_CANCEL, 200, 200);
        MotionEvent outsideDown = obtainEvent(MotionEvent.ACTION_DOWN, 20, 20);
        try {
            assertTrue(mOverlay.dispatchTouchEvent(down1));
            assertTrue(mOverlay.dispatchTouchEvent(up1));
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            assertTrue(clicked[0]);

            assertTrue(mOverlay.dispatchTouchEvent(down2));
            assertTrue(mOverlay.dispatchTouchEvent(cancel2));
            assertFalse(mOverlay.dispatchTouchEvent(outsideDown));
            verify(mListener).onOutsideTouched();
        } finally {
            down1.recycle();
            up1.recycle();
            down2.recycle();
            cancel2.recycle();
            outsideDown.recycle();
        }
    }

    @Test
    public void testOutsideTap_DispatchesOnOutsideTouchedAndPassesThrough() {
        addChild(100, 100, 200, 200);

        MotionEvent down = obtainEvent(MotionEvent.ACTION_DOWN, 20, 20);
        MotionEvent move = obtainEvent(MotionEvent.ACTION_MOVE, 25, 25);
        MotionEvent up = obtainEvent(MotionEvent.ACTION_UP, 25, 25);
        try {
            assertFalse(mOverlay.dispatchTouchEvent(down));
            assertFalse(mOverlay.dispatchTouchEvent(move));
            assertFalse(mOverlay.dispatchTouchEvent(up));
            verify(mListener).onOutsideTouched();
            verify(mListener, never()).onBubbleTouched(mOverlay.getChildAt(0));
        } finally {
            down.recycle();
            move.recycle();
            up.recycle();
        }
    }

    @Test
    public void testEmptyOverlay_DoesNotInvokeOnOutsideTouched() {
        assertEquals(0, mOverlay.getChildCount());

        MotionEvent down = obtainEvent(MotionEvent.ACTION_DOWN, 50, 50);
        try {
            assertFalse(mOverlay.dispatchTouchEvent(down));
            verifyNoInteractions(mListener);
        } finally {
            down.recycle();
        }
    }

    @Test
    public void testGenericMotionEvents_ConsumedInsideVisibleChildAndPassThroughOutside() {
        addChild(100, 100, 200, 200);
        View invisibleChild = addChild(400, 100, 100, 200);
        invisibleChild.setVisibility(View.INVISIBLE);

        int[] actions = {
            MotionEvent.ACTION_BUTTON_PRESS,
            MotionEvent.ACTION_BUTTON_RELEASE,
            MotionEvent.ACTION_SCROLL,
        };
        for (int action : actions) {
            MotionEvent inside = obtainMouseEvent(action, 200, 200);
            MotionEvent outside = obtainMouseEvent(action, 20, 20);
            MotionEvent overInvisible = obtainMouseEvent(action, 450, 200);
            try {
                assertTrue(
                        "Action " + action + " inside visible child should be consumed.",
                        mOverlay.dispatchGenericMotionEvent(inside));
                assertFalse(
                        "Action " + action + " outside children should pass through.",
                        mOverlay.dispatchGenericMotionEvent(outside));
                assertFalse(
                        "Action " + action + " over invisible child should pass through.",
                        mOverlay.dispatchGenericMotionEvent(overInvisible));
            } finally {
                inside.recycle();
                outside.recycle();
                overInvisible.recycle();
            }
        }
    }

    @Test
    public void testHoverEvent_ConsumedInsideVisibleChildAndPassesThroughOutside() {
        addChild(100, 100, 200, 200);
        View invisibleChild = addChild(400, 100, 100, 200);
        invisibleChild.setVisibility(View.INVISIBLE);

        MotionEvent inside = obtainMouseEvent(MotionEvent.ACTION_HOVER_MOVE, 200, 200);
        MotionEvent outside = obtainMouseEvent(MotionEvent.ACTION_HOVER_MOVE, 20, 20);
        MotionEvent overInvisible = obtainMouseEvent(MotionEvent.ACTION_HOVER_MOVE, 450, 200);
        try {
            assertTrue(mOverlay.dispatchGenericMotionEvent(inside));
            assertFalse(mOverlay.dispatchGenericMotionEvent(outside));
            assertFalse(mOverlay.dispatchGenericMotionEvent(overInvisible));
        } finally {
            inside.recycle();
            outside.recycle();
            overInvisible.recycle();
        }
    }

    @Test
    public void testResolvePointerIcon_ResolvesInsideVisibleChildAndNullOutside() {
        View visibleChild = addChild(100, 100, 200, 200);
        View invisibleChild = addChild(400, 100, 100, 200);
        invisibleChild.setVisibility(View.INVISIBLE);

        MotionEvent inside = obtainMouseEvent(MotionEvent.ACTION_HOVER_MOVE, 200, 200);
        MotionEvent outside = obtainMouseEvent(MotionEvent.ACTION_HOVER_MOVE, 20, 20);
        MotionEvent overInvisible = obtainMouseEvent(MotionEvent.ACTION_HOVER_MOVE, 450, 200);
        MotionEvent stylusInside = obtainEvent(MotionEvent.ACTION_HOVER_MOVE, 200, 200);
        stylusInside.setSource(InputDevice.SOURCE_STYLUS);
        try {
            PointerIcon arrowIcon = PointerIcon.getSystemIcon(mActivity, PointerIcon.TYPE_ARROW);
            assertEquals(arrowIcon, mOverlay.onResolvePointerIcon(inside, 0));
            assertNull(mOverlay.onResolvePointerIcon(outside, 0));
            assertNull(mOverlay.onResolvePointerIcon(overInvisible, 0));
            // Android 14+ restricts View.setPointerIcon() to SOURCE_MOUSE, preserving default
            // stylus hover behavior (no mouse arrow).
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
                assertNull(mOverlay.onResolvePointerIcon(stylusInside, 0));
            }

            // Child-provided pointer icon takes precedence over the default arrow fallback.
            PointerIcon handIcon = PointerIcon.getSystemIcon(mActivity, PointerIcon.TYPE_HAND);
            visibleChild.setPointerIcon(handIcon);
            assertEquals(handIcon, mOverlay.onResolvePointerIcon(inside, 0));
        } finally {
            inside.recycle();
            outside.recycle();
            overInvisible.recycle();
            stylusInside.recycle();
        }
    }

    @Test
    public void testStackedChildren_ScrollBlockedFromOccludedChildAndDeliveredToTopChild() {
        FrameLayout bottomCard = addCardWithInnerView(100, 100, 200, 200);
        FrameLayout topCard = addCardWithInnerView(150, 150, 200, 200);

        boolean[] bottomCalled = {false};
        bottomCard
                .getChildAt(0)
                .setOnGenericMotionListener(
                        (v, ev) -> {
                            bottomCalled[0] = true;
                            return true;
                        });

        boolean[] topHandled = {false};
        boolean[] topCalled = {false};
        float[] topLocalCoords = new float[2];
        topCard.getChildAt(0)
                .setOnGenericMotionListener(
                        (v, ev) -> {
                            topCalled[0] = true;
                            topLocalCoords[0] = ev.getX();
                            topLocalCoords[1] = ev.getY();
                            return topHandled[0];
                        });

        MotionEvent scrollOverNonScrollableTop =
                obtainMouseEvent(MotionEvent.ACTION_SCROLL, 200, 220);
        MotionEvent scrollOverScrollableTop = obtainMouseEvent(MotionEvent.ACTION_SCROLL, 200, 220);
        try {
            // Non-scrollable top card: card root listener still consumes scroll and blocks
            // occluded card.
            assertTrue(mOverlay.dispatchGenericMotionEvent(scrollOverNonScrollableTop));
            assertTrue(topCalled[0]);
            assertFalse(bottomCalled[0]);
            assertEquals(50f, topLocalCoords[0], 0.01f);
            assertEquals(70f, topLocalCoords[1], 0.01f);

            // Scrollable inner view: receives event with card-local coordinates; bottom stays
            // untouched.
            topCalled[0] = false;
            topHandled[0] = true;
            topLocalCoords[0] = -1f;
            topLocalCoords[1] = -1f;
            assertTrue(mOverlay.dispatchGenericMotionEvent(scrollOverScrollableTop));
            assertTrue(topCalled[0]);
            assertFalse(bottomCalled[0]);
            assertEquals(50f, topLocalCoords[0], 0.01f);
            assertEquals(70f, topLocalCoords[1], 0.01f);
        } finally {
            scrollOverNonScrollableTop.recycle();
            scrollOverScrollableTop.recycle();
        }
    }

    @Test
    public void testStackedChildren_ButtonPressAndReleaseDoNotLeakToOccludedChild() {
        FrameLayout bottomCard = addCardWithInnerView(100, 100, 200, 200);
        FrameLayout topCard = addCardWithInnerView(150, 150, 200, 200);

        boolean[] bottomCalled = {false};
        bottomCard
                .getChildAt(0)
                .setOnGenericMotionListener(
                        (v, ev) -> {
                            bottomCalled[0] = true;
                            return true;
                        });

        int[] topEventCount = {0};
        topCard.getChildAt(0)
                .setOnGenericMotionListener(
                        (v, ev) -> {
                            topEventCount[0]++;
                            return false;
                        });

        int[] buttons = {MotionEvent.BUTTON_PRIMARY, MotionEvent.BUTTON_TERTIARY};
        for (int button : buttons) {
            MotionEvent down = obtainMouseEvent(MotionEvent.ACTION_DOWN, 200, 200);
            down.setButtonState(button);
            MotionEvent press = obtainMouseEvent(MotionEvent.ACTION_BUTTON_PRESS, 200, 200);
            press.setActionButton(button);
            press.setButtonState(button);
            MotionEvent release = obtainMouseEvent(MotionEvent.ACTION_BUTTON_RELEASE, 200, 200);
            release.setActionButton(button);
            release.setButtonState(0);
            MotionEvent up = obtainMouseEvent(MotionEvent.ACTION_UP, 200, 200);
            try {
                assertTrue(mOverlay.dispatchTouchEvent(down));
                assertTrue(
                        "Button press should be consumed over top card.",
                        mOverlay.dispatchGenericMotionEvent(press));
                assertTrue(
                        "Button release should be consumed over top card.",
                        mOverlay.dispatchGenericMotionEvent(release));
                assertTrue(mOverlay.dispatchTouchEvent(up));
                assertFalse("Occluded lower card must not receive button events.", bottomCalled[0]);
            } finally {
                down.recycle();
                press.recycle();
                release.recycle();
                up.recycle();
            }
        }
        assertEquals(2 * buttons.length, topEventCount[0]);
    }

    @Test
    public void testStackedChildren_ResolvePointerIconDoesNotFallThroughToOccludedChild() {
        View bottomChild = addChild(100, 100, 200, 200);
        View topChild = addChild(150, 150, 200, 200);

        PointerIcon defaultIcon = PointerIcon.getSystemIcon(mActivity, PointerIcon.TYPE_DEFAULT);
        PointerIcon textIcon = PointerIcon.getSystemIcon(mActivity, PointerIcon.TYPE_TEXT);
        PointerIcon handIcon = PointerIcon.getSystemIcon(mActivity, PointerIcon.TYPE_HAND);
        bottomChild.setPointerIcon(textIcon);

        MotionEvent overlapHover = obtainMouseEvent(MotionEvent.ACTION_HOVER_MOVE, 200, 200);
        MotionEvent bottomOnlyHover = obtainMouseEvent(MotionEvent.ACTION_HOVER_MOVE, 120, 120);
        try {
            // Top child returns null -> falls back to TYPE_DEFAULT instead of occluded text icon.
            assertEquals(defaultIcon, mOverlay.onResolvePointerIcon(overlapHover, 0));
            assertEquals(textIcon, mOverlay.onResolvePointerIcon(bottomOnlyHover, 0));

            // Top child returns its own custom icon when configured.
            topChild.setPointerIcon(handIcon);
            assertEquals(handIcon, mOverlay.onResolvePointerIcon(overlapHover, 0));
        } finally {
            overlapHover.recycle();
            bottomOnlyHover.recycle();
        }
    }

    @Test
    public void testNullListener_HandlesChildAndOutsideTouchesSafely() {
        BubbleOverlayView overlay = new BubbleOverlayView(mActivity);
        overlay.setOverlayTouchListener(null);
        View child = new View(mActivity);
        child.setClickable(true);
        child.setContextClickable(true);
        FrameLayout.LayoutParams lp =
                new FrameLayout.LayoutParams(200, 200, Gravity.TOP | Gravity.LEFT);
        lp.leftMargin = 100;
        lp.topMargin = 100;
        overlay.addView(child, lp);
        overlay.measure(
                MeasureSpec.makeMeasureSpec(OVERLAY_WIDTH, MeasureSpec.EXACTLY),
                MeasureSpec.makeMeasureSpec(OVERLAY_HEIGHT, MeasureSpec.EXACTLY));
        overlay.layout(0, 0, OVERLAY_WIDTH, OVERLAY_HEIGHT);

        MotionEvent childDown = obtainEvent(MotionEvent.ACTION_DOWN, 200, 200);
        MotionEvent childUp = obtainEvent(MotionEvent.ACTION_UP, 200, 200);
        MotionEvent outsideDown = obtainEvent(MotionEvent.ACTION_DOWN, 20, 20);
        try {
            assertTrue(overlay.dispatchTouchEvent(childDown));
            assertTrue(overlay.dispatchTouchEvent(childUp));
            assertFalse(overlay.dispatchTouchEvent(outsideDown));
        } finally {
            childDown.recycle();
            childUp.recycle();
            outsideDown.recycle();
        }
    }

    @Test
    public void testFractionalCoordinatesAtChildEdges_UsesFloorHitTesting() {
        View child = addChild(100, 100, 200, 200);

        float[][] insidePoints = {{299.6f, 200f}, {200f, 299.6f}};
        for (float[] point : insidePoints) {
            MotionEvent down = obtainEvent(MotionEvent.ACTION_DOWN, point[0], point[1]);
            MotionEvent hover = obtainMouseEvent(MotionEvent.ACTION_HOVER_MOVE, point[0], point[1]);
            try {
                assertTrue(mOverlay.dispatchTouchEvent(down));
                assertNotNull(mOverlay.onResolvePointerIcon(hover, 0));
            } finally {
                down.recycle();
                hover.recycle();
            }
        }
        verify(mListener, times(insidePoints.length)).onBubbleTouched(child);
        verify(mListener, never()).onOutsideTouched();

        float[][] outsidePoints = {{99.6f, 200f}, {200f, 99.6f}, {300.0f, 200f}};
        for (float[] point : outsidePoints) {
            MotionEvent down = obtainEvent(MotionEvent.ACTION_DOWN, point[0], point[1]);
            MotionEvent hover = obtainMouseEvent(MotionEvent.ACTION_HOVER_MOVE, point[0], point[1]);
            try {
                assertFalse(mOverlay.dispatchTouchEvent(down));
                assertNull(mOverlay.onResolvePointerIcon(hover, 0));
            } finally {
                down.recycle();
                hover.recycle();
            }
        }
        verify(mListener, times(outsidePoints.length)).onOutsideTouched();
        verify(mListener, times(insidePoints.length)).onBubbleTouched(child);
    }

    @Test
    public void testMultiPointer_PointerDownOnSecondBubbleDoesNotSplitOrNotifyListener() {
        assertFalse(mOverlay.isMotionEventSplittingEnabled());
        View cardA = addChild(50, 50, 200, 200);
        View cardB = addChild(400, 50, 200, 200);
        boolean[] cardBClicked = {false};
        cardA.setClickable(true);
        cardB.setOnClickListener(v -> cardBClicked[0] = true);

        long now = SystemClock.uptimeMillis();
        MotionEvent.PointerProperties p0 = new MotionEvent.PointerProperties();
        p0.id = 0;
        p0.toolType = MotionEvent.TOOL_TYPE_FINGER;
        MotionEvent.PointerProperties p1 = new MotionEvent.PointerProperties();
        p1.id = 1;
        p1.toolType = MotionEvent.TOOL_TYPE_FINGER;

        MotionEvent.PointerCoords c0 = new MotionEvent.PointerCoords();
        c0.x = 100f;
        c0.y = 100f;
        MotionEvent.PointerCoords c1 = new MotionEvent.PointerCoords();
        c1.x = 450f;
        c1.y = 100f;

        MotionEvent down0 = obtainEvent(MotionEvent.ACTION_DOWN, 100, 100);
        MotionEvent pointerDown1 =
                MotionEvent.obtain(
                        now,
                        now,
                        MotionEvent.ACTION_POINTER_DOWN
                                | (1 << MotionEvent.ACTION_POINTER_INDEX_SHIFT),
                        2,
                        new MotionEvent.PointerProperties[] {p0, p1},
                        new MotionEvent.PointerCoords[] {c0, c1},
                        0,
                        0,
                        1f,
                        1f,
                        0,
                        0,
                        InputDevice.SOURCE_TOUCHSCREEN,
                        0);
        MotionEvent pointerUp1 =
                MotionEvent.obtain(
                        now,
                        now,
                        MotionEvent.ACTION_POINTER_UP
                                | (1 << MotionEvent.ACTION_POINTER_INDEX_SHIFT),
                        2,
                        new MotionEvent.PointerProperties[] {p0, p1},
                        new MotionEvent.PointerCoords[] {c0, c1},
                        0,
                        0,
                        1f,
                        1f,
                        0,
                        0,
                        InputDevice.SOURCE_TOUCHSCREEN,
                        0);
        MotionEvent up0 = obtainEvent(MotionEvent.ACTION_UP, 100, 100);
        try {
            assertTrue(mOverlay.dispatchTouchEvent(down0));
            assertTrue(mOverlay.dispatchTouchEvent(pointerDown1));
            assertTrue(mOverlay.dispatchTouchEvent(pointerUp1));
            assertTrue(mOverlay.dispatchTouchEvent(up0));
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            assertFalse(cardBClicked[0]);
            verify(mListener).onBubbleTouched(cardA);
            verify(mListener, never()).onBubbleTouched(cardB);
            verify(mListener, never()).onOutsideTouched();
        } finally {
            down0.recycle();
            pointerDown1.recycle();
            pointerUp1.recycle();
            up0.recycle();
        }
    }

    @Test
    public void testNonPointerGenericMotion_PassesThroughEvenWhenChildCoversOrigin() {
        View child = addChild(0, 0, 200, 200);
        child.setFocusable(true);
        child.requestFocus();

        MotionEvent rotary = obtainEvent(MotionEvent.ACTION_SCROLL, 0f, 0f);
        rotary.setSource(InputDevice.SOURCE_ROTARY_ENCODER);
        MotionEvent joystick = obtainEvent(MotionEvent.ACTION_MOVE, 0f, 0f);
        joystick.setSource(InputDevice.SOURCE_JOYSTICK);
        try {
            assertFalse(mOverlay.dispatchGenericMotionEvent(rotary));
            assertFalse(mOverlay.dispatchGenericMotionEvent(joystick));
        } finally {
            rotary.recycle();
            joystick.recycle();
        }
    }

    @Test
    public void testStackedChildren_HoverBlockedFromOccludedChildAndTransitionsCleanly() {
        View bottomChild = addChild(100, 100, 200, 200);
        bottomChild.setClickable(true);
        View topChild = addChild(150, 150, 200, 200);

        List<Integer> bottomActions = new ArrayList<>();
        bottomChild.setOnHoverListener(
                (v, ev) -> {
                    bottomActions.add(ev.getActionMasked());
                    return true;
                });

        List<Integer> topActions = new ArrayList<>();
        topChild.setOnHoverListener(
                (v, ev) -> {
                    topActions.add(ev.getActionMasked());
                    return false;
                });

        MotionEvent overlapMove = obtainMouseEvent(MotionEvent.ACTION_HOVER_MOVE, 200, 200);
        MotionEvent bottomMove = obtainMouseEvent(MotionEvent.ACTION_HOVER_MOVE, 120, 120);
        MotionEvent outsideMove = obtainMouseEvent(MotionEvent.ACTION_HOVER_MOVE, 20, 20);
        MotionEvent idleExit = obtainMouseEvent(MotionEvent.ACTION_HOVER_EXIT, 20, 20);
        try {
            // Hovering top child consumes hover and does not leak to occluded bottom child.
            assertTrue(mOverlay.dispatchGenericMotionEvent(overlapMove));
            assertTrue(topChild.isHovered());
            assertTrue(bottomActions.isEmpty());
            assertFalse(bottomChild.isHovered());

            // Moving to bottom-only region exits top child and enters bottom child.
            assertTrue(mOverlay.dispatchGenericMotionEvent(bottomMove));
            assertFalse(topChild.isHovered());
            assertEquals(
                    Integer.valueOf(MotionEvent.ACTION_HOVER_EXIT),
                    topActions.get(topActions.size() - 1));
            assertEquals(
                    List.of(MotionEvent.ACTION_HOVER_ENTER, MotionEvent.ACTION_HOVER_MOVE),
                    bottomActions);

            // Moving outside exits bottom child and passes through.
            assertFalse(mOverlay.dispatchGenericMotionEvent(outsideMove));
            assertEquals(
                    Integer.valueOf(MotionEvent.ACTION_HOVER_EXIT),
                    bottomActions.get(bottomActions.size() - 1));

            // HOVER_EXIT with no hovered child passes through.
            assertFalse(mOverlay.dispatchGenericMotionEvent(idleExit));
        } finally {
            overlapMove.recycle();
            bottomMove.recycle();
            outsideMove.recycle();
            idleExit.recycle();
        }
    }

    @Test
    public void testZOrder_HigherElevationLowerIndexWinsDispatch() {
        FrameLayout elevatedCard = addCardWithInnerView(100, 100, 200, 200);
        elevatedCard.setElevation(8f);
        FrameLayout lowerElevationCard = addCardWithInnerView(150, 150, 200, 200);
        lowerElevationCard.setElevation(4f);

        PointerIcon handIcon = PointerIcon.getSystemIcon(mActivity, PointerIcon.TYPE_HAND);
        PointerIcon textIcon = PointerIcon.getSystemIcon(mActivity, PointerIcon.TYPE_TEXT);
        elevatedCard.setPointerIcon(handIcon);
        lowerElevationCard.setPointerIcon(textIcon);

        boolean[] elevatedScrolled = {false};
        boolean[] lowerScrolled = {false};
        elevatedCard
                .getChildAt(0)
                .setOnGenericMotionListener(
                        (v, ev) -> {
                            elevatedScrolled[0] = true;
                            return true;
                        });
        lowerElevationCard
                .getChildAt(0)
                .setOnGenericMotionListener(
                        (v, ev) -> {
                            lowerScrolled[0] = true;
                            return true;
                        });

        MotionEvent down = obtainEvent(MotionEvent.ACTION_DOWN, 200, 200);
        MotionEvent up = obtainEvent(MotionEvent.ACTION_UP, 200, 200);
        MotionEvent scroll = obtainMouseEvent(MotionEvent.ACTION_SCROLL, 200, 200);
        MotionEvent hover = obtainMouseEvent(MotionEvent.ACTION_HOVER_MOVE, 200, 200);
        try {
            assertTrue(mOverlay.dispatchTouchEvent(down));
            assertTrue(mOverlay.dispatchTouchEvent(up));
            verify(mListener).onBubbleTouched(elevatedCard);
            verify(mListener, never()).onBubbleTouched(lowerElevationCard);

            assertTrue(mOverlay.dispatchGenericMotionEvent(scroll));
            assertTrue(elevatedScrolled[0]);
            assertFalse(lowerScrolled[0]);

            assertEquals(handIcon, mOverlay.onResolvePointerIcon(hover, 0));
        } finally {
            down.recycle();
            up.recycle();
            scroll.recycle();
            hover.recycle();
        }
    }

    @Test
    public void testRepeatedScrollInsideChild_PropagatesRequestDisallowInterceptToParent() {
        int[] disallowCount = {0};
        FrameLayout parent =
                new FrameLayout(mActivity) {
                    @Override
                    public void requestDisallowInterceptTouchEvent(boolean disallowIntercept) {
                        super.requestDisallowInterceptTouchEvent(disallowIntercept);
                        if (disallowIntercept) {
                            disallowCount[0]++;
                        }
                    }
                };
        BubbleOverlayView overlay = new BubbleOverlayView(mActivity);
        parent.addView(overlay, new FrameLayout.LayoutParams(OVERLAY_WIDTH, OVERLAY_HEIGHT));
        View scrollableCard = new View(mActivity);
        scrollableCard.setClickable(true);
        scrollableCard.setOnTouchListener(
                (v, ev) -> {
                    if (ev.getActionMasked() == MotionEvent.ACTION_MOVE) {
                        v.getParent().requestDisallowInterceptTouchEvent(true);
                    }
                    return true;
                });
        FrameLayout.LayoutParams cardLp =
                new FrameLayout.LayoutParams(200, 200, Gravity.TOP | Gravity.LEFT);
        cardLp.leftMargin = 100;
        cardLp.topMargin = 100;
        overlay.addView(scrollableCard, cardLp);
        mActivity.setContentView(
                parent, new FrameLayout.LayoutParams(OVERLAY_WIDTH, OVERLAY_HEIGHT));
        parent.measure(
                MeasureSpec.makeMeasureSpec(OVERLAY_WIDTH, MeasureSpec.EXACTLY),
                MeasureSpec.makeMeasureSpec(OVERLAY_HEIGHT, MeasureSpec.EXACTLY));
        parent.layout(0, 0, OVERLAY_WIDTH, OVERLAY_HEIGHT);

        for (int i = 0; i < 2; i++) {
            MotionEvent down = obtainEvent(MotionEvent.ACTION_DOWN, 200, 200);
            MotionEvent move = obtainEvent(MotionEvent.ACTION_MOVE, 200, 180);
            MotionEvent up = obtainEvent(MotionEvent.ACTION_UP, 200, 180);
            try {
                assertTrue(parent.dispatchTouchEvent(down));
                assertTrue(parent.dispatchTouchEvent(move));
                assertTrue(parent.dispatchTouchEvent(up));
            } finally {
                down.recycle();
                move.recycle();
                up.recycle();
            }
        }
        assertEquals(2, disallowCount[0]);
    }

    @Test
    public void testHoveringStylus_ButtonPressAndReleaseContainedAndNoMousePointerIcon() {
        FrameLayout bottomCard = addCardWithInnerView(100, 100, 200, 200);
        FrameLayout topCard = addCardWithInnerView(150, 150, 200, 200);

        boolean[] bottomCalled = {false};
        bottomCard
                .getChildAt(0)
                .setOnGenericMotionListener(
                        (v, ev) -> {
                            bottomCalled[0] = true;
                            return true;
                        });

        List<Integer> topActions = new ArrayList<>();
        topCard.getChildAt(0)
                .setOnGenericMotionListener(
                        (v, ev) -> {
                            topActions.add(ev.getActionMasked());
                            return false;
                        });

        // Hovering stylus sends ACTION_BUTTON_PRESS / ACTION_BUTTON_RELEASE with no ACTION_DOWN.
        MotionEvent press = obtainEvent(MotionEvent.ACTION_BUTTON_PRESS, 200, 200);
        press.setSource(InputDevice.SOURCE_STYLUS);
        press.setActionButton(MotionEvent.BUTTON_STYLUS_PRIMARY);
        press.setButtonState(MotionEvent.BUTTON_STYLUS_PRIMARY);

        MotionEvent release = obtainEvent(MotionEvent.ACTION_BUTTON_RELEASE, 200, 200);
        release.setSource(InputDevice.SOURCE_STYLUS);
        release.setActionButton(MotionEvent.BUTTON_STYLUS_PRIMARY);
        release.setButtonState(0);

        MotionEvent stylusHover = obtainEvent(MotionEvent.ACTION_HOVER_MOVE, 200, 200);
        stylusHover.setSource(InputDevice.SOURCE_STYLUS);
        try {
            assertTrue(mOverlay.dispatchGenericMotionEvent(press));
            assertTrue(mOverlay.dispatchGenericMotionEvent(release));
            assertEquals(
                    List.of(MotionEvent.ACTION_BUTTON_PRESS, MotionEvent.ACTION_BUTTON_RELEASE),
                    topActions);
            assertFalse(bottomCalled[0]);
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
                assertNull(mOverlay.onResolvePointerIcon(stylusHover, 0));
            }
        } finally {
            press.recycle();
            release.recycle();
            stylusHover.recycle();
        }
    }

    private FrameLayout addCardWithInnerView(int left, int top, int width, int height) {
        FrameLayout card = new FrameLayout(mActivity);
        card.setClickable(true);
        card.setContextClickable(true);
        card.addView(
                new View(mActivity),
                new FrameLayout.LayoutParams(
                        FrameLayout.LayoutParams.MATCH_PARENT,
                        FrameLayout.LayoutParams.MATCH_PARENT));
        FrameLayout.LayoutParams lp =
                new FrameLayout.LayoutParams(width, height, Gravity.TOP | Gravity.LEFT);
        lp.leftMargin = left;
        lp.topMargin = top;
        mOverlay.addView(card, lp);
        layoutOverlay();
        return card;
    }

    private View addChild(int left, int top, int width, int height) {
        View child = new View(mActivity);
        child.setClickable(true);
        child.setContextClickable(true);
        FrameLayout.LayoutParams lp =
                new FrameLayout.LayoutParams(width, height, Gravity.TOP | Gravity.LEFT);
        lp.leftMargin = left;
        lp.topMargin = top;
        mOverlay.addView(child, lp);
        layoutOverlay();
        return child;
    }

    private void layoutOverlay() {
        mOverlay.measure(
                MeasureSpec.makeMeasureSpec(OVERLAY_WIDTH, MeasureSpec.EXACTLY),
                MeasureSpec.makeMeasureSpec(OVERLAY_HEIGHT, MeasureSpec.EXACTLY));
        mOverlay.layout(0, 0, OVERLAY_WIDTH, OVERLAY_HEIGHT);
    }

    private static MotionEvent obtainEvent(int action, float x, float y) {
        long now = SystemClock.uptimeMillis();
        return MotionEvent.obtain(now, now, action, x, y, 0);
    }

    private static MotionEvent obtainMouseEvent(int action, float x, float y) {
        MotionEvent event = obtainEvent(action, x, y);
        event.setSource(InputDevice.SOURCE_MOUSE);
        return event;
    }
}
