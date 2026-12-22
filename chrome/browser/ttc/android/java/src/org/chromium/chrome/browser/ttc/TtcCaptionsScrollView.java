// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ttc;

import android.content.Context;
import android.util.AttributeSet;
import android.view.MotionEvent;
import android.view.View;
import android.widget.ScrollView;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.base.ViewUtils;

/**
 * The root of the TTC captions. Wraps its content up to a maximum size, beyond which the content
 * scrolls to keep its end, the newest text, in view. Since the captions are only there to be read,
 * it lets touches and mouse input through to the page below, and never takes focus.
 */
@NullMarked
public class TtcCaptionsScrollView extends ScrollView {
    private final int mMaxWidth;
    private int mMaxHeight = Integer.MAX_VALUE;

    public TtcCaptionsScrollView(Context context, @Nullable AttributeSet attrs) {
        super(context, attrs);
        mMaxWidth = getResources().getDimensionPixelSize(R.dimen.ttc_captions_max_width);
        // ScrollView makes itself focusable, after reading the attributes.
        setFocusable(false);
        setDescendantFocusability(FOCUS_BLOCK_DESCENDANTS);
    }

    /** Sets the height beyond which the content scrolls. */
    void setMaxHeight(int maxHeight) {
        if (maxHeight == mMaxHeight) return;
        mMaxHeight = maxHeight;
        ViewUtils.requestLayout(this, "TtcCaptionsScrollView.setMaxHeight");
    }

    @Override
    protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
        super.onMeasure(limit(widthMeasureSpec, mMaxWidth), limit(heightMeasureSpec, mMaxHeight));
    }

    @Override
    protected void onLayout(boolean changed, int l, int t, int r, int b) {
        super.onLayout(changed, l, t, r, b);
        // Keeps the end of the content in view, as the text, size or visibility changes.
        View content = getChildAt(0);
        if (content == null) return;
        scrollTo(0, Math.max(0, content.getBottom() + getPaddingBottom() - getHeight()));
    }

    @Override
    public boolean dispatchTouchEvent(MotionEvent event) {
        return false;
    }

    // Lets e.g. mouse wheel scrolls through to the page. Hover events still reach the lines, so
    // that explore-by-touch finds them.
    @Override
    public boolean onGenericMotionEvent(MotionEvent event) {
        return false;
    }

    /** Returns {@code measureSpec} with its size limited to {@code max}. */
    private static int limit(int measureSpec, int max) {
        int mode = MeasureSpec.getMode(measureSpec);
        int size = MeasureSpec.getSize(measureSpec);
        if (mode == MeasureSpec.UNSPECIFIED) {
            return MeasureSpec.makeMeasureSpec(max, MeasureSpec.AT_MOST);
        }
        return MeasureSpec.makeMeasureSpec(Math.min(size, max), mode);
    }
}
