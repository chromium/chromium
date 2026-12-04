// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.merchant_viewer;

import android.content.Context;
import android.view.View;

import androidx.annotation.StringRes;

import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.build.annotations.NullMarked;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetType;

import java.util.function.Supplier;

/**
 * An implementation of {@link BottomSheetContent} for the merchant trust bottom sheet experience.
 */
@NullMarked
public class MerchantTrustBottomSheetContent implements BottomSheetContent {
    private static final BottomSheetType BOTTOM_SHEET_TYPE =
            new BottomSheetType.Builder().setUserInitiated(true).build();

    /** Ratio of the height when in half mode. */
    private static final float HALF_HEIGHT_RATIO = 0.6f;

    /** Ratio of the height when in full mode. Used in half-open variation. */
    public static final float FULL_HEIGHT_RATIO = 0.9f;

    private final View mToolbarView;
    private final View mContentView;
    private final Supplier<Integer> mVerticalScrollOffset;
    private final Runnable mBackPressCallback;

    /** Creates a new instance. */
    public MerchantTrustBottomSheetContent(
            View toolbarView,
            View contentView,
            Supplier<Integer> verticalScrollOffset,
            Runnable backPressHandler) {
        mToolbarView = toolbarView;
        mContentView = contentView;
        mVerticalScrollOffset = verticalScrollOffset;
        mBackPressCallback = backPressHandler;
    }

    @Override
    public View getContentView() {
        return mContentView;
    }

    @Override
    public View getToolbarView() {
        return mToolbarView;
    }

    @Override
    public int getVerticalScrollOffset() {
        return mVerticalScrollOffset.get();
    }

    @Override
    public void destroy() {}

    @Override
    public BottomSheetType getSheetType() {
        return BOTTOM_SHEET_TYPE;
    }

    @Override
    public int getPriority() {
        return ContentPriority.HIGH;
    }

    @Override
    public boolean swipeToDismissEnabled() {
        return true;
    }

    @Override
    public boolean showHandlebar() {
        return true;
    }

    @Override
    public float getHalfHeightRatio() {
        return HALF_HEIGHT_RATIO;
    }

    @Override
    public float getFullHeightRatio() {
        return FULL_HEIGHT_RATIO;
    }

    @Override
    public boolean handleBackPress() {
        mBackPressCallback.run();
        return true;
    }

    @Override
    public NonNullObservableSupplier<Boolean> getBackPressStateChangedSupplier() {
        return ObservableSuppliers.alwaysTrue();
    }

    @Override
    public void onBackPressed() {
        mBackPressCallback.run();
    }

    @Override
    public String getSheetContentDescription(Context context) {
        return context.getString(R.string.merchant_viewer_preview_sheet_description);
    }

    @Override
    public @StringRes int getSheetHalfHeightAccessibilityStringId() {
        return R.string.merchant_viewer_preview_sheet_opened_half;
    }

    @Override
    public @StringRes int getSheetFullHeightAccessibilityStringId() {
        return R.string.merchant_viewer_preview_sheet_opened_full;
    }

    @Override
    public @StringRes int getSheetClosedAccessibilityStringId() {
        return R.string.merchant_viewer_preview_sheet_closed;
    }
}
