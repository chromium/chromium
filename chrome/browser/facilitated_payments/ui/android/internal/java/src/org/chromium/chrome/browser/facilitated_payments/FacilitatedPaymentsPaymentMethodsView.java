// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.facilitated_payments;

import android.content.Context;
import android.content.res.Resources;
import android.view.LayoutInflater;
import android.view.View;
import android.widget.FrameLayout;

import androidx.annotation.StringRes;

import org.chromium.base.Callback;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetType;
import org.chromium.components.browser_ui.bottomsheet.UserCriticalFeature;
import org.chromium.components.facilitated_payments.core.ui_utils.UiEvent;
import org.chromium.ui.base.LocalizationUtils;

/**
 * This class is responsible for rendering the various screens of a Facilitated Payments flow in a
 * bottom sheet. It is a View in the Model-View-Controller component and doesn't inherit but holds
 * Android Views.
 */
@NullMarked
class FacilitatedPaymentsPaymentMethodsView implements BottomSheetContent {
    private static final BottomSheetType BOTTOM_SHEET_TYPE =
            new BottomSheetType.Builder()
                    .setUserCritical(UserCriticalFeature.FACILITATED_PAYMENTS_PAYMENT_METHODS)
                    .build();

    // Holds the screens to be displayed in the bottom sheet. To show different screens, simply swap
    // the view contained.
    private final FrameLayout mScreenHolder;
    private final BottomSheetController mBottomSheetController;
    // The screen currently being shown.
    private @Nullable FacilitatedPaymentsSequenceView mCurrentScreen;
    // The new screen to be shown replacing {@link #mCurrentScreen}.
    private @Nullable FacilitatedPaymentsSequenceView mNextScreen;
    private @Nullable Callback<Integer> mUiEventListener;
    private boolean mHasCustomLifecycle;

    private final BottomSheetObserver mBottomSheetObserver =
            new BottomSheetObserver() {
                @Override
                public void onSheetClosed(@StateChangeReason int reason) {
                    if (mBottomSheetController.getCurrentSheetContent()
                            != FacilitatedPaymentsPaymentMethodsView.this) {
                        return;
                    }
                    assert mUiEventListener != null;
                    switch (reason) {
                        case StateChangeReason.BACK_PRESS: // Intentional fallthrough.
                        case StateChangeReason.SWIPE: // Intentional fallthrough.
                        case StateChangeReason.OMNIBOX_FOCUS: // Intentional fallthrough.
                        case StateChangeReason.TAP_SCRIM:
                            mUiEventListener.onResult(UiEvent.SCREEN_CLOSED_BY_USER);
                            break;
                        case StateChangeReason.NAVIGATION: // Intentional fallthrough.
                        case StateChangeReason.COMPOSITED_UI: // Intentional fallthrough.
                        case StateChangeReason.VR: // Intentional fallthrough.
                        case StateChangeReason.PROMOTE_TAB: // Intentional fallthrough.
                        case StateChangeReason.INTERACTION_COMPLETE: // Intentional fallthrough.
                        case StateChangeReason.NONE:
                            mUiEventListener.onResult(UiEvent.SCREEN_CLOSED_NOT_BY_USER);
                            break;
                    }
                    mCurrentScreen = null;
                    mBottomSheetController.removeObserver(mBottomSheetObserver);
                }
            };

    /**
     * Constructs a FacilitatedPaymentsPaymentMethodsView which creates, modifies, and shows the
     * bottom sheet.
     *
     * @param context A {@link Context} used to load resources and inflate the sheet.
     * @param bottomSheetController The {@link BottomSheetController} used to show/hide the sheet.
     */
    FacilitatedPaymentsPaymentMethodsView(
            Context context, BottomSheetController bottomSheetController) {
        mBottomSheetController = bottomSheetController;
        mScreenHolder =
                (FrameLayout)
                        LayoutInflater.from(context)
                                .inflate(R.layout.facilitated_payments_sequence_view, null);

        // Apply RTL layout changes.
        int layoutDirection =
                LocalizationUtils.isLayoutRtl()
                        ? View.LAYOUT_DIRECTION_RTL
                        : View.LAYOUT_DIRECTION_LTR;
        mScreenHolder.setLayoutDirection(layoutDirection);
    }

