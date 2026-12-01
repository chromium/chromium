// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.suggestions.tile;

import android.content.Context;
import android.util.AttributeSet;
import android.view.MotionEvent;
import android.view.ViewConfiguration;
import android.view.ViewParent;
import android.widget.HorizontalScrollView;

import androidx.annotation.IntDef;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ntp.NewTabPageUtils;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;

/**
 * {@link HorizontalScrollView} subclass for the Most Visited Tiles container that prevents fast
 * diagonal horizontal swipes on the tiles from scrolling or refreshing the New Tab Page.
 *
 * <p>Both {@code FeedSwipeRefreshLayout} (pull-to-refresh) and the NTP {@code RecyclerView}
 * intercept on vertical distance alone without checking horizontal travel, stealing diagonal swipes
 * before {@link HorizontalScrollView} can claim them.
 *
 * <p>When {@link NewTabPageUtils#isBesideMvtModuleEnabled()} is true and the tiles can scroll, this
 * view blocks ancestor interception from {@code ACTION_DOWN} until movement passes touch slop:
 *
 * <ul>
 *   <li>Mostly-horizontal swipes (and child-claimed gestures such as drag-to-reorder) stay with the
 *       tiles.
 *   <li>Mostly-vertical swipes send {@code ACTION_CANCEL} to the tiles and unblock the page so it
 *       can intercept on the next {@code ACTION_MOVE}.
 * </ul>
 *
 * <p>Known limitation: a single-move vertical flick ({@code ACTION_DOWN -> ACTION_MOVE ->
 * ACTION_UP}) does nothing because unblocking only takes effect on the next {@code ACTION_MOVE}.
 */
@NullMarked
public class MvtHorizontalScrollView extends HorizontalScrollView {
    @IntDef({SwipeState.IDLE, SwipeState.UNDECIDED, SwipeState.TILES, SwipeState.PAGE})
    @Retention(RetentionPolicy.SOURCE)
    private @interface SwipeState {
        /** No swipe is in progress. */
        int IDLE = 0;

        /**
         * The swipe started on scrollable tiles, and the page is blocked until its direction is
         * known.
         */
        int UNDECIDED = 1;

        /**
         * Events pass through normally (swipe stays with the tiles, tiles can't scroll, or page was
         * released on window focus loss).
         */
        int TILES = 2;

        /** The swipe was handed to the page, so the tiles were cancelled and see no more events. */
        int PAGE = 3;
    }

    private final int mTouchSlop;
    private final boolean mIsBesideMvtModuleEnabled;
    private int mActivePointerId = MotionEvent.INVALID_POINTER_ID;
    private float mDownX;
    private float mDownY;
    private @SwipeState int mSwipeState = SwipeState.IDLE;
    private boolean mIsBlockingPageScroll;
    private boolean mChildDisallowedIntercept;

    /** Creates the view when inflated from XML. */
    public MvtHorizontalScrollView(Context context, @Nullable AttributeSet attrs) {
        super(context, attrs);
        mTouchSlop = ViewConfiguration.get(context).getScaledTouchSlop();
        mIsBesideMvtModuleEnabled = NewTabPageUtils.isBesideMvtModuleEnabled();
    }

    @Override
    public boolean dispatchTouchEvent(MotionEvent event) {
        if (!mIsBesideMvtModuleEnabled) return super.dispatchTouchEvent(event);

        int action = event.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN) {
            onSwipeStarted(event);
        } else if (action == MotionEvent.ACTION_MOVE) {
            onSwipeMoved(event);
        } else if (action == MotionEvent.ACTION_POINTER_UP) {
            onPointerLifted(event);
        }

        boolean isSwipeEnding =
                action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL;

        // The page takes the rest of this swipe, so the tiles shouldn't see it.
        if (mSwipeState == SwipeState.PAGE) {
            if (isSwipeEnding) resetSwipeState();
            return true;
        }

