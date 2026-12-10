// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.suggestions.basic;

import android.content.Context;
import android.text.Layout;
import android.util.AttributeSet;
import android.view.ViewTreeObserver;
import android.widget.LinearLayout;
import android.widget.TextView;

import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.omnibox.R;
import org.chromium.components.omnibox.OmniboxFeatures;

import java.text.Bidi;

/** View for basic omnibox suggestions containing two lines of text. */
@NullMarked
public class TwoLineSuggestionView extends LinearLayout {
    private TextView mLine1;
    private TextView mLine2;
    private int mLastLayoutDirection = -1;
    private int mLine2ScrollOffset;
    private int mLine2RtlRunStartIndex = -1;
    private boolean mLine2CustomScrollApplied;
    private boolean mLine2PreDrawRegistered;
    private final ViewTreeObserver.OnPreDrawListener mLine2PreDrawListener =
            () -> {
                unregisterLine2PreDrawListener();
                scrollLine2ToDomainEnd();
                return true;
            };

    public TwoLineSuggestionView(Context context, @Nullable AttributeSet attrs) {
        super(context, attrs);
    }

    public TwoLineSuggestionView(Context context) {
        this(context, null);
    }

    @Initializer
    @Override
    protected void onFinishInflate() {
        super.onFinishInflate();
        mLine1 = findViewById(R.id.line_1);
        mLine2 = findViewById(R.id.line_2);
    }

    public TextView getLine1() {
        return mLine1;
    }

    public TextView getLine2() {
        return mLine2;
    }

    /** Sets the character index in line 2 to scroll into view on layout, or 0 for default. */
    void setLine2ScrollOffset(int offset) {
        if (mLine2ScrollOffset == offset) return;
        mLine2ScrollOffset = offset;
        updateLine2BidiRun();
        requestLayout();
    }

    /**
     * Requests layout when line 2 text changes while a scroll offset or non-zero scroll is active,
     * since single-line TextView#setText may rebuild its Layout in place without requestLayout().
     */
    void onLine2TextChanged() {
        updateLine2BidiRun();
        if (OmniboxFeatures.sOmniboxSuggestSecureUrls.isEnabled()
                && (mLine2ScrollOffset > 0 || mLine2CustomScrollApplied)) {
            requestLayout();
        }
    }

    private void updateLine2BidiRun() {
        mLine2RtlRunStartIndex = -1;
        if (!OmniboxFeatures.sOmniboxSuggestSecureUrls.isEnabled()
                || mLine2 == null
                || mLine2ScrollOffset <= 0) {
            return;
        }
        CharSequence text = mLine2.getText();
        if (mLine2ScrollOffset > text.length() || !hasNonAscii(text)) {
            return;
        }
        Bidi bidi = new Bidi(text.toString(), Bidi.DIRECTION_LEFT_TO_RIGHT);
        if (bidi.getLevelAt(mLine2ScrollOffset - 1) > 0) {
            int rtlStart = mLine2ScrollOffset - 1;
            while (rtlStart > 0 && bidi.getLevelAt(rtlStart - 1) > 0) {
                rtlStart--;
            }
            mLine2RtlRunStartIndex = rtlStart;
        }
    }

    private static boolean hasNonAscii(CharSequence text) {
        for (int i = 0; i < text.length(); i++) {
            if (text.charAt(i) >= 0x80) return true;
        }
        return false;
    }

    @Override
    protected void onDetachedFromWindow() {
        super.onDetachedFromWindow();
        unregisterLine2PreDrawListener();
    }

    private void unregisterLine2PreDrawListener() {
        if (mLine2PreDrawRegistered) {
            getViewTreeObserver().removeOnPreDrawListener(mLine2PreDrawListener);
            mLine2PreDrawRegistered = false;
        }
    }

    @Override
    protected void onLayout(boolean changed, int l, int t, int r, int b) {
        super.onLayout(changed, l, t, r, b);
        if (!OmniboxFeatures.sOmniboxSuggestSecureUrls.isEnabled() || mLine2 == null) return;
        scrollLine2ToDomainEnd();
        if (mLine2CustomScrollApplied) {
            // TextView#onPreDraw() runs bringTextIntoView() when mMovement == null, resetting
            // scrollX back to the start of the line. Re-register at the end of ViewTreeObserver
            // (after mLine2 registered during onMeasure()) so we re-apply the scroll before draw.
            unregisterLine2PreDrawListener();
            getViewTreeObserver().addOnPreDrawListener(mLine2PreDrawListener);
            mLine2PreDrawRegistered = true;
        } else {
            unregisterLine2PreDrawListener();
        }
    }

