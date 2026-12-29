// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab_bottom_sheet;

import android.content.Context;
import android.view.View;

import androidx.annotation.ColorInt;
import androidx.annotation.IdRes;
import androidx.annotation.Px;
import androidx.annotation.StringRes;

import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.build.NullUtil;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent.GlowSpec;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent.HeightMode;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetType;

import java.util.function.BooleanSupplier;

/** The bottom sheet content for the tab bottom sheet. */
@NullMarked
public abstract class TabBottomSheetContent implements BottomSheetContent {
    private static final BottomSheetType BOTTOM_SHEET_TYPE =
            new BottomSheetType.Builder()
                    .setUserInitiated(true)
                    .setModal(false)
                    .setPersistent(true)
                    .build();

    private final View mContentView;
    private final float mDefaultHeightRatio;

    @SuppressWarnings(
            "UnusedVariable") // Used by getMaxResizeContentHeightRatio() in downstream CL.
    private final float mFullHeightRatio;

    private final @ColorInt int mBackgroundColor;
    private final @Px int mPeekViewHeight;
    private final Runnable mOnBackPressed;
    private BooleanSupplier mCanCoverBottomControlsSupplier = () -> true;
    private final NonNullObservableSupplier<Boolean> mCloseWatcherBackPressStateSupplier;
    private final Runnable mOnCloseWatcherBackPressed;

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
    public TabBottomSheetContent(
            View contentView,
            float defaultHeightRatio,
            float fullHeightRatio,
            @ColorInt int backgroundColor,
            @Px int peekViewHeight,
            @IdRes int peekViewContainerId,
            Runnable onBackPressed,
            NonNullObservableSupplier<Boolean> closeWatcherBackPressStateSupplier,
            Runnable onCloseWatcherBackPressed) {
        mContentView = contentView;
        mDefaultHeightRatio = defaultHeightRatio;
        mFullHeightRatio = fullHeightRatio;
        mBackgroundColor = backgroundColor;
        mPeekViewHeight = peekViewHeight;
        mOnBackPressed = onBackPressed;
        mCloseWatcherBackPressStateSupplier = closeWatcherBackPressStateSupplier;
        mOnCloseWatcherBackPressed = onCloseWatcherBackPressed;

        View view = mContentView.findViewById(peekViewContainerId);
        View peekContainer = NullUtil.assertNonNull(view);
        peekContainer.setBackgroundColor(mBackgroundColor);
    }

    @Override
    public abstract @Nullable GlowSpec getSheetBackgroundGlowSpecOverride();

    @Override
    public View getContentView() {
        return mContentView;
    }

    @Nullable
    @Override
    public View getToolbarView() {
        return null;
    }

    @Override
    public int getVerticalScrollOffset() {
        return 0;
    }

    @Override
    public void destroy() {}

    @Override
    public BottomSheetType getSheetType() {
        return BOTTOM_SHEET_TYPE;
    }

    @Override
    public int getPriority() {
        return BottomSheetContent.ContentPriority.COBROWSE;
    }

    @Override
    public boolean hasCustomLifecycle() {
        return true;
    }

    @Override
    public boolean hasCustomScrimLifecycle() {
        // No scrim.
        return true;
    }

    @Override
    public @ColorInt int getSheetBackgroundColorOverride() {
        return mBackgroundColor;
    }

    @Override
    public NonNullObservableSupplier<Boolean> getBackPressStateChangedSupplier() {
        return mCloseWatcherBackPressStateSupplier;
    }

    @Override
    public void onBackPressed() {
        // Only called while getBackPressStateChangedSupplier() is true.
        mOnCloseWatcherBackPressed.run();
    }

    @Override
    public boolean handleBackPress() {
        mOnBackPressed.run();
        return true;
    }

    @Override
    public boolean swipeToDismissEnabled() {
        return false;
    }

    /**
     * Called with the sheet container's bottom margin when the content is shown and when it
     * changes.
     */
    public void onBottomMarginChanged(@Px int bottomMargin) {}

    /**
     * Called with the bottom inset, in px, that the WebUI keeps clear in edge-to-edge. Called when
     * the content is created and when the inset changes.
     */
    public void onBottomSafeAreaInsetChanged(@Px int bottomInset) {}

    @Override
    public int getPeekHeight() {
        return mPeekViewHeight;
    }

    @Override
    public float getHalfHeightRatio() {
        // TODO(crbug.com/502611927): Update this for AIM.
        return (ChromeFeatures.TabBottomSheet.isEnabled()
                        && ChromeFeatureList.sTabBottomSheetResizeWebview.isEnabled())
                ? mDefaultHeightRatio
                : HeightMode.DISABLED;
    }

    @Override
    public float getFullHeightRatio() {
        // TODO(crbug.com/502611927): Update this for AIM.
        return (ChromeFeatures.TabBottomSheet.isEnabled()
                        && ChromeFeatureList.sTabBottomSheetResizeWebview.isEnabled())
                ? HeightMode.RESIZE_CONTENT
                : HeightMode.WRAP_CONTENT;
    }

    @Override
    public float getMaxResizeContentHeightRatio() {
        return mFullHeightRatio;
    }

    @Override
    public String getSheetContentDescription(Context context) {
        return "";
    }

    @Override
    public boolean skipHalfStateOnScrollingDown() {
        return false;
    }

    @Override
    public abstract @StringRes int getSheetHalfHeightAccessibilityStringId();

    @Override
    public abstract @StringRes int getSheetFullHeightAccessibilityStringId();

    @Override
    public abstract @StringRes int getSheetClosedAccessibilityStringId();

    @Override
    public boolean canBeSuppressed(BottomSheetContent nextContent) {
        return true;
    }

    @Override
    public boolean actsAsBrowserControls() {
        // TODO(crbug.com/491512853): Revisit if this is correct for landscape mode or in non-PEEK
        // states. For now, always returning true seems most correct.
        return true;
    }

    /**
     * Sets the supplier used to check whether the bottom sheet can cover the bottom browser
     * controls.
     */
    public void setCanCoverBottomControlsSupplier(BooleanSupplier canCoverBottomControlsSupplier) {
        mCanCoverBottomControlsSupplier = canCoverBottomControlsSupplier;
    }

    @Override
    public boolean coversBottomControls() {
        return ChromeFeatures.TabBottomSheet.isEnabled()
                && ChromeFeatureList.sTabBottomSheetEdgeToEdge.isEnabled()
                && mCanCoverBottomControlsSupplier.getAsBoolean();
    }

    @Override
    public boolean allowInSheetContentSnackbars() {
        return false;
    }

    @Override
    public boolean shouldRestoreStateOnUnsuppress() {
        return false;
    }

    @Override
    public boolean shouldRoundTopCornersAtPeek() {
        return false;
    }
}