    /**
     * If set to true, requests to show the bottom sheet. Otherwise, requests to hide the sheet.
     *
     * @param isVisible A boolean describing whether to show or hide the sheet.
     */
    void setVisible(boolean isVisible) {
        if (isVisible) {
            assert mUiEventListener != null && mNextScreen != null;
            // Fail fast if this view's sheet is in the middle of animating closed.
            if (mBottomSheetController.getCurrentSheetContent() == this
                    && mBottomSheetController.isSheetHiding()) {
                mUiEventListener.onResult(UiEvent.SCREEN_COULD_NOT_BE_SHOWN);
                mCurrentScreen = null;
                mNextScreen = null;
                return;
            } else if (mCurrentScreen != null) {
                // If this view is already showing a screen, swap it with {@link #mNextScreen}.
                mScreenHolder.addView(mNextScreen.getView());
                mScreenHolder.removeView(mCurrentScreen.getView());
            } else {
                // Open the bottom sheet and show {@link #mNextScreen}.
                assert mCurrentScreen == null;
                mScreenHolder.removeAllViews();
                mBottomSheetController.addObserver(mBottomSheetObserver);
                mScreenHolder.addView(mNextScreen.getView());
                @ShowContentResult
                int result =
                        mBottomSheetController.requestShowContentWithResult(
                                this, /* animate= */ true);
                if (result != ShowContentResult.SHOWN) {
                    mBottomSheetController.removeObserver(mBottomSheetObserver);
                    if (result == ShowContentResult.QUEUED) {
                        // Retract the queued sheet before reporting failure so it is not left in
                        // the queue without an observer.
                        mBottomSheetController.hideContent(this, /* animate= */ false);
                    }
                    mNextScreen = null;
                    mUiEventListener.onResult(UiEvent.SCREEN_COULD_NOT_BE_SHOWN);
                    return;
                }
            }
            // Update the reference for {@link mCurrentScreen} to the current screen being shown.
            mCurrentScreen = mNextScreen;
            mNextScreen = null;
            mUiEventListener.onResult(UiEvent.NEW_SCREEN_SHOWN);
        } else {
            mBottomSheetController.hideContent(this, true);
            mCurrentScreen = null;
            if (mBottomSheetController.getCurrentSheetContent() != this) {
                mNextScreen = null;
                mBottomSheetController.removeObserver(mBottomSheetObserver);
            }
        }
    }

    /**
     * Sets a new listener that reacts to bottom sheet UI events.
     *
     * @param uiEventListener A {@link Callback<Integer>}.
     */
    void setUiEventListener(Callback<Integer> uiEventListener) {
        mUiEventListener = uiEventListener;
    }

    /**
     * Sets a bit informing whether or not the bottom sheet closes on page navigations.
     *
     * @param survivesNavigation A boolean which if set to true prevents the bottom sheet from
     *     closing during page navigations.
     */
    void setSurvivesNavigation(boolean survivesNavigation) {
        mHasCustomLifecycle = survivesNavigation;
    }

    /**
     * @return {@link #mScreenHolder}, the parent view where the screen to be shown is added.
     */
    FrameLayout getScreenHolder() {
        return mScreenHolder;
    }

    /**
     * Sets the screen to be shown in the bottom sheet.
     *
     * @param nextScreen The screen to be shown.
     */
    void setNextScreen(FacilitatedPaymentsSequenceView nextScreen) {
        mNextScreen = nextScreen;
    }

    @Override
    public View getContentView() {
        return mScreenHolder;
    }

    @Override
    public @Nullable View getToolbarView() {
        return null;
    }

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
        return false;
    }

    @Override
    public boolean showHandlebar() {
        return true;
    }

    @Override
    public boolean hasCustomLifecycle() {
        return mHasCustomLifecycle;
    }

    @Override
    public float getHalfHeightRatio() {
        return HeightMode.DISABLED;
    }

    @Override
    public float getFullHeightRatio() {
        return HeightMode.WRAP_CONTENT;
    }

    @Override
    public void destroy() {}

    @Override
    public int getVerticalScrollOffset() {
        // The bottom sheet can query the scroll offset while it is animating closed, after
        // {@link #setVisible(boolean)} has already cleared {@link #mCurrentScreen}.
        return mCurrentScreen == null ? 0 : mCurrentScreen.getVerticalScrollOffset();
    }

    @Override
    public @StringRes int getSheetHalfHeightAccessibilityStringId() {
        // Half-height is disabled so no need for an accessibility string.
        assert false : "This method should not be called";
        return Resources.ID_NULL;
    }

    @Override
    public @StringRes int getSheetFullHeightAccessibilityStringId() {
        return R.string.facilitated_payments_payment_methods_bottom_sheet_full_height;
    }

    @Override
    public @StringRes int getSheetClosedAccessibilityStringId() {
        return R.string.facilitated_payments_payment_methods_bottom_sheet_closed;
    }
}