    private void scrollLine2ToDomainEnd() {
        if (!OmniboxFeatures.sOmniboxSuggestSecureUrls.isEnabled() || mLine2 == null) return;
        Layout layout = mLine2.getLayout();
        int availableWidth =
                mLine2.getWidth() - mLine2.getTotalPaddingLeft() - mLine2.getTotalPaddingRight();
        if (layout == null || availableWidth <= 0 || mLine2.getVisibility() != VISIBLE) {
            mLine2CustomScrollApplied = false;
            return;
        }

        // Why: Long subdomains can push the eTLD+1 off-screen while horizontal fading edges hide
        // the truncation. Scrolling the domain end into view keeps the registrable domain visible.
        // Note: singleLine TextViews use a VERY_WIDE canvas in RTL where text sits near lineRight,
        // so we compute targetScrollX from Layout bounds rather than calling scrollTo(0, 0).
        float lineLeft = layout.getLineLeft(0);
        float lineRight = layout.getLineRight(0);
        int naturalScrollX =
                getLayoutDirection() == LAYOUT_DIRECTION_RTL
                        ? Math.max(0, Math.round(lineRight) - availableWidth)
                        : Math.max(0, Math.round(lineLeft));

        // What & Edge cases:
        // - If offset <= 0, out of bounds on a recycled row, or the full text fits, restore
        //   TextView's natural LTR/RTL scroll position (avoiding clipping or stale recycled
        //   scroll).
        // - If the domain ends with an LTR run: align to lineLeft when the domain fits (so the
        //   domain stays visible and the path fades on the right), or scroll domainEndX to the
        //   right edge when the domain overflows.
        // - If the domain ends with an RTL run (e.g., RTL IDN domain + RTL path): measure the
        //   trailing RTL run of the domain and keep its right edge (when it fits) or visual left
        //   edge (logical end / eTLD+1 when it overflows) in view.
        int targetScrollX;
        CharSequence text = mLine2.getText();
        if (mLine2ScrollOffset <= 0
                || mLine2ScrollOffset > text.length()
                || lineRight - lineLeft <= availableWidth) {
            targetScrollX = naturalScrollX;
            mLine2CustomScrollApplied = false;
        } else {
            mLine2CustomScrollApplied = true;
            float domainEndX = layout.getPrimaryHorizontal(mLine2ScrollOffset);
            if (mLine2RtlRunStartIndex >= 0) {
                float runWidth =
                        Layout.getDesiredWidth(
                                text,
                                mLine2RtlRunStartIndex,
                                mLine2ScrollOffset,
                                layout.getPaint());
                boolean rtlContinuesIntoPath =
                        mLine2ScrollOffset < text.length()
                                && layout.isRtlCharAt(mLine2ScrollOffset);
                float runLeftX = rtlContinuesIntoPath ? domainEndX : domainEndX - runWidth;
                float runRightX = rtlContinuesIntoPath ? domainEndX + runWidth : domainEndX;
                int minScrollX = Math.max(0, Math.round(lineLeft));
                targetScrollX =
                        runWidth <= availableWidth
                                ? Math.max(minScrollX, Math.round(runRightX) - availableWidth)
                                : Math.max(minScrollX, Math.round(runLeftX));
            } else if (domainEndX - lineLeft <= availableWidth) {
                targetScrollX = Math.max(0, Math.round(lineLeft));
            } else {
                targetScrollX = Math.max(0, Math.round(domainEndX) - availableWidth);
            }
        }
        if (mLine2.getScrollX() != targetScrollX) {
            mLine2.scrollTo(targetScrollX, mLine2.getScrollY());
        }
    }

    @Override
    public void onRtlPropertiesChanged(int layoutDirection) {
        super.onRtlPropertiesChanged(layoutDirection);
        if (mLastLayoutDirection == layoutDirection) return;
        boolean hadDirection = mLastLayoutDirection != -1;
        mLastLayoutDirection = layoutDirection;
        if (hadDirection
                && mLine2 != null
                && mLine2.getTextDirection() == TextView.TEXT_DIRECTION_LTR) {
            // Android TextView#onRtlPropertiesChanged skips relayout when textDirection is
            // explicitly LTR, leaving viewStart alignment stale across RTL <-> LTR transitions.
            mLine2.setTextDirection(TextView.TEXT_DIRECTION_RTL);
            mLine2.setTextDirection(TextView.TEXT_DIRECTION_LTR);
        }
    }
}
