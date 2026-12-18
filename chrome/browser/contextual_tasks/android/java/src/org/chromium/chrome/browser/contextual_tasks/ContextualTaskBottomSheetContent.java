// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.contextual_tasks;

import android.view.View;

import androidx.annotation.ColorInt;
import androidx.annotation.IdRes;
import androidx.annotation.Px;
import androidx.annotation.StringRes;

import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab_bottom_sheet.TabBottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent.GlowSpec;

/** Concrete implementation of {@link TabBottomSheetContent} for the Contextual Tasks feature. */
@NullMarked
public class ContextualTaskBottomSheetContent extends TabBottomSheetContent {
    /**
     * Constructor.
     *
     * @param contentView The inflated view for the bottom sheet.
     * @param defaultHeightRatio The default height ratio for the bottom sheet.
     * @param fullHeightRatio The full height ratio for the bottom sheet.
     * @param backgroundColor The background color for the bottom sheet.
     * @param peekViewHeight The height of the peek view in pixels.
     * @param peekViewContainerId The resource ID for the peek view container.
     * @param onBackPressed Callback run when the back button/swipe is triggered.
     * @param closeWatcherBackPressStateSupplier Whether back should go to an active CloseWatcher in
     *     the sheet's WebContents instead of collapsing the sheet.
     * @param onCloseWatcherBackPressed Sends back to the CloseWatcher.
     */
    public ContextualTaskBottomSheetContent(
            View contentView,
            float defaultHeightRatio,
            float fullHeightRatio,
            @ColorInt int backgroundColor,
            @Px int peekViewHeight,
            @IdRes int peekViewContainerId,
            Runnable onBackPressed,
            NonNullObservableSupplier<Boolean> closeWatcherBackPressStateSupplier,
            Runnable onCloseWatcherBackPressed) {
        super(
                contentView,
                defaultHeightRatio,
                fullHeightRatio,
                backgroundColor,
                peekViewHeight,
                peekViewContainerId,
                onBackPressed,
                closeWatcherBackPressStateSupplier,
                onCloseWatcherBackPressed);
    }

    @Override
    public @Nullable GlowSpec getSheetBackgroundGlowSpecOverride() {
        return null;
    }

    @Override
    public @StringRes int getSheetHalfHeightAccessibilityStringId() {
        return R.string.tab_bottom_sheet_half_height;
    }

    @Override
    public @StringRes int getSheetFullHeightAccessibilityStringId() {
        return R.string.tab_bottom_sheet_full_height;
    }

    @Override
    public @StringRes int getSheetClosedAccessibilityStringId() {
        return R.string.tab_bottom_sheet_closed;
    }
}
