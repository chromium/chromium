// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.bubble;

import android.content.Context;
import android.graphics.Rect;
import android.util.AttributeSet;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.PointerIcon;
import android.view.View;
import android.widget.FrameLayout;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

/**
 * In-window overlay {@link FrameLayout} that hosts stacked bubble views.
 *
 * <p>Child bubble roots are expected to be clickable and context-clickable so Android's standard
 * {@link FrameLayout} touch and hover dispatch contains those events within each card. On {@link
 * MotionEvent#ACTION_DOWN}, notifies {@link OverlayTouchListener#onBubbleTouched} when a visible
 * card is hit (allowing an unfocused card to be brought to the front) or {@link
 * OverlayTouchListener#onOutsideTouched} when tapping outside all visible cards before delegating
 * to {@code super.dispatchTouchEvent(ev)}. Each added card installs a pointer generic motion
 * listener and default mouse pointer icon so scroll, button, and cursor resolution stop at the
 * topmost card instead of leaking to occluded bubbles or underlying content.
 */
@NullMarked
public class BubbleOverlayView extends FrameLayout {
    /** Listener for bubble focus changes and outside touches. */
    public interface OverlayTouchListener {
        void onBubbleTouched(View bubbleView);

        void onOutsideTouched();
    }

    private final Rect mTempHitRect = new Rect();
    private @Nullable OverlayTouchListener mOverlayTouchListener;

    public BubbleOverlayView(Context context) {
        this(context, null);
    }

    public BubbleOverlayView(Context context, @Nullable AttributeSet attrs) {
        super(context, attrs);
        setMotionEventSplittingEnabled(false);
    }

    public void setOverlayTouchListener(@Nullable OverlayTouchListener listener) {
        mOverlayTouchListener = listener;
    }

    @Override
    public void onViewAdded(View child) {
        super.onViewAdded(child);
        // Consume unhandled pointer generic motion events (scroll, mouse/stylus button press and
        // release) on the card root after inner views get first crack, stopping ViewGroup from
        // falling through to occluded cards or underlying content.
        child.setOnGenericMotionListener(
                (v, e) -> e.isFromSource(InputDevice.SOURCE_CLASS_POINTER));
        // Fallback mouse cursor for the card surface so occluded cards or WebContents cannot bleed
        // through; View.onResolvePointerIcon only applies this to SOURCE_MOUSE, preserving default
        // stylus hover behavior.
        if (child.getPointerIcon() == null) {
            child.setPointerIcon(PointerIcon.getSystemIcon(getContext(), PointerIcon.TYPE_ARROW));
        }
    }

    @Override
    public boolean dispatchTouchEvent(MotionEvent ev) {
        if (ev.getActionMasked() == MotionEvent.ACTION_DOWN
                && onFilterTouchEventForSecurity(ev)
                && getChildCount() > 0) {
            View hitChild = findTopmostChildAt(ev.getX(), ev.getY());
            if (hitChild != null) {
                if (mOverlayTouchListener != null) {
                    mOverlayTouchListener.onBubbleTouched(hitChild);
                }
            } else if (mOverlayTouchListener != null) {
                mOverlayTouchListener.onOutsideTouched();
            }
        }
        return super.dispatchTouchEvent(ev);
    }

    private @Nullable View findTopmostChildAt(float x, float y) {
        int floorX = (int) Math.floor(x);
        int floorY = (int) Math.floor(y);
        View best = null;
        float bestZ = Float.NEGATIVE_INFINITY;
        for (int i = 0; i < getChildCount(); i++) {
            View child = getChildAt(i);
            if (child.getVisibility() != View.VISIBLE) continue;
            child.getHitRect(mTempHitRect);
            if (!mTempHitRect.contains(floorX, floorY)) continue;
            float z = child.getZ();
            if (best == null || z >= bestZ) {
                best = child;
                bestZ = z;
            }
        }
        return best;
    }
}
