// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.recent_tabs;

import static org.chromium.chrome.browser.recent_tabs.RestoreTabsProperties.ScreenType.DEVICE_SCREEN;
import static org.chromium.chrome.browser.recent_tabs.RestoreTabsProperties.ScreenType.HOME_SCREEN;
import static org.chromium.chrome.browser.recent_tabs.RestoreTabsProperties.ScreenType.REVIEW_TABS_SCREEN;
import static org.chromium.chrome.browser.recent_tabs.RestoreTabsProperties.ScreenType.UNINITIALIZED;

import android.content.Context;
import android.view.View;
import android.widget.ScrollView;

import androidx.annotation.StringRes;
import androidx.recyclerview.widget.RecyclerView;

import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetType;
import org.chromium.ui.modelutil.PropertyModel;

/** The bottom sheet content for the Restore Tabs promo. */
@NullMarked
public class RestoreTabsPromoSheetContent implements BottomSheetContent {
    private static final BottomSheetType SHEET_TYPE = new BottomSheetType.Builder().build();

    private final View mContentView;
    private final PropertyModel mModel;
    private final BottomSheetController mBottomSheetController;
    private final BottomSheetObserver mBottomSheetOpenedObserver;
    private final RestoreTabsBackPressHandler mBackPressHandler;
    private final SettableNonNullObservableSupplier<Boolean> mBackPressStateChangedSupplier =
            ObservableSuppliers.createNonNull(false);
    private ScrollView mScrollView;
    private RecyclerView mRecyclerView;

    public RestoreTabsPromoSheetContent(
            View contentView, PropertyModel model, BottomSheetController bottomSheetController) {
        mContentView = contentView;
        mModel = model;
        mBottomSheetController = bottomSheetController;
        mScrollView = mContentView.findViewById(R.id.restore_tabs_promo_sheet_scrollview);
        mRecyclerView = mContentView.findViewById(R.id.restore_tabs_detail_screen_recycler_view);
        mBackPressHandler = new RestoreTabsBackPressHandler(model);

        mBottomSheetOpenedObserver =
                new BottomSheetObserver() {
                    @Override
                    public void onSheetOpened(@BottomSheetController.StateChangeReason int reason) {
                        mBackPressStateChangedSupplier.set(true);
                    }

                    @Override
                    public void onSheetClosed(@BottomSheetController.StateChangeReason int reason) {
                        mBackPressStateChangedSupplier.set(false);
                        mBottomSheetController.removeObserver(mBottomSheetOpenedObserver);
                    }
                };
        mBottomSheetController.addObserver(mBottomSheetOpenedObserver);
    }

    @Override
    public View getContentView() {
        return mContentView;
    }

    @Nullable
    @Override
    public View getToolbarView() {
        return null;
    }

    /**
     * The vertical scroll offset of the recycler view's list containing the user's devices
     * or the currently selected device's tab items. The offset prevents scroll flinging from
     * dismissing the sheet.
     */
    @Override
    public int getVerticalScrollOffset() {
        int currentScreen = mModel.get(RestoreTabsProperties.CURRENT_SCREEN);

        if (currentScreen == HOME_SCREEN) {
            if (mScrollView != null) {
                // Calculate the scroll position of the scrollview and make sure it is
                // non-zero, otherwise allows swipe to dismiss on the bottom sheet.
                return mScrollView.getScrollY();
            }
        } else if (currentScreen == DEVICE_SCREEN || currentScreen == REVIEW_TABS_SCREEN) {
            // Get the first item in the recycler view to make sure it is scrolled off-screen
            // (has non-zero value) otherwise allow swipe to dismiss on the bottom sheet.
            View v = mRecyclerView.getChildAt(0);
            return v == null ? 0 : -(v.getTop() - mRecyclerView.getPaddingTop());
        }

        return 0;
    }

    @Override
    public void destroy() {
        mBackPressStateChangedSupplier.set(false);
        mBottomSheetController.removeObserver(mBottomSheetOpenedObserver);
    }

    @Override
    public BottomSheetType getSheetType() {
        return SHEET_TYPE;
    }

    @Override
    public int getPriority() {
        return BottomSheetContent.ContentPriority.HIGH;
    }

    @Override
    public float getFullHeightRatio() {
        return BottomSheetContent.HeightMode.WRAP_CONTENT;
    }

    @Override
    public boolean handleBackPress() {
        mBackPressHandler.backPressOnCurrentScreen();
        return mModel.get(RestoreTabsProperties.CURRENT_SCREEN) != UNINITIALIZED;
    }

    @Override
    public NonNullObservableSupplier<Boolean> getBackPressStateChangedSupplier() {
        return mBackPressStateChangedSupplier;
    }

    @Override
    public void onBackPressed() {
        mBackPressHandler.backPressOnCurrentScreen();
    }

    @Override
    public boolean swipeToDismissEnabled() {
        return true;
    }

    @Override
    public String getSheetContentDescription(Context context) {
        return context.getString(R.string.restore_tabs_content_description);
    }

    @Override
    public @StringRes int getSheetClosedAccessibilityStringId() {
        return R.string.restore_tabs_sheet_closed;
    }

    @Override
    public @StringRes int getSheetHalfHeightAccessibilityStringId() {
        return R.string.restore_tabs_content_description;
    }

    @Override
    public @StringRes int getSheetFullHeightAccessibilityStringId() {
        return R.string.restore_tabs_content_description;
    }

    void setRecyclerViewForTesting(RecyclerView recyclerView) {
        mRecyclerView = recyclerView;
    }

    void setScrollViewForTesting(ScrollView scrollView) {
        mScrollView = scrollView;
    }
}
