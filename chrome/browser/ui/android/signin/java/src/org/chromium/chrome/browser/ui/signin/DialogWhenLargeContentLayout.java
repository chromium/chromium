// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin;

import android.content.Context;
import android.content.res.Configuration;
import android.content.res.Resources;
import android.util.DisplayMetrics;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewParent;
import android.widget.FrameLayout;

import androidx.annotation.AnyRes;
import androidx.annotation.ColorInt;
import androidx.annotation.DimenRes;
import androidx.annotation.Px;

import org.chromium.base.DeviceInfo;
import org.chromium.base.ResettersForTesting;
import org.chromium.build.annotations.NullMarked;
import org.chromium.ui.base.ViewUtils;

/**
 * Layout that sizes itself with constraints similar to DialogWhenLarge: on large screens and
 * automotive, the view is shown in a dialog-like style and takes a fixed percentage of the screen,
 * given by the constants below.
 */
@NullMarked
public class DialogWhenLargeContentLayout extends FrameLayout {
    private final TypedValue mFixedWidthMajor = new TypedValue();
    private final TypedValue mFixedWidthMinor = new TypedValue();
    private final TypedValue mFixedHeightMajor = new TypedValue();
    private final TypedValue mFixedHeightMinor = new TypedValue();
    private @DimenRes int mMaxWidthRes;
    private @DimenRes int mMaxHeightRes;
    private @Px int mMaxWidthPx;
    private @Px int mMaxHeightPx;

    private static boolean sShouldShowAsDialogForTesting;

    /**
     * Wraps contentView into layout that resembles DialogWhenLarge. The layout centers the content
     * and dims the background to simulate a modal dialog.
     *
     * @param contentView The view to wrap.
     * @param backgroundColor The color of the background upon which the dialog is showing.
     */
    public static View wrapInDialogWhenLargeLayout(
            View contentView, @ColorInt int backgroundColor) {
        DialogWhenLargeContentLayout layout =
                new DialogWhenLargeContentLayout(contentView.getContext());
        layout.addView(contentView);

        layout.setBackgroundResource(R.drawable.bg_white_dialog);
        layout.setClipToOutline(true);

        // We need an outer layout for two things:
        //   * centering the content
        //   * dimming the background
        FrameLayout outerLayout = new FrameLayout(contentView.getContext());
        outerLayout.addView(
                layout,
                new FrameLayout.LayoutParams(
                        ViewGroup.LayoutParams.WRAP_CONTENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT,
                        Gravity.CENTER));
        outerLayout.setBackgroundColor(backgroundColor);
        return outerLayout;
    }

    /**
     * Wraps contentView into layout that resembles DialogWhenLarge. The layout centers the content
     * and dims the background to simulate a modal dialog.
     */
    static View wrapInDialogWhenLargeLayout(View contentView) {
        int backgroundColor = contentView.getContext().getColor(R.color.modal_dialog_scrim_color);
        return wrapInDialogWhenLargeLayout(contentView, backgroundColor);
    }

    /**
     * Returns true if DialogWhenLargeContentLayout should show as a dialog instead of fullscreen in
     * the given context.
     */
    public static boolean shouldShowAsDialog(Context context) {
        Configuration configuration = context.getResources().getConfiguration();
        if (sShouldShowAsDialogForTesting) {
            return true;
        }
        return configuration.isLayoutSizeAtLeast(Configuration.SCREENLAYOUT_SIZE_LARGE);
    }

    public static void enableShouldShowAsDialogForTesting(boolean shouldShowAsDialog) {
        sShouldShowAsDialogForTesting = shouldShowAsDialog;
        ResettersForTesting.register(() -> sShouldShowAsDialogForTesting = false);
    }

    /**
     * Limits the size of the dialog.
     *
     * @param contentView The view that was passed to {@link #wrapInDialogWhenLargeLayout(View,
     *     int)}.
     * @param maxWidthRes Dimension resource for the max dialog width. {@link Resources#ID_NULL} or
     *     a dimension of 0 means no limit.
     * @param maxHeightRes Dimension resource for the max dialog height. {@link Resources#ID_NULL}
     *     or a dimension of 0 means no limit.
     */
    public static void setMaxSize(
            View contentView, @DimenRes int maxWidthRes, @DimenRes int maxHeightRes) {
        ViewParent parent = contentView.getParent();
        assert parent instanceof DialogWhenLargeContentLayout;
        DialogWhenLargeContentLayout layout = (DialogWhenLargeContentLayout) parent;
        if (layout.mMaxWidthRes == maxWidthRes && layout.mMaxHeightRes == maxHeightRes) return;
        layout.mMaxWidthRes = maxWidthRes;
        layout.mMaxHeightRes = maxHeightRes;
        layout.updateConstraints();
        ViewUtils.requestLayout(layout, "DialogWhenLargeContentLayout.setMaxSize");
    }

    private DialogWhenLargeContentLayout(Context context) {
        super(context);
        updateConstraints();
    }

