// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.pdf;

import android.content.Context;
import android.util.AttributeSet;
import android.view.View;
import android.widget.EditText;

import androidx.annotation.IntDef;
import androidx.appcompat.widget.Toolbar;
import androidx.constraintlayout.widget.ConstraintLayout;
import androidx.constraintlayout.widget.ConstraintSet;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.Arrays;
import java.util.List;

/**
 * Toolbar for the PDF viewer. To handle clicks on the navigation icon, set a listener with {@link
 * #setNavigationOnClickListener(OnClickListener)}.
 */
@NullMarked
public class PdfToolbar extends Toolbar {
    /** Listener for width changes of the toolbar. */
    public interface OnWidthChangedListener {
        void onWidthChanged(int widthPx);
    }

    private @Nullable OnWidthChangedListener mOnWidthChangedListener;
    private int mLastMeasuredWidth = -1;

    public void setOnWidthChangedListener(@Nullable OnWidthChangedListener listener) {
        mOnWidthChangedListener = listener;
        mLastMeasuredWidth = -1;
    }

    private @Nullable View mDownloadButton;
    private @Nullable View mDoneButton;
    private @Nullable View mFitToPageButton;
    private @Nullable List<View> mZoomControls;
    private @Nullable List<View> mPageNav;
    private @Nullable View mEditButton;

    private @Nullable View mNavZoomDivider;
    private @Nullable View mZoomFitDivider;
    private @Nullable View mFitEditDivider;

    private @Nullable ConstraintLayout mConstraintLayout;
    private @Nullable View mCenterGroup;
    private @Nullable View mEndGroup;
    private @Nullable View mTitle;

    @IntDef({
        LayoutMode.CENTER_HIDDEN,
        LayoutMode.CENTER_IN_PARENT,
        LayoutMode.CENTER_BEFORE_END,
    })
    @Retention(RetentionPolicy.SOURCE)
    private @interface LayoutMode {
        int CENTER_HIDDEN = 0;
        int CENTER_IN_PARENT = 1;
        int CENTER_BEFORE_END = 2;
    }

    private @LayoutMode int mLayoutMode = LayoutMode.CENTER_IN_PARENT;

    public PdfToolbar(Context context, @Nullable AttributeSet attrs) {
        super(context, attrs);
    }

    @Override
    protected void onFinishInflate() {
        super.onFinishInflate();
        EditText currentPage = findViewById(R.id.current_page);
        currentPage.setFocusableInTouchMode(true);
        EditText zoomValue = findViewById(R.id.zoom_value);
        zoomValue.setFocusableInTouchMode(true);

        mDownloadButton = findViewById(R.id.download_button);
        mDoneButton = findViewById(R.id.done_button);
        mFitToPageButton = findViewById(R.id.fit_to_page_button);

        mZoomControls =
                Arrays.asList(
                        findViewById(R.id.zoom_decrease_button),
                        zoomValue,
                        findViewById(R.id.zoom_increase_button));

        mPageNav =
                Arrays.asList(
                        currentPage,
                        findViewById(R.id.page_count_divider),
                        findViewById(R.id.page_count));

        mEditButton = findViewById(R.id.edit_button);
        if (!PdfUtils.isInlinePdfV2EditEnabled()) {
            setViewVisibility(mEditButton, false);
        }
        setDoneButtonVisible(false);

        mNavZoomDivider = findViewById(R.id.nav_zoom_divider);
        mZoomFitDivider = findViewById(R.id.zoom_fit_divider);
        mFitEditDivider = findViewById(R.id.fit_edit_divider);

        mConstraintLayout = findViewById(R.id.pdf_toolbar_layout);
        mCenterGroup = findViewById(R.id.pdf_toolbar_group_center);
        mEndGroup = findViewById(R.id.pdf_toolbar_group_end);
        mTitle = findViewById(R.id.pdf_title);

        updateDividersAndConstraints();
    }