        boolean handled = super.dispatchTouchEvent(event);
        if (action == MotionEvent.ACTION_DOWN && !handled) {
            // Nothing took the touch, so this view won't see the rest of the swipe. Don't leave
            // the page blocked for it.
            if (mIsBlockingPageScroll) blockPageScroll(/* block= */ false);
            resetSwipeState();
        } else if (isSwipeEnding) {
            resetSwipeState();
        }
        return handled;
    }

    @Override
    public boolean onInterceptTouchEvent(MotionEvent event) {
        if (!mIsBesideMvtModuleEnabled) return super.onInterceptTouchEvent(event);

        boolean intercepted = super.onInterceptTouchEvent(event);
        // Keeps the swipe with the tiles once the scroll view starts dragging sideways (e.g., with
        // a second finger). Skips ACTION_DOWN, where stopping a fling also intercepts.
        if (intercepted
                && event.getActionMasked() == MotionEvent.ACTION_MOVE
                && mSwipeState == SwipeState.UNDECIDED) {
            mSwipeState = SwipeState.TILES;
        }
        return intercepted;
    }

    @Override
    public void requestDisallowInterceptTouchEvent(boolean disallowIntercept) {
        if (mIsBesideMvtModuleEnabled) {
            mChildDisallowedIntercept = disallowIntercept;
            if (!disallowIntercept) {
                mIsBlockingPageScroll = false;
            } else if (mSwipeState == SwipeState.UNDECIDED) {
                // A child (e.g., tile drag-to-reorder) claimed the swipe, so never hand it to the
                // page.
                mSwipeState = SwipeState.TILES;
            }
        }

        super.requestDisallowInterceptTouchEvent(disallowIntercept);
    }

    @Override
    public void onWindowFocusChanged(boolean hasWindowFocus) {
        super.onWindowFocusChanged(hasWindowFocus);
        if (!mIsBesideMvtModuleEnabled) return;

        // Releases the page when a focusable popup (e.g., a tile's context menu) takes focus
        // during a gesture, unless a child (e.g., tile drag-to-reorder) claimed the swipe, so
        // ancestors like FeedSurfaceCoordinator.RootView can intercept touches.
        if (!hasWindowFocus && mIsBlockingPageScroll && !mChildDisallowedIntercept) {
            blockPageScroll(/* block= */ false);
            if (mSwipeState == SwipeState.UNDECIDED) mSwipeState = SwipeState.TILES;
        }
    }

    @Override
    protected void onDetachedFromWindow() {
        if (mIsBesideMvtModuleEnabled) {
            if (mIsBlockingPageScroll) blockPageScroll(/* block= */ false);
            resetSwipeState();
        }

        super.onDetachedFromWindow();
    }

    /** Holds the swipe so the page can't take it before its direction is known. */
    private void onSwipeStarted(MotionEvent event) {
        mActivePointerId = event.getPointerId(/* pointerIndex= */ 0);
        mDownX = event.getX();
        mDownY = event.getY();
        mIsBlockingPageScroll = false;
        mChildDisallowedIntercept = false;
        // When all tiles fit, there is nothing to scroll, so leave the swipe to the page.
        if (canScrollTiles()) {
            mSwipeState = SwipeState.UNDECIDED;
            blockPageScroll(/* block= */ true);
        } else {
            mSwipeState = SwipeState.TILES;
        }
    }

    /** Decides the swipe direction once, and hands mostly-vertical swipes back to the page. */
    private void onSwipeMoved(MotionEvent event) {
        if (mSwipeState != SwipeState.UNDECIDED) return;

        // Follows the finger that started the swipe, even if other fingers touch down or lift.
        int pointerIndex = event.findPointerIndex(mActivePointerId);
        if (pointerIndex < 0) {
            // That finger is gone, e.g. because events were skipped, so leave the swipe as it is.
            mSwipeState = SwipeState.TILES;
            return;
        }

        float x = event.getX(pointerIndex);
        float distanceX = Math.abs(x - mDownX);
        float distanceY = Math.abs(event.getY(pointerIndex) - mDownY);
        if (distanceY > mTouchSlop && distanceY > distanceX) {
            handSwipeToPage(event);
        } else if (Math.abs((int) x - (int) mDownX) > mTouchSlop) {
            // Matches HorizontalScrollView's whole-pixel check in onInterceptTouchEvent() and
            // onTouchEvent(), so the swipe isn't kept with the tiles before the scroll view drags.
            mSwipeState = SwipeState.TILES;
        }
    }

    /**
     * Leaves the swipe as it is when the finger that started it lifts before the direction is
     * known. The page stays blocked, because the page's RecyclerView still tracks that finger and
     * can't take over from the others. Deciding here, not on the next move, also stops a new finger
     * that reuses the lifted finger's pointer id from being measured against the old start point.
     */
    private void onPointerLifted(MotionEvent event) {
        if (mSwipeState != SwipeState.UNDECIDED) return;
        if (event.getPointerId(event.getActionIndex()) != mActivePointerId) return;

        mSwipeState = SwipeState.TILES;
    }

    /**
     * Cancels the swipe for the tiles, and lets the page take it on its next ACTION_MOVE. The
     * cancel clears a tile's pressed state and pending drag-to-reorder, so lifting the finger later
     * won't open the tile.
     */
    private void handSwipeToPage(MotionEvent event) {
        MotionEvent cancelEvent = MotionEvent.obtain(event);
        cancelEvent.setAction(MotionEvent.ACTION_CANCEL);
        super.dispatchTouchEvent(cancelEvent);
        cancelEvent.recycle();

        mSwipeState = SwipeState.PAGE;
        blockPageScroll(/* block= */ false);
    }

    /** Returns whether there are tiles out of view to scroll to. */
    private boolean canScrollTiles() {
        return canScrollHorizontally(/* direction= */ -1)
                || canScrollHorizontally(/* direction= */ 1);
    }

    /** Stops or allows the page's vertical scroll from taking the current swipe. */
    private void blockPageScroll(boolean block) {
        ViewParent parent = getParent();
        if (parent == null) {
            mIsBlockingPageScroll = false;
            return;
        }

        mIsBlockingPageScroll = block;
        parent.requestDisallowInterceptTouchEvent(block);
    }

    /** Resets per-swipe tracking state when a gesture ends or the view detaches. */
    private void resetSwipeState() {
        mSwipeState = SwipeState.IDLE;
        mIsBlockingPageScroll = false;
        mChildDisallowedIntercept = false;
        mActivePointerId = MotionEvent.INVALID_POINTER_ID;
    }
}
