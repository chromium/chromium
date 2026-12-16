// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview;

import android.view.MotionEvent;

import org.chromium.android_webview.common.Lifetime;
import org.chromium.build.annotations.NullMarked;
import org.chromium.ui.base.SPenSupport;

/**
 * Tracks a top bar that the app draws over the top of the WebView.
 *
 * <p>The app passes two heights: how much of the bar is visible, which may change on every frame of
 * an animation, and the bar height that the page is laid out for. The visual inset is passed on for
 * every frame, but the page is only laid out again when the layout inset changes.
 */
@Lifetime.WebView
@NullMarked
public class AwTopInsetsController {
    /** What the controller needs from its owner. */
    public interface Delegate {
        /** Called when {@link #getTopControlsHeight} or {@link #controlsResizeView} has changed. */
        void onTopInsetsLayoutChanged();

        /** Called with the bar height that the next frame has to be drawn with. */
        void setTopVisualInset(int visualInset);

        /** Called with the offset to add to the Y coordinate of input events. */
        void setTouchOffsetY(int offsetY);
    }

    private final Delegate mDelegate;

    // Full height of the bar: the last layout inset above 0, or 0 if there has been none.
    private int mMaxInset;
    // How much of the bar the app last said is visible, in [0, mMaxInset].
    private int mVisualInset;
    // Whether the page is laid out for a fully shown bar.
    private boolean mControlsResizeView;
    private boolean mInFullscreen;

    public AwTopInsetsController(Delegate delegate) {
        mDelegate = delegate;
    }

    /**
     * Sets how much of the bar is visible right now, and the bar height that the page is laid out
     * for.
     *
     * <p>A new {@code visualInset} only moves the place that the page is drawn at. A new {@code
     * layoutInset} lays the page out again: below a bar of that height, or for the whole view if it
     * is 0. The last {@code layoutInset} above 0 is the bar's full height, which {@code
     * visualInset} is clamped to.
     */
    public void setInsets(int visualInset, int layoutInset) {
        if (visualInset < 0 || layoutInset < 0) {
            throw new IllegalArgumentException("insets must not be negative");
        }
        boolean resizeView = layoutInset > 0;
        // The full height is kept while the page is laid out without the bar, so that the bar can
        // come back without a layout.
        boolean maxInsetChanged = resizeView && layoutInset != mMaxInset;
        boolean layoutChanged = maxInsetChanged || resizeView != mControlsResizeView;
        if (maxInsetChanged) mMaxInset = layoutInset;
        mControlsResizeView = resizeView;
        int clampedVisualInset = Math.min(visualInset, mMaxInset);
        boolean visualInsetChanged = clampedVisualInset != mVisualInset;
        mVisualInset = clampedVisualInset;

        // The page has no bar while it is fullscreen. setInFullscreen() passes the new one on.
        if (mInFullscreen) return;
        if (layoutChanged) mDelegate.onTopInsetsLayoutChanged();
        if (visualInsetChanged) mDelegate.setTopVisualInset(mVisualInset);
    }

    /**
     * Hides the bar while the page is in HTML fullscreen, so {@code svh} covers the whole screen,
     * and brings it back afterwards.
     */
    public void setInFullscreen(boolean inFullscreen) {
        if (inFullscreen == mInFullscreen) return;
        mInFullscreen = inFullscreen;
        if (mMaxInset == 0) return;

        mDelegate.onTopInsetsLayoutChanged();
        mDelegate.setTopVisualInset(getVisualInset());
    }

    /**
     * Re-applies the insets after the owner switches to a new {@code WebContents}, which has its
     * own native view. The new {@code EventForwarder} picks up the touch offset on the next input
     * event.
     */
    public void onWebContentsChanged() {
        if (mMaxInset == 0) return;
        mDelegate.onTopInsetsLayoutChanged();
        mDelegate.setTopVisualInset(getVisualInset());
    }

    /**
     * Updates the touch offset at the start of a touch, hover, or scroll event so it stays fixed
     * during a touch sequence even if the bar moves under the finger. Touches on the selection
     * handles come here too: the handles have windows of their own.
     */
    public void onMotionEvent(MotionEvent event) {
        if (mMaxInset == 0) return;
        int action = SPenSupport.convertSPenEventAction(event.getActionMasked());
        if (action == MotionEvent.ACTION_DOWN
                || action == MotionEvent.ACTION_HOVER_ENTER
                || action == MotionEvent.ACTION_HOVER_MOVE
                || action == MotionEvent.ACTION_SCROLL) {
            mDelegate.setTouchOffsetY(-getVisualInset());
        }
    }

    /** Updates the touch offset before forwarding a drag event. */
    public void onDragEvent() {
        if (mMaxInset == 0) return;
        mDelegate.setTouchOffsetY(-getVisualInset());
    }

    /** The top controls height that the page is laid out with. */
    public int getTopControlsHeight() {
        return mInFullscreen ? 0 : mMaxInset;
    }

    /** Whether the page is laid out for a fully shown bar. */
    public boolean controlsResizeView() {
        return mControlsResizeView;
    }

    /** How far down the page is drawn. */
    public int getVisualInset() {
        return mInFullscreen ? 0 : mVisualInset;
    }
}