    @Override
    protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
        int widthMode = MeasureSpec.getMode(widthMeasureSpec);
        int width = MeasureSpec.getSize(widthMeasureSpec);
        // Evaluating width and updating view visibilities before measuring ensures that
        // child views (such as the center group) are measured and positioned in the same layout
        // pass without a visual delay where hidden controls leave an empty gap. Only notify when
        // the width actually changes so content updates (e.g., page/zoom digits) do not re-run
        // adaptive hiding mid-scroll or mid-edit.
        if (widthMode != MeasureSpec.UNSPECIFIED && width > 0) {
            if (width != mLastMeasuredWidth) {
                mLastMeasuredWidth = width;
                if (mOnWidthChangedListener != null) {
                    mOnWidthChangedListener.onWidthChanged(width);
                }
            }
            int availableWidth =
                    Math.max(
                            0,
                            width
                                    - getPaddingLeft()
                                    - getPaddingRight()
                                    - Math.max(0, getCurrentContentInsetLeft())
                                    - Math.max(0, getCurrentContentInsetRight()));
            int childHeightSpec =
                    getChildMeasureSpec(
                            heightMeasureSpec,
                            getPaddingTop() + getPaddingBottom(),
                            LayoutParams.MATCH_PARENT);
            updateLayoutConstraintsForWidth(availableWidth, childHeightSpec);
        }
        super.onMeasure(widthMeasureSpec, heightMeasureSpec);
    }

    void setDownloadButtonVisible(boolean visible) {
        setViewVisibility(mDownloadButton, visible);
        updateDividersAndConstraints();
    }

    void setDoneButtonVisible(boolean visible) {
        if (mDoneButton == null) return;
        // Keep the Done slot reserved (INVISIBLE rather than GONE) whenever edit mode is enabled so
        // toggling edit mode never shifts or hides other toolbar controls.
        int targetVisibility =
                visible
                        ? View.VISIBLE
                        : (PdfUtils.isInlinePdfV2EditEnabled() ? View.INVISIBLE : View.GONE);
        if (mDoneButton.getVisibility() != targetVisibility) {
            mDoneButton.setVisibility(targetVisibility);
        }
    }

    void setFitToPageButtonVisible(boolean visible) {
        setViewVisibility(mFitToPageButton, visible);
        updateDividersAndConstraints();
    }

    void setZoomControlsVisible(boolean visible) {
        setViewsVisibility(mZoomControls, visible);
        updateDividersAndConstraints();
    }

    void setPageNavAndEditVisible(boolean visible) {
        setViewsVisibility(mPageNav, visible);
        setViewVisibility(mEditButton, visible && PdfUtils.isInlinePdfV2EditEnabled());
        updateDividersAndConstraints();
    }

    private void updateDividersAndConstraints() {
        boolean showPageNav =
                mPageNav != null
                        && !mPageNav.isEmpty()
                        && mPageNav.get(0).getVisibility() == View.VISIBLE;
        boolean showEdit = mEditButton != null && mEditButton.getVisibility() == View.VISIBLE;
        boolean showZoom =
                mZoomControls != null
                        && !mZoomControls.isEmpty()
                        && mZoomControls.get(0).getVisibility() == View.VISIBLE;
        boolean showFit =
                mFitToPageButton != null && mFitToPageButton.getVisibility() == View.VISIBLE;

        // Dividers
        setViewVisibility(mNavZoomDivider, showPageNav && showZoom);
        setViewVisibility(mZoomFitDivider, showZoom && showFit);
        setViewVisibility(mFitEditDivider, (showFit || showZoom || showPageNav) && showEdit);

        boolean isCenterGroupVisible = showPageNav || showZoom || showFit || showEdit;
        setViewVisibility(mCenterGroup, isCenterGroupVisible);

        if (!isCenterGroupVisible) {
            applyLayoutMode(LayoutMode.CENTER_HIDDEN);
        } else if (mLayoutMode == LayoutMode.CENTER_HIDDEN) {
            applyLayoutMode(LayoutMode.CENTER_IN_PARENT);
        }
    }

    private void updateLayoutConstraintsForWidth(int availableWidth, int heightMeasureSpec) {
        if (mCenterGroup == null || mEndGroup == null) return;
        if (mCenterGroup.getVisibility() != View.VISIBLE) {
            applyLayoutMode(LayoutMode.CENTER_HIDDEN);
            return;
        }
        int unspecifiedWidth = MeasureSpec.makeMeasureSpec(0, MeasureSpec.UNSPECIFIED);
        mCenterGroup.measure(unspecifiedWidth, heightMeasureSpec);
        mEndGroup.measure(unspecifiedWidth, heightMeasureSpec);
        int centerWidth = mCenterGroup.getMeasuredWidth();
        int endWidth = mEndGroup.getMeasuredWidth();
        // Keep the center group anchored at the horizontal center of the toolbar whenever the
        // right half has enough room for the end group (which includes the reserved Done slot when
        // edit mode is enabled). mTitle intentionally ellipsizes within the left half before
        // shifting the center group. When the right half cannot fit the end group, constrain the
        // center group directly before the end-aligned end group so the end group is never clipped
        // and mTitle shrinks cleanly within the remaining start space.
        boolean canCenterInParent = availableWidth >= centerWidth + 2 * endWidth;
        applyLayoutMode(
                canCenterInParent ? LayoutMode.CENTER_IN_PARENT : LayoutMode.CENTER_BEFORE_END);
    }

    int getDoneButtonWidthWithMarginsPx() {
        if (mDoneButton == null) return 0;
        int unspecified = MeasureSpec.makeMeasureSpec(0, MeasureSpec.UNSPECIFIED);
        mDoneButton.measure(unspecified, unspecified);
        int width = mDoneButton.getMeasuredWidth();
        if (mDoneButton.getLayoutParams() instanceof MarginLayoutParams) {
            MarginLayoutParams marginParams = (MarginLayoutParams) mDoneButton.getLayoutParams();
            width += marginParams.getMarginStart() + marginParams.getMarginEnd();
        }
        return width;
    }

    private void applyLayoutMode(@LayoutMode int targetMode) {
        if (mLayoutMode == targetMode
                || mConstraintLayout == null
                || mTitle == null
                || mCenterGroup == null
                || mEndGroup == null) {
            return;
        }
        ConstraintSet constraintSet = new ConstraintSet();
        constraintSet.clone(mConstraintLayout);
        switch (targetMode) {
            case LayoutMode.CENTER_HIDDEN:
                constraintSet.connect(
                        R.id.pdf_title,
                        ConstraintSet.END,
                        R.id.pdf_toolbar_group_end,
                        ConstraintSet.START,
                        0);
                constraintSet.setHorizontalBias(R.id.pdf_title, 0.0f);
                break;
            case LayoutMode.CENTER_IN_PARENT:
                constraintSet.connect(
                        R.id.pdf_title,
                        ConstraintSet.END,
                        R.id.pdf_toolbar_group_center,
                        ConstraintSet.START,
                        0);
                constraintSet.setHorizontalBias(R.id.pdf_title, 0.0f);
                constraintSet.connect(
                        R.id.pdf_toolbar_group_center,
                        ConstraintSet.START,
                        ConstraintSet.PARENT_ID,
                        ConstraintSet.START,
                        0);
                constraintSet.connect(
                        R.id.pdf_toolbar_group_center,
                        ConstraintSet.END,
                        ConstraintSet.PARENT_ID,
                        ConstraintSet.END,
                        0);
                constraintSet.setHorizontalBias(R.id.pdf_toolbar_group_center, 0.5f);
                break;
            case LayoutMode.CENTER_BEFORE_END:
                constraintSet.connect(
                        R.id.pdf_title,
                        ConstraintSet.END,
                        R.id.pdf_toolbar_group_center,
                        ConstraintSet.START,
                        0);
                constraintSet.setHorizontalBias(R.id.pdf_title, 0.0f);
                constraintSet.clear(R.id.pdf_toolbar_group_center, ConstraintSet.START);
                constraintSet.connect(
                        R.id.pdf_toolbar_group_center,
                        ConstraintSet.END,
                        R.id.pdf_toolbar_group_end,
                        ConstraintSet.START,
                        0);
                break;
        }
        constraintSet.applyTo(mConstraintLayout);
        mLayoutMode = targetMode;
    }

    public boolean isDownloadButtonVisible() {
        return mDownloadButton != null && mDownloadButton.getVisibility() == View.VISIBLE;
    }

    public boolean isFitToPageButtonVisible() {
        return mFitToPageButton != null && mFitToPageButton.getVisibility() == View.VISIBLE;
    }

    private void setViewVisibility(@Nullable View view, boolean visible) {
        if (view == null) return;
        int targetVisibility = visible ? View.VISIBLE : View.GONE;
        if (view.getVisibility() != targetVisibility) {
            view.setVisibility(targetVisibility);
        }
    }

    private void setViewsVisibility(@Nullable List<View> views, boolean visible) {
        if (views == null) return;
        for (View view : views) {
            setViewVisibility(view, visible);
        }
    }
}