    /**
     * Wrapper around Resources.getValue() that translates Resources.NotFoundException into false
     * return value. Otherwise the function returns true.
     */
    private boolean safeGetResourceValue(@AnyRes int id, TypedValue value) {
        try {
            getContext().getResources().getValue(id, value, true);
            return true;
        } catch (Resources.NotFoundException e) {
            return false;
        }
    }

    private void updateConstraints() {
        // Fetch size constraints. These are copies of corresponding abc_* AppCompat values,
        // because abc_* values are private, and even though corresponding theme attributes
        // are public in AppCompat (e.g. windowFixedWidthMinor), there is no guarantee that
        // AppCompat.DialogWhenLarge is actually defined by AppCompat and not based on
        // system DialogWhenLarge theme.
        // Note that we don't care about the return values, because onMeasure() handles null
        // constraints (and they will be null when the device is not considered "large").
        if (DeviceInfo.isAutomotive()) {
            safeGetResourceValue(R.dimen.dialog_fixed_width_minor_automotive, mFixedWidthMinor);
            safeGetResourceValue(R.dimen.dialog_fixed_width_major_automotive, mFixedWidthMajor);
            safeGetResourceValue(R.dimen.dialog_fixed_height_minor_automotive, mFixedHeightMinor);
            safeGetResourceValue(R.dimen.dialog_fixed_height_major_automotive, mFixedHeightMajor);
        } else {
            safeGetResourceValue(R.dimen.dialog_fixed_width_minor, mFixedWidthMinor);
            safeGetResourceValue(R.dimen.dialog_fixed_width_major, mFixedWidthMajor);
            safeGetResourceValue(R.dimen.dialog_fixed_height_minor, mFixedHeightMinor);
            safeGetResourceValue(R.dimen.dialog_fixed_height_major, mFixedHeightMajor);
        }

        mMaxWidthPx = getMaxSizePx(mMaxWidthRes);
        mMaxHeightPx = getMaxSizePx(mMaxHeightRes);
    }

    private @Px int getMaxSizePx(@DimenRes int res) {
        if (res == Resources.ID_NULL || !shouldShowAsDialog(getContext())) {
            return Integer.MAX_VALUE;
        }
        int px = getContext().getResources().getDimensionPixelSize(res);
        return px > 0 ? px : Integer.MAX_VALUE;
    }

    @Override
    protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
        final DisplayMetrics metrics = getContext().getResources().getDisplayMetrics();
        final boolean isPortrait = metrics.widthPixels < metrics.heightPixels;

        // Constraint handling is adapted from
        // sdk/sources/android-25/android/support/v7/widget/ContentFrameLayout.java.
        final int widthMode = MeasureSpec.getMode(widthMeasureSpec);
        assert widthMode == MeasureSpec.AT_MOST;
        {
            final TypedValue tvw = isPortrait ? mFixedWidthMinor : mFixedWidthMajor;
            int widthSize = MeasureSpec.getSize(widthMeasureSpec);
            if (tvw.type != TypedValue.TYPE_NULL) {
                assert tvw.type == TypedValue.TYPE_FRACTION;
                int width = (int) tvw.getFraction(metrics.widthPixels, metrics.widthPixels);
                widthSize = Math.min(Math.min(width, mMaxWidthPx), widthSize);
            }
            // This either sets the width calculated from the constraints, or simply
            // takes all of the available space (as if MATCH_PARENT was specified).
            // The behavior is similar to how DialogWhenLarge windows are sized - they
            // are either sized by the constraints, or are full screen, but are never
            // sized based on the content size.
            widthMeasureSpec = MeasureSpec.makeMeasureSpec(widthSize, MeasureSpec.EXACTLY);
        }

        // This is similar to the above block that calculates width.
        final int heightMode = MeasureSpec.getMode(heightMeasureSpec);
        assert heightMode == MeasureSpec.AT_MOST;
        {
            final TypedValue tvh = isPortrait ? mFixedHeightMajor : mFixedHeightMinor;
            int heightSize = MeasureSpec.getSize(heightMeasureSpec);
            if (tvh.type != TypedValue.TYPE_NULL) {
                assert tvh.type == TypedValue.TYPE_FRACTION;

                // Calculate height from the View's measureSpec to account for larger status
                // bar and back toolbar on automotive devices.
                int referenceHeight = DeviceInfo.isAutomotive() ? heightSize : metrics.heightPixels;

                int height = (int) tvh.getFraction(referenceHeight, referenceHeight);
                heightSize = Math.min(Math.min(height, mMaxHeightPx), heightSize);
            }
            heightMeasureSpec = MeasureSpec.makeMeasureSpec(heightSize, MeasureSpec.EXACTLY);
        }

        super.onMeasure(widthMeasureSpec, heightMeasureSpec);
    }

    @Override
    protected void onConfigurationChanged(Configuration newConfig) {
        super.onConfigurationChanged(newConfig);
        updateConstraints();
        setClipToOutline(shouldShowAsDialog(getContext()));
    }
}
