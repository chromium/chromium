// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.web_content_hairline;

import android.annotation.SuppressLint;
import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Rect;
import android.util.AttributeSet;
import android.view.Gravity;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.ImageView;

import androidx.annotation.ColorInt;

import com.google.errorprone.annotations.DoNotMock;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/** Custom view for the WebContents hairline container. */
@NullMarked
@DoNotMock
/* package */ final class WebContentHairlineContainer extends FrameLayout {
    // Pane bounds are in physical container coordinates, so Gravity.LEFT must be used rather than
    // Gravity.START to avoid RTL mirroring of leftMargin.
    @SuppressLint("RtlHardcoded")
    private static final int PANE_GRAVITY = Gravity.TOP | Gravity.LEFT;

    private static final int MAX_PANE_COUNT = 2;

    private final List<WebContentPaneFrameView> mFrameViews = new ArrayList<>();
    private boolean mIsIncognito;

    private ImageView mTopHairline;
    private ImageView mLeftHairline;
    private ImageView mRightHairline;

    private ImageView mTopLeftRoundedCorner;
    private ImageView mBottomLeftRoundedCorner;
    private ImageView mTopRightRoundedCorner;

    /** Constructor for inflating from XML. */
    public WebContentHairlineContainer(Context context, @Nullable AttributeSet attrs) {
        super(context, attrs);
    }

    @Override
    protected void onFinishInflate() {
        super.onFinishInflate();

        mTopHairline = findViewById(R.id.top_web_content_hairline);
        mLeftHairline = findViewById(R.id.left_web_content_hairline);
        mRightHairline = findViewById(R.id.right_web_content_hairline);

        mTopLeftRoundedCorner = findViewById(R.id.top_left_web_content_rounded_corner);
        mBottomLeftRoundedCorner = findViewById(R.id.bottom_left_web_content_rounded_corner);
        mTopRightRoundedCorner = findViewById(R.id.top_right_web_content_rounded_corner);
    }

    /** Returns the top hairline ImageView. */
    /* package */ ImageView getTopHairline() {
        return mTopHairline;
    }

    /** Returns the left hairline ImageView. */
    /* package */ ImageView getLeftHairline() {
        return mLeftHairline;
    }

    /** Returns the right hairline ImageView. */
    /* package */ ImageView getRightHairline() {
        return mRightHairline;
    }

    /** Returns the top left rounded corner ImageView. */
    /* package */ ImageView getTopLeftRoundedCorner() {
        return mTopLeftRoundedCorner;
    }

    /** Returns the bottom left rounded corner ImageView. */
    /* package */ ImageView getBottomLeftRoundedCorner() {
        return mBottomLeftRoundedCorner;
    }

    /** Returns the top right rounded corner ImageView. */
    /* package */ ImageView getTopRightRoundedCorner() {
        return mTopRightRoundedCorner;
    }

    /* package */ void setPaneFrames(List<WebContentPaneFrameSpec> specs) {
        int count = specs.size();
        assert count <= MAX_PANE_COUNT;
        for (int i = 0; i < count; i++) {
            WebContentPaneFrameSpec spec = specs.get(i);
            boolean isEmpty = spec.isEmpty();

            WebContentPaneFrameView frameView;
            if (i < mFrameViews.size()) {
                frameView = mFrameViews.get(i);
                LayoutParams lp = (LayoutParams) frameView.getLayoutParams();
                if (!isEmpty && applyBoundsToLayoutParams(lp, spec.getBounds())) {
                    frameView.setLayoutParams(lp);
                }
            } else {
                frameView = new WebContentPaneFrameView(getContext());
                frameView.setIncognitoState(mIsIncognito);
                LayoutParams lp = new LayoutParams(0, 0, PANE_GRAVITY);
                applyBoundsToLayoutParams(lp, spec.getBounds());
                mFrameViews.add(frameView);
                addView(frameView, lp);
            }

            frameView.applySpec(spec);
            frameView.setVisibility(isEmpty ? View.GONE : View.VISIBLE);
        }

        for (int i = mFrameViews.size() - 1; i >= count; i--) {
            removeView(mFrameViews.remove(i));
        }
    }

    private static boolean applyBoundsToLayoutParams(LayoutParams lp, @Nullable Rect bounds) {
        int targetWidth = bounds == null ? LayoutParams.MATCH_PARENT : Math.max(0, bounds.width());
        int targetHeight =
                bounds == null ? LayoutParams.MATCH_PARENT : Math.max(0, bounds.height());
        int targetLeftMargin = bounds == null ? 0 : bounds.left;
        int targetTopMargin = bounds == null ? 0 : bounds.top;

        if (lp.width == targetWidth
                && lp.height == targetHeight
                && lp.leftMargin == targetLeftMargin
                && lp.topMargin == targetTopMargin) {
            return false;
        }
        lp.width = targetWidth;
        lp.height = targetHeight;
        lp.leftMargin = targetLeftMargin;
        lp.topMargin = targetTopMargin;
        return true;
    }

    /**
     * Notifies this container of the Incognito state changing. Update the view's colors.
     *
     * @param isIncognito The new Incognito state.
     */
    /* package */ void setIncognitoState(boolean isIncognito) {
        Context context = getContext();

        @ColorInt
        int incognitoDividerColor =
                context.getColor(R.color.web_content_hairline_divider_color_incognito);
        ColorStateList tintList =
                isIncognito ? ColorStateList.valueOf(incognitoDividerColor) : null;
        mTopHairline.setImageTintList(tintList);
        mLeftHairline.setImageTintList(tintList);
        mRightHairline.setImageTintList(tintList);

        int topLeftResId =
                isIncognito
                        ? R.drawable.rounded_corner_left_incognito
                        : R.drawable.rounded_corner_left;
        int topRightResId =
                isIncognito
                        ? R.drawable.rounded_corner_right_incognito
                        : R.drawable.rounded_corner_right;
        int bottomLeftResId =
                isIncognito
                        ? R.drawable.rounded_corner_bottom_left_incognito
                        : R.drawable.rounded_corner_bottom_left;
        mTopLeftRoundedCorner.setImageResource(topLeftResId);
        mTopRightRoundedCorner.setImageResource(topRightResId);
        mBottomLeftRoundedCorner.setImageResource(bottomLeftResId);

        if (mIsIncognito != isIncognito) {
            mIsIncognito = isIncognito;
            for (int i = 0; i < mFrameViews.size(); i++) {
                mFrameViews.get(i).setIncognitoState(isIncognito);
            }
        }
    }

    // ============================================================================================
    // Testing methods
    // ============================================================================================

    /* package */ List<WebContentPaneFrameView> getFrameViewsForTesting() {
        return Collections.unmodifiableList(mFrameViews);
    }

    /* package */ boolean isIncognitoForTesting() {
        return mIsIncognito;
    }
}
