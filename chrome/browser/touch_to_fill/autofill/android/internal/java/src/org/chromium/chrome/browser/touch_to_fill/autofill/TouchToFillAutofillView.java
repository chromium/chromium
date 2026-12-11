// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.touch_to_fill.autofill;

import android.content.Context;
import android.content.res.Resources;
import android.view.LayoutInflater;
import android.view.View;

import androidx.annotation.StringRes;
import androidx.recyclerview.widget.LinearLayoutManager;
import androidx.recyclerview.widget.RecyclerView;
import androidx.recyclerview.widget.RecyclerView.Adapter;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.touch_to_fill.R;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetType;
import org.chromium.components.browser_ui.bottomsheet.UserCriticalFeature;

/**
 * This class is responsible for rendering the bottom sheet which displays the TouchToFillAutofill
 * notice. It is a View in this MVC component and holds Android Views.
 */
@NullMarked
class TouchToFillAutofillView implements BottomSheetContent {
    private static final BottomSheetType BOTTOM_SHEET_TYPE =
            new BottomSheetType.Builder()
                    .setUserCritical(UserCriticalFeature.TOUCH_TO_FILL_AUTOFILL)
                    .build();

    private final BottomSheetController mBottomSheetController;
    private final View mContentView;
    private @Nullable Runnable mDismissHandler;
    private boolean mIsShowing;
    private @StringRes int mSheetFullHeightDescriptionId;
    private @StringRes int mSheetClosedDescriptionId;

    private final BottomSheetObserver mBottomSheetObserver =
            new BottomSheetObserver() {
                @Override
                public void onSheetClosed(@BottomSheetController.StateChangeReason int reason) {
                    if (mBottomSheetController.getCurrentSheetContent()
                            != TouchToFillAutofillView.this) {
                        return;
                    }
                    mIsShowing = false;
                    if (mDismissHandler != null) {
                        mDismissHandler.run();
                    }
                    mBottomSheetController.removeObserver(mBottomSheetObserver);
                }
            };

    TouchToFillAutofillView(Context context, BottomSheetController bottomSheetController) {
        mBottomSheetController = bottomSheetController;
        mContentView =
                LayoutInflater.from(context)
                        .inflate(R.layout.touch_to_fill_autofill_home_screen, null);
    }

    void setSheetItemListAdapter(Adapter adapter) {
        RecyclerView recyclerView = getContentView().findViewById(R.id.sheet_item_list);
        recyclerView.setLayoutManager(
                new LinearLayoutManager(
                        getContentView().getContext(), LinearLayoutManager.VERTICAL, false));

        recyclerView.setAdapter(adapter);
    }

    void setDismissHandler(Runnable dismissHandler) {
        mDismissHandler = dismissHandler;
    }

    void setSheetFullHeightDescriptionId(@StringRes int sheetFullHeightDescriptionId) {
        mSheetFullHeightDescriptionId = sheetFullHeightDescriptionId;
    }

    void setSheetClosedDescriptionId(@StringRes int sheetClosedDescriptionId) {
        mSheetClosedDescriptionId = sheetClosedDescriptionId;
    }

    boolean setVisible(boolean visible) {
        if (visible == mIsShowing) return true;
        if (visible) {
            mBottomSheetController.addObserver(mBottomSheetObserver);
            @ShowContentResult
            int result =
                    mBottomSheetController.requestShowContentWithResult(this, /* animate= */ true);
            if (result != ShowContentResult.SHOWN) {
                mBottomSheetController.removeObserver(mBottomSheetObserver);
                if (result == ShowContentResult.QUEUED) {
                    mBottomSheetController.hideContent(this, /* animate= */ false);
                }
                return false;
            }
            mIsShowing = true;
        } else {
            mBottomSheetController.hideContent(this, true);
            mIsShowing = false;
        }
        return true;
    }

    // BottomSheetContent implementation:
    @Override
    public View getContentView() {
        return mContentView;
    }

    @Override
    public @Nullable View getToolbarView() {
        return null;
    }

    @Override
    public int getVerticalScrollOffset() {
        RecyclerView recyclerView = mContentView.findViewById(R.id.sheet_item_list);
        return recyclerView.computeVerticalScrollOffset();
    }

    @Override
    public void destroy() {
        mBottomSheetController.removeObserver(mBottomSheetObserver);
    }

    @Override
    public BottomSheetType getSheetType() {
        return BOTTOM_SHEET_TYPE;
    }

    @Override
    public int getPriority() {
        return BottomSheetContent.ContentPriority.HIGH;
    }

    @Override
    public boolean swipeToDismissEnabled() {
        return true;
    }

    @Override
    public float getFullHeightRatio() {
        return HeightMode.WRAP_CONTENT;
    }

    @Override
    public float getHalfHeightRatio() {
        return HeightMode.DISABLED;
    }

    @Override
    public boolean hideOnScroll() {
        return true;
    }

    @Override
    public @StringRes int getSheetFullHeightAccessibilityStringId() {
        return mSheetFullHeightDescriptionId;
    }

    @Override
    public @StringRes int getSheetClosedAccessibilityStringId() {
        return mSheetClosedDescriptionId;
    }

    @Override
    public @StringRes int getSheetHalfHeightAccessibilityStringId() {
        assert false : "The sheet has no half-height state, see getHalfHeightRatio()";
        return Resources.ID_NULL;
    }

    @Override
    public boolean hasCustomLifecycle() {
        return false;
    }
}
