// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.suggestions.tile;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.content.Context;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.MotionEvent.PointerCoords;
import android.view.MotionEvent.PointerProperties;
import android.view.View;
import android.view.View.MeasureSpec;
import android.view.ViewConfiguration;
import android.widget.FrameLayout;
import android.widget.LinearLayout;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.ntp.NewTabPageUtils.LayoutType;

import java.util.ArrayList;
import java.util.List;

/** Unit tests for {@link MvtHorizontalScrollView}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures({
    ChromeFeatureList.NTP_AURORA,
    ChromeFeatureList.NTP_AURORA_V2 + ":layout_type/" + LayoutType.BESIDE_MVT
})
public class MvtHorizontalScrollViewUnitTest {
    private static final int CONTAINER_WIDTH = 400;
    private static final int CONTAINER_HEIGHT = 400;
    private static final int ROW_HEIGHT = 200;
    private static final int SCROLLABLE_CONTENT_WIDTH = 1000;
    private static final int FITTING_CONTENT_WIDTH = 200;
    private static final float DOWN_X = 200f;
    private static final float DOWN_Y = 50f;
    private static final float SECONDARY_POINTER_X = DOWN_X + 50f;
    private static final int ACTION_POINTER_1_DOWN =
            MotionEvent.ACTION_POINTER_DOWN | (1 << MotionEvent.ACTION_POINTER_INDEX_SHIFT);
    private static final int ACTION_POINTER_1_UP =
            MotionEvent.ACTION_POINTER_UP | (1 << MotionEvent.ACTION_POINTER_INDEX_SHIFT);

    private final List<Integer> mTileTouchActions = new ArrayList<>();
    private InterceptingParent mParent;
    private MvtHorizontalScrollView mScrollView;
    private LinearLayout mContentLayout;
    private View mTileView;
    private int mTouchSlop;
    private int mClickCount;

    /**
     * Acts like the NTP RecyclerView: intercepts a swipe once it moves vertically past the touch
     * slop, unless a child has disallowed interception.
     */
    private static class InterceptingParent extends FrameLayout {
        private final int mTouchSlop;
        private float mDownY;
        boolean mIsBlocked;
        boolean mIntercepted;

        InterceptingParent(Context context, int touchSlop) {
            super(context);
            mTouchSlop = touchSlop;
        }

        @Override
        public void requestDisallowInterceptTouchEvent(boolean disallowIntercept) {
            mIsBlocked = disallowIntercept;
            super.requestDisallowInterceptTouchEvent(disallowIntercept);
        }

        @Override
        public boolean dispatchTouchEvent(MotionEvent event) {
            // ViewGroup clears the disallow flag at the start of every gesture.
            if (event.getActionMasked() == MotionEvent.ACTION_DOWN) mIsBlocked = false;
            return super.dispatchTouchEvent(event);
        }

        @Override
        public boolean onInterceptTouchEvent(MotionEvent event) {
            int action = event.getActionMasked();
            if (action == MotionEvent.ACTION_DOWN) {
                mDownY = event.getY();
                mIntercepted = false;
            } else if (action == MotionEvent.ACTION_MOVE
                    && Math.abs(event.getY() - mDownY) > mTouchSlop) {
                mIntercepted = true;
                return true;
            }
            return false;
        }
    }

    @Before
    public void setUp() {
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();
        mTouchSlop = ViewConfiguration.get(activity).getScaledTouchSlop();

        mParent = new InterceptingParent(activity, mTouchSlop);
        mScrollView = new MvtHorizontalScrollView(activity, null);
        mContentLayout = new LinearLayout(activity);
        mTileView = new View(activity);
        mTileView.setOnClickListener(v -> mClickCount++);
        mTileView.setOnTouchListener(
                (v, event) -> {
                    mTileTouchActions.add(event.getActionMasked());
                    return false;
                });

        mContentLayout.addView(mTileView);
        mScrollView.addView(
                mContentLayout,
                new FrameLayout.LayoutParams(
                        FrameLayout.LayoutParams.WRAP_CONTENT,
                        FrameLayout.LayoutParams.MATCH_PARENT));
        mParent.addView(
                mScrollView,
                new FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, ROW_HEIGHT));
        // Attaches to a window so that posted click and press callbacks run.
        activity.setContentView(mParent);
        measureAndLayout(SCROLLABLE_CONTENT_WIDTH);
    }

    @Test
    public void testTap_clicksTile() {
        assertTapClicksTile();
    }

    @Test
    public void testAllTilesFit_doesNotBlockPage() {
        measureAndLayout(FITTING_CONTENT_WIDTH);

        dispatchTouch(MotionEvent.ACTION_DOWN, DOWN_X / 2, DOWN_Y);
        assertFalse(mParent.mIsBlocked);

        dispatchTouch(MotionEvent.ACTION_MOVE, DOWN_X / 2, DOWN_Y + mTouchSlop * 2);
        assertTrue(mParent.mIntercepted);
    }

    @Test
    public void testSubSlopVerticalMove_staysBlockedAndClicksTile() {
        dispatchTouch(MotionEvent.ACTION_DOWN, DOWN_X, DOWN_Y);
        dispatchTouch(MotionEvent.ACTION_MOVE, DOWN_X, DOWN_Y + mTouchSlop);

        assertTrue(mParent.mIsBlocked);
        assertFalse(mParent.mIntercepted);
        assertFalse(mTileTouchActions.contains(MotionEvent.ACTION_CANCEL));

        dispatchTouch(MotionEvent.ACTION_UP, DOWN_X, DOWN_Y + mTouchSlop);
        ShadowLooper.idleMainLooper();
        assertEquals(1, mClickCount);
    }

    @Test
    public void testDiagonalHorizontalSwipe_staysWithTiles() {
        dispatchTouch(MotionEvent.ACTION_DOWN, DOWN_X, DOWN_Y);
        assertTrue(mParent.mIsBlocked);

        // Mostly horizontal, but the vertical distance alone also exceeds the touch slop.
        dispatchTouch(MotionEvent.ACTION_MOVE, DOWN_X - mTouchSlop * 3, DOWN_Y + mTouchSlop * 2);
        dispatchTouch(MotionEvent.ACTION_MOVE, DOWN_X - mTouchSlop * 4, DOWN_Y + mTouchSlop * 4);
        assertTrue(mParent.mIsBlocked);
        dispatchTouch(MotionEvent.ACTION_UP, DOWN_X - mTouchSlop * 4, DOWN_Y + mTouchSlop * 4);
        ShadowLooper.idleMainLooper();

        assertFalse(mParent.mIntercepted);
        assertTrue(mScrollView.getScrollX() > 0);
        assertEquals(0, mClickCount);
    }

    @Test
    public void testDiagonalHorizontalSwipeOnNonClickableArea_staysWithTiles() {
        // Forces HorizontalScrollView.onTouchEvent() to handle the gesture directly (e.g., touching
        // padding or gaps between tiles) without onInterceptTouchEvent() intercepting.
        mTileView.setClickable(false);

        dispatchTouch(MotionEvent.ACTION_DOWN, DOWN_X, DOWN_Y);
        dispatchTouch(MotionEvent.ACTION_MOVE, DOWN_X - mTouchSlop * 2, DOWN_Y);
        dispatchTouch(MotionEvent.ACTION_MOVE, DOWN_X - mTouchSlop * 2, DOWN_Y + mTouchSlop * 4);
        dispatchTouch(MotionEvent.ACTION_UP, DOWN_X - mTouchSlop * 2, DOWN_Y + mTouchSlop * 4);

        assertTrue(mParent.mIsBlocked);
        assertFalse(mParent.mIntercepted);
        assertTrue(mScrollView.getScrollX() > 0);
    }

    @Test
    public void testScrolledToEnd_diagonalHorizontalSwipeBackStaysWithTiles() {
        int maxScrollX = SCROLLABLE_CONTENT_WIDTH - CONTAINER_WIDTH;
        mScrollView.scrollTo(maxScrollX, 0);
        assertFalse(mScrollView.canScrollHorizontally(1));
        assertTrue(mScrollView.canScrollHorizontally(-1));

        dispatchTouch(MotionEvent.ACTION_DOWN, DOWN_X, DOWN_Y);
        assertTrue(mParent.mIsBlocked);
        dispatchTouch(MotionEvent.ACTION_MOVE, DOWN_X + mTouchSlop * 3, DOWN_Y + mTouchSlop * 2);
        dispatchTouch(MotionEvent.ACTION_MOVE, DOWN_X + mTouchSlop * 4, DOWN_Y + mTouchSlop * 4);
        dispatchTouch(MotionEvent.ACTION_UP, DOWN_X + mTouchSlop * 4, DOWN_Y + mTouchSlop * 4);

        assertFalse(mParent.mIntercepted);
        assertTrue(mScrollView.getScrollX() < maxScrollX);
    }

    @Test
    public void testVerticalSwipe_handsSwipeToPageOnNextMove() {
        float x = DOWN_X + mTouchSlop / 2f;
        dispatchTouch(MotionEvent.ACTION_DOWN, DOWN_X, DOWN_Y);
        dispatchTouch(MotionEvent.ACTION_MOVE, x, DOWN_Y + mTouchSlop * 2);

        // The handoff move releases the page and cancels the tile, but the page can't intercept it.
        assertFalse(mParent.mIsBlocked);
        assertFalse(mParent.mIntercepted);
        assertEquals(
                List.of(MotionEvent.ACTION_DOWN, MotionEvent.ACTION_CANCEL), mTileTouchActions);

        dispatchTouch(MotionEvent.ACTION_MOVE, x, DOWN_Y + mTouchSlop * 3);
        assertTrue(mParent.mIntercepted);

        dispatchTouch(MotionEvent.ACTION_UP, x, DOWN_Y + mTouchSlop * 3);
        ShadowLooper.idleMainLooper();
        assertEquals(0, mClickCount);
        assertEquals(
                List.of(MotionEvent.ACTION_DOWN, MotionEvent.ACTION_CANCEL), mTileTouchActions);

        assertTapClicksTile();
    }

    @Test
    public void testFastVerticalFlick_swallowsUpAndResetsForNextSwipe() {
        // A single move hands the swipe off, then the pointer lifts before the page intercepts.
        dispatchTouch(MotionEvent.ACTION_DOWN, DOWN_X, DOWN_Y);
        dispatchTouch(MotionEvent.ACTION_MOVE, DOWN_X, DOWN_Y + mTouchSlop * 2);
        dispatchTouch(MotionEvent.ACTION_UP, DOWN_X, DOWN_Y + mTouchSlop * 2);
        ShadowLooper.idleMainLooper();

        assertFalse(mParent.mIntercepted);
        assertEquals(0, mClickCount);
        assertEquals(
                List.of(MotionEvent.ACTION_DOWN, MotionEvent.ACTION_CANCEL), mTileTouchActions);

        assertTapClicksTile();
    }

    @Test
    public void testVerticalSwipeAfterStoppingFling_handsSwipeToPage() {
        mScrollView.fling(/* velocityX= */ 1000);

        dispatchTouch(MotionEvent.ACTION_DOWN, DOWN_X, DOWN_Y);
        // Confirms HorizontalScrollView intercepted ACTION_DOWN to stop the fling.
        assertTrue(mTileTouchActions.isEmpty());
        assertTrue(mParent.mIsBlocked);

        dispatchTouch(MotionEvent.ACTION_MOVE, DOWN_X, DOWN_Y + mTouchSlop * 2);
        assertFalse(mParent.mIsBlocked);

        dispatchTouch(MotionEvent.ACTION_MOVE, DOWN_X, DOWN_Y + mTouchSlop * 3);
        assertTrue(mParent.mIntercepted);
    }

    @Test
    public void testWholePixelSlopBoundary_doesNotKeepSwipeWithTilesEarly() {
        float downX = DOWN_X + 0.6f;
        // Just over the slop in float, but exactly the slop in whole pixels, so
        // HorizontalScrollView doesn't start dragging yet.
        float x = downX - mTouchSlop - 0.5f;

        dispatchTouch(MotionEvent.ACTION_DOWN, downX, DOWN_Y);
        dispatchTouch(MotionEvent.ACTION_MOVE, x, DOWN_Y);
        assertTrue(mParent.mIsBlocked);
        assertEquals(0, mScrollView.getScrollX());

        // A later mostly-vertical move is still handed to the page.
        dispatchTouch(MotionEvent.ACTION_MOVE, x, DOWN_Y + mTouchSlop * 3);
        assertFalse(mParent.mIsBlocked);
    }

    @Test
    public void testChildClaimsSwipe_keepsPageBlocked() {
        dispatchTouch(MotionEvent.ACTION_DOWN, DOWN_X, DOWN_Y);
        // Simulates tile drag-to-reorder claiming the swipe after a long press.
        mContentLayout.requestDisallowInterceptTouchEvent(true);
        dispatchTouch(MotionEvent.ACTION_MOVE, DOWN_X, DOWN_Y + mTouchSlop * 2);
        dispatchTouch(MotionEvent.ACTION_MOVE, DOWN_X, DOWN_Y + mTouchSlop * 3);

        assertTrue(mParent.mIsBlocked);
        assertFalse(mParent.mIntercepted);
        assertFalse(mTileTouchActions.contains(MotionEvent.ACTION_CANCEL));
    }

    @Test
    public void testSecondaryPointerScrollsTiles_activePointerDriftKeepsSwipe() {
        startTwoPointerGesture();
        // Pointer 1 drags the tiles sideways while pointer 0 stays still.
        dispatchTwoPointerTouch(
                MotionEvent.ACTION_MOVE,
                DOWN_X,
                DOWN_Y,
                SECONDARY_POINTER_X - mTouchSlop * 3,
                DOWN_Y);
        // Pointer 0 then drifts down.
        dispatchTwoPointerTouch(
                MotionEvent.ACTION_MOVE,
                DOWN_X,
                DOWN_Y + mTouchSlop * 3,
                SECONDARY_POINTER_X - mTouchSlop * 4,
                DOWN_Y);

        assertTrue(mParent.mIsBlocked);
        assertFalse(mParent.mIntercepted);
        assertTrue(mScrollView.getScrollX() > 0);
    }

    @Test
    public void testActivePointerLifts_keepsPageBlockedAndIgnoresReusedId() {
        startTwoPointerGesture();
        // Pointer 0 lifts before the direction is known.
        dispatchTwoPointerTouch(
                MotionEvent.ACTION_POINTER_UP, DOWN_X, DOWN_Y, SECONDARY_POINTER_X, DOWN_Y);
        // A new touch immediately reuses pointer ID 0 far vertically before any move without it.
        dispatchTwoPointerTouch(
                MotionEvent.ACTION_POINTER_DOWN,
                DOWN_X,
                DOWN_Y + mTouchSlop * 3,
                SECONDARY_POINTER_X,
                DOWN_Y);
        dispatchTwoPointerTouch(
                MotionEvent.ACTION_MOVE,
                DOWN_X,
                DOWN_Y + mTouchSlop * 4,
                SECONDARY_POINTER_X,
                DOWN_Y);
        assertTrue(mParent.mIsBlocked);
        assertFalse(mParent.mIntercepted);

        // Lifting the reused pointer and dragging pointer 1 vertically also keeps the page blocked.
        dispatchTwoPointerTouch(
                MotionEvent.ACTION_POINTER_UP,
                DOWN_X,
                DOWN_Y + mTouchSlop * 4,
                SECONDARY_POINTER_X,
                DOWN_Y);
        dispatchTouchWithPointerId(
                MotionEvent.ACTION_MOVE,
                /* pointerId= */ 1,
                SECONDARY_POINTER_X,
                DOWN_Y + mTouchSlop * 3);
        assertTrue(mParent.mIsBlocked);
        assertFalse(mParent.mIntercepted);
    }

    @Test
    public void testSecondaryPointerLifts_stillHandsVerticalSwipeToPage() {
        startTwoPointerGesture();
        // Pointer 1 lifts while pointer 0 stays down.
        dispatchTwoPointerTouch(ACTION_POINTER_1_UP, DOWN_X, DOWN_Y, SECONDARY_POINTER_X, DOWN_Y);

        dispatchTouch(MotionEvent.ACTION_MOVE, DOWN_X, DOWN_Y + mTouchSlop * 2);
        assertFalse(mParent.mIsBlocked);

        dispatchTouch(MotionEvent.ACTION_MOVE, DOWN_X, DOWN_Y + mTouchSlop * 3);
        assertTrue(mParent.mIntercepted);
    }

    @Test
    public void testWindowFocusLostWhileUndecided_releasesPage() {
        dispatchTouch(MotionEvent.ACTION_DOWN, DOWN_X, DOWN_Y);
        mScrollView.onWindowFocusChanged(true);
        assertTrue(mParent.mIsBlocked);

        mScrollView.onWindowFocusChanged(false);
        assertFalse(mParent.mIsBlocked);

        // Confirms state moved out of UNDECIDED so a later focus loss won't clear another block.
        mParent.requestDisallowInterceptTouchEvent(true);
        mScrollView.onWindowFocusChanged(false);
        assertTrue(mParent.mIsBlocked);
        mParent.requestDisallowInterceptTouchEvent(false);

        dispatchTouch(MotionEvent.ACTION_MOVE, DOWN_X, DOWN_Y + mTouchSlop * 2);
        assertTrue(mParent.mIntercepted);
        assertEquals(
                List.of(MotionEvent.ACTION_DOWN, MotionEvent.ACTION_CANCEL), mTileTouchActions);

        dispatchTouch(MotionEvent.ACTION_UP, DOWN_X, DOWN_Y + mTouchSlop * 2);
        ShadowLooper.idleMainLooper();
        assertEquals(0, mClickCount);

        assertTapClicksTile();
    }

    @Test
    public void testWindowFocusLostAfterHorizontalDrag_releasesPage() {
        dispatchTouch(MotionEvent.ACTION_DOWN, DOWN_X, DOWN_Y);
        // Transitions to SwipeState.TILES via horizontal drag (simulating movement during the
        // ~1-frame async window-focus delay after a context menu opens).
        dispatchTouch(MotionEvent.ACTION_MOVE, DOWN_X - mTouchSlop * 2, DOWN_Y);
        assertTrue(mParent.mIsBlocked);

        mScrollView.onWindowFocusChanged(false);
        assertFalse(mParent.mIsBlocked);

        dispatchTouch(MotionEvent.ACTION_MOVE, DOWN_X - mTouchSlop * 2, DOWN_Y + mTouchSlop * 2);
        assertTrue(mParent.mIntercepted);
    }

    @Test
    public void testWindowFocusLostAfterActivePointerLifts_releasesPage() {
        startTwoPointerGesture();
        // Pointer 0 lifts (transitioning to SwipeState.TILES) while pointer 1 holds.
        dispatchTwoPointerTouch(
                MotionEvent.ACTION_POINTER_UP, DOWN_X, DOWN_Y, SECONDARY_POINTER_X, DOWN_Y);
        assertTrue(mParent.mIsBlocked);

        // Focusable context menu opens from pointer 1's long press.
        mScrollView.onWindowFocusChanged(false);
        assertFalse(mParent.mIsBlocked);
    }

    @Test
    public void testWindowFocusLostAfterChildClaimsSwipe_keepsPageBlocked() {
        dispatchTouch(MotionEvent.ACTION_DOWN, DOWN_X, DOWN_Y);
        mContentLayout.requestDisallowInterceptTouchEvent(true);

        mScrollView.onWindowFocusChanged(false);
        dispatchTouch(MotionEvent.ACTION_MOVE, DOWN_X, DOWN_Y + mTouchSlop * 2);
        dispatchTouch(MotionEvent.ACTION_MOVE, DOWN_X, DOWN_Y + mTouchSlop * 3);

        assertTrue(mParent.mIsBlocked);
        assertFalse(mParent.mIntercepted);
        assertFalse(mTileTouchActions.contains(MotionEvent.ACTION_CANCEL));
    }

    @Test
    public void testWindowFocusLostWhileIdle_doesNotUnblockSiblingGesture() {
        // Simulates a sibling view (e.g., beside-MVT card) blocking interception while idle.
        mParent.requestDisallowInterceptTouchEvent(true);

        mScrollView.onWindowFocusChanged(false);

        assertTrue(mParent.mIsBlocked);
    }

    @Test
    public void testDetachedWhileUndecided_resetsState() {
        dispatchTouch(MotionEvent.ACTION_DOWN, DOWN_X, DOWN_Y);
        assertTrue(mParent.mIsBlocked);

        // Simulates detaching without a preceding ACTION_CANCEL; unblocks the parent and clears
        // stale UNDECIDED state so a later focus loss cannot unblock a sibling's gesture.
        mScrollView.onDetachedFromWindow();
        assertFalse(mParent.mIsBlocked);

        mParent.requestDisallowInterceptTouchEvent(true);
        mScrollView.onWindowFocusChanged(false);
        assertTrue(mParent.mIsBlocked);
    }

    @Test
    public void testUnhandledDown_releasesPage() {
        // Makes the scroll view reject the touch, as for a window drawn on top of it.
        mScrollView.setFilterTouchesWhenObscured(true);

        dispatchTouchEvent(
                MotionEvent.ACTION_DOWN,
                new int[] {0},
                new float[] {DOWN_X},
                new float[] {DOWN_Y},
                MotionEvent.FLAG_WINDOW_IS_OBSCURED);

        assertFalse(mParent.mIsBlocked);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.NTP_AURORA)
    public void testAuroraDisabled_doesNotBlockPage() {
        assertBehavesAsPlainScrollView();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.NTP_AURORA_V2)
    public void testAuroraV2Disabled_doesNotBlockPage() {
        assertBehavesAsPlainScrollView();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NTP_AURORA_V2 + ":layout_type/" + LayoutType.INSIDE_MVT)
    public void testNonBesideMvtLayout_doesNotBlockPage() {
        assertBehavesAsPlainScrollView();
    }

    /** Verifies that swipe-direction blocking is inactive and plain horizontal scrolling works. */
    private void assertBehavesAsPlainScrollView() {
        // Diagonal swipe isn't held back, so the page intercepts it once vertical slop is exceeded.
        dispatchTouch(MotionEvent.ACTION_DOWN, DOWN_X, DOWN_Y);
        assertFalse(mParent.mIsBlocked);
        dispatchTouch(MotionEvent.ACTION_MOVE, DOWN_X - mTouchSlop * 3, DOWN_Y + mTouchSlop * 2);
        dispatchTouch(MotionEvent.ACTION_UP, DOWN_X - mTouchSlop * 3, DOWN_Y + mTouchSlop * 2);
        assertTrue(mParent.mIntercepted);
        assertEquals(0, mScrollView.getScrollX());

        // Pure horizontal swipe still scrolls the tiles normally.
        dispatchTouch(MotionEvent.ACTION_DOWN, DOWN_X, DOWN_Y);
        dispatchTouch(MotionEvent.ACTION_MOVE, DOWN_X - mTouchSlop * 3, DOWN_Y);
        dispatchTouch(MotionEvent.ACTION_MOVE, DOWN_X - mTouchSlop * 4, DOWN_Y);
        dispatchTouch(MotionEvent.ACTION_UP, DOWN_X - mTouchSlop * 4, DOWN_Y);
        ShadowLooper.idleMainLooper();
        assertFalse(mParent.mIntercepted);
        assertTrue(mScrollView.getScrollX() > 0);
    }

    /** Dispatches a single tap and verifies that it increments the tile click count. */
    private void assertTapClicksTile() {
        int clicksBefore = mClickCount;
        dispatchTouch(MotionEvent.ACTION_DOWN, DOWN_X, DOWN_Y);
        dispatchTouch(MotionEvent.ACTION_UP, DOWN_X, DOWN_Y);
        ShadowLooper.idleMainLooper();
        assertEquals(clicksBefore + 1, mClickCount);
    }

    /** Presses pointer 0 at (DOWN_X, DOWN_Y), then pointer 1 at (SECONDARY_POINTER_X, DOWN_Y). */
    private void startTwoPointerGesture() {
        dispatchTouch(MotionEvent.ACTION_DOWN, DOWN_X, DOWN_Y);
        dispatchTwoPointerTouch(ACTION_POINTER_1_DOWN, DOWN_X, DOWN_Y, SECONDARY_POINTER_X, DOWN_Y);
    }

    /** Sizes the tile row to the given width, then measures and lays out the views. */
    private void measureAndLayout(int contentWidth) {
        mTileView.setLayoutParams(new LinearLayout.LayoutParams(contentWidth, ROW_HEIGHT));
        mParent.measure(
                MeasureSpec.makeMeasureSpec(CONTAINER_WIDTH, MeasureSpec.EXACTLY),
                MeasureSpec.makeMeasureSpec(CONTAINER_HEIGHT, MeasureSpec.EXACTLY));
        mParent.layout(0, 0, CONTAINER_WIDTH, CONTAINER_HEIGHT);
    }

    /** Dispatches a single-pointer touch event using pointer ID 0. */
    private void dispatchTouch(int action, float x, float y) {
        dispatchTouchWithPointerId(action, /* pointerId= */ 0, x, y);
    }

    /** Dispatches a single-pointer touch event using the given pointer ID. */
    private void dispatchTouchWithPointerId(int action, int pointerId, float x, float y) {
        dispatchTouchEvent(action, new int[] {pointerId}, new float[] {x}, new float[] {y}, 0);
    }

    /** Dispatches a touch event for pointers 0 and 1 at the given positions. */
    private void dispatchTwoPointerTouch(int action, float x0, float y0, float x1, float y1) {
        dispatchTouchEvent(action, new int[] {0, 1}, new float[] {x0, x1}, new float[] {y0, y1}, 0);
    }

    /** Builds, dispatches, and recycles a touch {@link MotionEvent} through {@link #mParent}. */
    private void dispatchTouchEvent(int action, int[] ids, float[] xs, float[] ys, int flags) {
        PointerProperties[] properties = new PointerProperties[ids.length];
        PointerCoords[] coords = new PointerCoords[ids.length];
        for (int i = 0; i < ids.length; i++) {
            properties[i] = new PointerProperties();
            properties[i].id = ids[i];
            properties[i].toolType = MotionEvent.TOOL_TYPE_FINGER;
            coords[i] = new PointerCoords();
            coords[i].x = xs[i];
            coords[i].y = ys[i];
        }
        MotionEvent event =
                MotionEvent.obtain(
                        /* downTime= */ 0L,
                        /* eventTime= */ 0L,
                        action,
                        ids.length,
                        properties,
                        coords,
                        /* metaState= */ 0,
                        /* buttonState= */ 0,
                        /* xPrecision= */ 1f,
                        /* yPrecision= */ 1f,
                        /* deviceId= */ 0,
                        /* edgeFlags= */ 0,
                        InputDevice.SOURCE_TOUCHSCREEN,
                        flags);
        mParent.dispatchTouchEvent(event);
        event.recycle();
    }
}
