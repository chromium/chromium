// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.bottomsheet;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;
import android.graphics.drawable.Drawable;
import android.view.MotionEvent;
import android.view.View;
import android.view.View.MeasureSpec;
import android.view.ViewGroup.LayoutParams;
import android.view.ViewGroup.MarginLayoutParams;

import androidx.annotation.Px;
import androidx.annotation.VisibleForTesting;
import androidx.appcompat.content.res.AppCompatResources;
import androidx.core.view.accessibility.AccessibilityNodeInfoCompat;
import androidx.recyclerview.widget.LinearLayoutManager;
import androidx.recyclerview.widget.RecyclerView;
import androidx.recyclerview.widget.RecyclerView.Adapter;
import androidx.recyclerview.widget.RecyclerView.AdapterDataObserver;

import org.chromium.base.Callback;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.ui.accessibility.AccessibilityState;
import org.chromium.ui.base.LocalizationUtils;
import org.chromium.ui.base.UiAndroidFeatureList;
import org.chromium.ui.base.ViewUtils;

import java.util.Set;

/**
 * A generic base class for list-based bottom sheets.
 *
 * <p>This class manages the lifecycle, sizing, and scroll behavior of bottom sheets that primarily
 * display a list of items (using RecyclerView).
 *
 * <p>Sizing and Sizing Logic: The sheet supports two main height states: - HALF state (Desired
 * Height): Designed to show a limited set of items. It displays up to
 * MAX_FULLY_VISIBLE_LIST_ITEM_COUNT (typically 3) items fully. If there are more items, it displays
 * a partial item (peeking) to visually cue the user that more content is available by scrolling.
 * Footer items are excluded from this state. - FULL state (Maximum Height): Designed to show the
 * entire content, including any footer items. Sizing is calculated dynamically by measuring the
 * header, handlebar, and list items.
 *
 * <p>Scroll Behavior: - In the FULL state, the list is scrollable. - In the HALF state, scrolling
 * is initially disabled if the list is at the top. This allows drag gestures on the list to drag
 * the sheet up to the FULL state instead of scrolling the list. If the sheet is in the HALF state
 * but the list is already scrolled down (which can happen during transitions), it remains
 * scrollable until the user scrolls back to the top.
 *
 * <p>Footer Concepts: Subclasses can define footer items by returning their view types in
 * footerItemTypes(). Footer items are treated differently from regular list items: they are only
 * shown when the sheet is fully extended (FULL state) and are positioned at the bottom of the list.
 */
@NullMarked
public abstract class BottomSheetListViewBase implements BottomSheetContent {
    public static final int MAX_FULLY_VISIBLE_LIST_ITEM_COUNT = 3;
    static final @Px int INVALID_PX_DIMENSION = -1;

    private final BottomSheetController mBottomSheetController;
    private final View mContentView;
    private final BottomSheetRecyclerScrollListener mScrollListener;
    private final boolean mSuppressCollectionA11y;
    private @Nullable Callback<Integer> mDismissHandler;
    // Current scrollable surface on the screen that is updated whenever the user navigates between
    // the screens in the bottom sheets. For example, if the bottom sheet has multiple screens
    // (e.g. main and detail screens).
    private @Nullable RecyclerView mSheetItemListView;
    // Location array cached to prevent allocations on every motion event.
    private final int[] mCachedLocation = new int[2];

    private final BottomSheetObserver mBottomSheetObserver =
            new BottomSheetObserver() {
                @Override
                public void onSheetClosed(@BottomSheetController.StateChangeReason int reason) {
                    if (mBottomSheetController.getCurrentSheetContent()
                            != BottomSheetListViewBase.this) {
                        return;
                    }
                    assert mDismissHandler != null;
                    mDismissHandler.onResult(reason);
                    mBottomSheetController.removeObserver(mBottomSheetObserver);
                }

                @Override
                public void onSheetStateChanged(
                        @SheetState int newState, @StateChangeReason int reason) {
                    if (mBottomSheetController.getCurrentSheetContent()
                            != BottomSheetListViewBase.this) {
                        return;
                    }
                    boolean isLargeFormFactor =
                            mBottomSheetController.isLargeFormFactorUiEnabled(
                                    BottomSheetListViewBase.this);
                    if (newState == BottomSheetController.SheetState.FULL) {
                        // The list of items should be scrollable in full state.
                        assumeNonNull(mSheetItemListView).suppressLayout(false);
                        BottomSheetListViewBase.this.onSheetStateChanged(newState, reason);
                    } else {
                        BottomSheetListViewBase.this.onSheetStateChanged(newState, reason);
                        if (newState == BottomSheetController.SheetState.HALF
                                && mScrollListener.isScrolledToTop()) {
                            // The list of items should not be scrollable when the sheet transitions
                            // into half state if it's scrolled to the top. If the list is currently
                            // scrolled away from the top, it should stay scrolled in half state
                            // until the user scrolls to the top.
                            // On desktop/large form factor devices, keep the list scrollable via
                            // mouse
                            // wheel in half state.
                            if (!isLargeFormFactor) {
                                assumeNonNull(mSheetItemListView).suppressLayout(true);
                            }
                        }
                    }
                    if (newState != BottomSheetController.SheetState.HIDDEN) {
                        return;
                    }
                    assumeNonNull(mSheetItemListView).suppressLayout(false);
                    // This is a fail-safe for cases where onSheetClosed isn't triggered.
                    if (mDismissHandler != null) {
                        mDismissHandler.onResult(BottomSheetController.StateChangeReason.NONE);
                    }
                    mBottomSheetController.removeObserver(mBottomSheetObserver);
                }

                @Override
                public void onContainerSizeChanged(@Px int width, @Px int height) {
                    if (mBottomSheetController.getCurrentSheetContent()
                            != BottomSheetListViewBase.this) {
                        return;
                    }
                    invalidateMeasurementCache();
                    if (mSheetItemListView != null) {
                        remeasure();
                    }
                    BottomSheetListViewBase.this.onContainerSizeChanged(width, height);
                }
            };

    /**
     * Used to access a custom handlebar view inside the content layout to measure it. Subclasses
     * that use the bottom sheet framework's built-in handlebar (via {@link #showHandlebar()})
     * should not override this method.
     *
     * @return the {@link View} representing the custom drag handlebar, or {@code null} if there is
     *     no custom handlebar (e.g. when using the built-in handlebar).
     */
    protected @Nullable View getHandlebar() {
        return null;
    }

    /**
     * Used to access the header view to measure it.
     *
     * @return the {@link View} representing the bottom sheet header view.
     */
    protected abstract @Nullable View getHeaderView();

    /**
     * Returns the margin between the last item in the scrollable list and the footer.
     *
     * @return the margin size in pixels.
     */
    protected abstract @Px int getConclusiveMarginHeightPx();

    /**
     * Used as a helper to measure the size of the sheet content.
     *
     * @return the side margin of the content view.
     */
    protected abstract @Px int getSideMarginPx();

    /**
     * Used as a helper for the list item height calculation.
     *
     * @return the item types of the list items on the {@link BottomSheet}.
     */
    protected abstract Set<Integer> listedItemTypes();

    /**
     * Used as a helper for the list item height calculation.
     *
     * @return the item types of the footer on the {@link BottomSheet}.
     */
    protected abstract Set<Integer> footerItemTypes();

    /**
     * Constructor for BottomSheetListViewBase. Controls the bottom sheet and its content view.
     *
     * <p>If suppressCollectionA11y is true, the screen reader will not automatically announce the
     * index of the item in the list. This is useful when the list contains non-item elements like
     * headers or footers that would distort the count. In this case, you must manually set the
     * content description on the item views during binding to ensure accessibility.
     *
     * @param bottomSheetController The BottomSheetController used to show/hide the sheet.
     * @param contentView The content of the bottom sheet.
     * @param suppressCollectionA11y Disables/enables setting the collection related a11y node info.
     */
    public BottomSheetListViewBase(
            BottomSheetController bottomSheetController,
            View contentView,
            Boolean suppressCollectionA11y) {
        mBottomSheetController = bottomSheetController;
        mContentView = contentView;
        mContentView.setLayoutDirection(
                LocalizationUtils.isLayoutRtl()
                        ? View.LAYOUT_DIRECTION_RTL
                        : View.LAYOUT_DIRECTION_LTR);
        mContentView.setOnGenericMotionListener((v, e) -> true); // Filter background interaction.

        mScrollListener = new BottomSheetRecyclerScrollListener(mBottomSheetController, this);
        mSuppressCollectionA11y = suppressCollectionA11y;
    }

    protected BottomSheetController getBottomSheetController() {
        return mBottomSheetController;
    }

    private @Px int mCachedDesiredSheetHeightPx = INVALID_PX_DIMENSION;
    private @Px int mCachedMaximumSheetHeightPx = INVALID_PX_DIMENSION;
    // Tracks the sheet width used during the last remeasure. We compare against this rather than
    // the measured width of mContentView or mSheetItemListView because child views (such as
    // RecyclerView) resolve MeasureSpec.AT_MOST to their content width and can measure narrower
    // than the full available sheet width.
    private @Px int mLastRemeasureSheetWidthPx = INVALID_PX_DIMENSION;
    private @Nullable Adapter mCurrentAdapter;

    private final AdapterDataObserver mAdapterDataObserver =
            new AdapterDataObserver() {
                @Override
                public void onChanged() {
                    invalidateMeasurementCache();
                }

                @Override
                public void onItemRangeChanged(int positionStart, int itemCount) {
                    invalidateMeasurementCache();
                }

                @Override
                public void onItemRangeInserted(int positionStart, int itemCount) {
                    invalidateMeasurementCache();
                }

                @Override
                public void onItemRangeRemoved(int positionStart, int itemCount) {
                    invalidateMeasurementCache();
                }

                @Override
                public void onItemRangeMoved(int fromPosition, int toPosition, int itemCount) {
                    invalidateMeasurementCache();
                }
            };

    @Override
    public View getContentView() {
        return mContentView;
    }

    public void setSheetItemListAdapter(Adapter adapter) {
        assertNonNull(adapter);
        if (mCurrentAdapter != null) {
            try {
                mCurrentAdapter.unregisterAdapterDataObserver(mAdapterDataObserver);
            } catch (IllegalStateException ignored) {
            }
        }
        mCurrentAdapter = adapter;
        try {
            mCurrentAdapter.registerAdapterDataObserver(mAdapterDataObserver);
        } catch (IllegalStateException ignored) {
        }
        assumeNonNull(mSheetItemListView).setAdapter(adapter);
        invalidateMeasurementCache();
    }

    public void setSheetItemListView(RecyclerView sheetItemListView) {
        if (mSheetItemListView != null && mSheetItemListView != sheetItemListView) {
            mSheetItemListView.removeOnScrollListener(mScrollListener);
            if (mCurrentAdapter != null) {
                try {
                    mCurrentAdapter.unregisterAdapterDataObserver(mAdapterDataObserver);
                } catch (IllegalStateException ignored) {
                }
                mCurrentAdapter = null;
            }
        }
        mSheetItemListView = assertNonNull(sheetItemListView);
        mScrollListener.reset();
        invalidateMeasurementCache();

        mSheetItemListView.setLayoutManager(
                new LinearLayoutManager(
                        mSheetItemListView.getContext(), LinearLayoutManager.VERTICAL, false) {
                    @Override
                    public boolean isAutoMeasureEnabled() {
                        return true;
                    }

                    @Override
                    public void onInitializeAccessibilityNodeInfo(
                            RecyclerView.Recycler recycler,
                            RecyclerView.State state,
                            AccessibilityNodeInfoCompat info) {
                        if (!mSuppressCollectionA11y) {
                            super.onInitializeAccessibilityNodeInfo(recycler, state, info);
                        }
                    }
                });
        mSheetItemListView.addOnScrollListener(mScrollListener);
        Adapter adapter = mSheetItemListView.getAdapter();
        if (adapter != null) {
            setSheetItemListAdapter(adapter);
        }
    }

    /**
     * If set to true, requests to show the bottom sheet. Otherwise, requests to hide the sheet.
     *
     * @param isVisible A boolean describing whether to show or hide the sheet.
     * @return True if the request was successful, false otherwise
     */
    public boolean setVisible(boolean isVisible) {
        if (isVisible) {
            remeasure();
            mBottomSheetController.addObserver(mBottomSheetObserver);
            if (!mBottomSheetController.requestShowContent(this, true)) {
                return false;
            }
        } else {
            mBottomSheetController.hideContent(this, true);
        }
        return true;
    }

    /**
     * Sets a new listener that reacts to events like item selection or dismissal.
     *
     * @param dismissHandler A {@link Callback<Integer>}.
     */
    public void setDismissHandler(Callback<Integer> dismissHandler) {
        mDismissHandler = dismissHandler;
    }

    protected void invalidateMeasurementCache() {
        mCachedDesiredSheetHeightPx = INVALID_PX_DIMENSION;
        mCachedMaximumSheetHeightPx = INVALID_PX_DIMENSION;
        // Invalidate the sheet width tracker so subsequent ratio queries will remeasure the views.
        mLastRemeasureSheetWidthPx = INVALID_PX_DIMENSION;
    }

    /**
     * Returns whether the content view and list view need to be remeasured.
     *
     * <p>Remeasuring is required when views have not yet been measured, or when the sheet width has
     * changed since the last measurement. The sheet width depends on the sheet's current content
     * (e.g. the large-form-factor width only applies once this content is showing), so the width
     * used by the remeasure() in setVisible() is often not the final one. The width is compared
     * against {@link #mLastRemeasureSheetWidthPx} rather than the views' measured widths because
     * the {@link RecyclerView} is measured with {@code MeasureSpec.AT_MOST} and can resolve to a
     * narrower width than the sheet when its content is smaller.
     */
    private boolean needsRemeasure() {
        return !hasValidMeasurements() || mLastRemeasureSheetWidthPx != getSheetWidthPx();
    }

    /**
     * Returns whether the content view and the item list hold usable measurements. An empty list
     * measures to 0 height but adds nothing to the sheet height, so it counts as valid.
     */
    private boolean hasValidMeasurements() {
        if (mContentView.getMeasuredHeight() <= 0 || mSheetItemListView == null) return false;
        RecyclerView.Adapter<?> adapter = mSheetItemListView.getAdapter();
        return adapter == null
                || adapter.getItemCount() == 0
                || mSheetItemListView.getMeasuredHeight() > 0;
    }

    /**
     * Returns the height of the full state. Must show the footer items permanently. For up to four
     * list items, the sheet usually cannot fill the screen.
     *
     * @return the full state height in pixels. Never 0. Can theoretically exceed the screen height.
     */
    protected @Px int getMaximumSheetHeightPx() {
        if (assumeNonNull(mSheetItemListView).getAdapter() == null) {
            // TODO(crbug.com/40843561): Assert this condition in setVisible. Should never happen.
            return BottomSheetContent.HeightMode.DEFAULT;
        }
        if (!mScrollListener.isScrolledToTop()
                && mCachedMaximumSheetHeightPx != INVALID_PX_DIMENSION) {
            return mCachedMaximumSheetHeightPx;
        }
        if (needsRemeasure()) {
            if (!remeasure()) {
                return getAvailableSheetHeight();
            }
        }
        @Px int requiredMaxHeight = calculateSheetHeightPx(/* showOnlyInitialItems= */ false);
        if (UiAndroidFeatureList.sBottomSheetRemeasureFix.isEnabled()
                || requiredMaxHeight <= getAvailableSheetHeight()) {
            mCachedMaximumSheetHeightPx = requiredMaxHeight;
            return requiredMaxHeight;
        }
        remeasure();
        ViewUtils.requestLayout(mContentView, "BottomSheetListViewBase.getMaximumSheetHeightPx");
        mCachedMaximumSheetHeightPx = calculateSheetHeightPx(/* showOnlyInitialItems= */ false);
        return mCachedMaximumSheetHeightPx;
    }

    /**
     * Returns the height of the half state. Does not show the footer items. For 1 list item (plus
     * action button), 2 or 3 list items, it shows all items fully. For 4+ list items, it shows the
     * first 3.5 list items to encourage scrolling.
     *
     * @return the half state height in pixels. Never 0. Can theoretically exceed the screen height.
     */
    protected @Px int getDesiredSheetHeightPx() {
        if (assumeNonNull(mSheetItemListView).getAdapter() == null) {
            // TODO(crbug.com/40843561): Assert this condition in setVisible. Should never happen.
            return BottomSheetContent.HeightMode.DEFAULT;
        }
        if (!mScrollListener.isScrolledToTop()
                && mCachedDesiredSheetHeightPx != INVALID_PX_DIMENSION) {
            return mCachedDesiredSheetHeightPx;
        }
        if (needsRemeasure()) {
            if (!remeasure()) {
                return getAvailableSheetHeight();
            }
        }
        int height = calculateSheetHeightPx(/* showOnlyInitialItems= */ true);
        mCachedDesiredSheetHeightPx = height;
        return height;
    }

    private @Px int calculateSheetHeightPx(boolean showOnlyInitialItems) {
        assert mContentView.getMeasuredHeight() > 0 : "ContentView hasn't been measured.";
        return getHeaderAndHandlebarHeightPx()
                + mContentView.getPaddingTop()
                + getMarginsPx(
                        assumeNonNull(mSheetItemListView),
                        /* excludeBottomMargin= */ showOnlyInitialItems)
                + getSheetItemListHeightWithMarginsPx(showOnlyInitialItems);
    }

    /**
     * Returns the combined height in pixels of the drag handlebar and header view, using the
     * framework's built-in handlebar dimensions when {@link #showHandlebar()} is {@code true} or
     * the custom {@link #getHandlebar()} view with margins otherwise.
     *
     * @return the combined handlebar and header height in pixels.
     */
    protected @Px int getHeaderAndHandlebarHeightPx() {
        return getHandlebarHeightPx() + getHeightWithMarginsPx(getHeaderView());
    }

    // TODO(crbug.com/582307863): Query the built-in handlebar height from BottomSheetController
    // once exposed instead of mirroring bottom_sheet.xml / bottom_sheet_desktop.xml.
    private @Px int getHandlebarHeightPx() {
        if (!showHandlebar()) {
            return getHeightWithMarginsPx(getHandlebar());
        }
        assert getHandlebar() == null;
        Context context = mContentView.getContext();
        Drawable drawable = AppCompatResources.getDrawable(context, R.drawable.drag_handlebar);
        @Px int drawableHeight = drawable != null ? drawable.getIntrinsicHeight() : 0;
        if (mBottomSheetController.isLargeFormFactorUiEnabled(this)) {
            @Px
            int largeFormFactorPaddingPx =
                    context.getResources()
                            .getDimensionPixelSize(
                                    R.dimen.bottom_sheet_handlebar_padding_vertical_desktop);
            return 2 * largeFormFactorPaddingPx + drawableHeight;
        }
        @Px
        int standardPaddingTopPx =
                context.getResources()
                        .getDimensionPixelSize(R.dimen.bottom_sheet_handlebar_padding_top);
        return standardPaddingTopPx + drawableHeight;
    }

    private @Px int getSheetItemListHeightWithMarginsPx(boolean showOnlyInitialItems) {
        // When the adapter is empty or null, the list items contribute 0 to the sheet height.
        // In that case, mSheetItemListView measures to 0 height, so we return early before
        // checking the measured height assertion.
        RecyclerView.Adapter<?> adapter = assumeNonNull(mSheetItemListView).getAdapter();
        if (adapter == null || adapter.getItemCount() == 0) {
            return 0;
        }
        assert mSheetItemListView.getMeasuredHeight() > 0 : "Sheet item list hasn't been measured.";
        @Px int totalHeight = 0;
        int visibleItems = 0;
        for (int posInSheet = 0; posInSheet < mSheetItemListView.getChildCount(); posInSheet++) {
            View child = mSheetItemListView.getChildAt(posInSheet);
            if (isListedItem(child)) {
                // Counting how many clickable list items are displayed.
                visibleItems++;
            } else if (showOnlyInitialItems && isFooterItem(child)) {
                // If we want to show only the initial items, the footer should remain hidden.
                return totalHeight + getConclusiveMarginHeightPx();
            }
            if (showOnlyInitialItems && visibleItems > MAX_FULLY_VISIBLE_LIST_ITEM_COUNT) {
                // If the current item is the last to be shown, skip remaining elements and margins.
                totalHeight += getHeightWithMarginsPx(child, true);
                return totalHeight;
            }
            totalHeight += getHeightWithMarginsPx(child, false);
        }
        return totalHeight;
    }

    /**
     * Computes the measured height of the view plus its top and bottom margins. Note: Views that
     * are View.GONE or hidden in specific sheet states (e.g. during layout in half state when
     * estimating full state height) have a measured height of 0.
     *
     * @param view The view to measure.
     * @return The height in pixels, or 0 if the view is null.
     */
    protected static @Px int getHeightWithMarginsPx(@Nullable View view) {
        if (view == null) {
            return 0;
        }
        return getHeightWithMarginsPx(view, /* shouldPeek= */ false);
    }

    protected static @Px int getHeightWithMarginsPx(@Nullable View view, boolean shouldPeek) {
        if (view == null) {
            return 0;
        }
        return getMarginsPx(view, /* excludeBottomMargin= */ shouldPeek)
                + (shouldPeek ? view.getMeasuredHeight() / 2 : view.getMeasuredHeight());
    }

    private static @Px int getMarginsPx(View view, boolean excludeBottomMargin) {
        LayoutParams params = view.getLayoutParams();
        if (params instanceof MarginLayoutParams marginParams) {
            return marginParams.topMargin + (excludeBottomMargin ? 0 : marginParams.bottomMargin);
        }
        return 0;
    }

    /** Measures the content of the bottom sheet. Returns whether dimensions are valid. */
    protected boolean remeasure() {
        // The content view fills the sheet edge to edge, while the item list sits inside it with a
        // side margin on each end. Measuring each view at the width it is laid out at keeps the
        // measured heights of wrapping content in sync with what is drawn.
        @Px int sheetWidthPx = getSheetWidthPx();
        mContentView.measure(
                View.MeasureSpec.makeMeasureSpec(sheetWidthPx, MeasureSpec.AT_MOST),
                MeasureSpec.UNSPECIFIED);
        if (mSheetItemListView != null) {
            mSheetItemListView.measure(
                    View.MeasureSpec.makeMeasureSpec(
                            getInsetSheetWidthPx(sheetWidthPx), MeasureSpec.AT_MOST),
                    MeasureSpec.UNSPECIFIED);
        }
        boolean valid = hasValidMeasurements();
        mLastRemeasureSheetWidthPx = valid ? sheetWidthPx : INVALID_PX_DIMENSION;
        return valid;
    }

    protected void removeObserver(BottomSheetObserver observer) {
        mBottomSheetController.removeObserver(observer);
    }

    protected void onSheetStateChanged(@SheetState int newState, @StateChangeReason int reason) {}

    /**
     * Called when the bottom sheet container size has changed (e.g. screen rotation or resizing).
     *
     * @param width The new container width in pixels.
     * @param height The new container height in pixels.
     */
    protected void onContainerSizeChanged(@Px int width, @Px int height) {}

    @Px
    int getCachedDesiredSheetHeightPxForTesting() {
        return mCachedDesiredSheetHeightPx;
    }

    @Px
    int getCachedMaximumSheetHeightPxForTesting() {
        return mCachedMaximumSheetHeightPx;
    }

    void setCachedHeightsForTesting(@Px int desiredHeight, @Px int maxHeight) {
        mCachedDesiredSheetHeightPx = desiredHeight;
        mCachedMaximumSheetHeightPx = maxHeight;
    }

    protected boolean isFullyExtended() {
        return mBottomSheetController.getCurrentOffset()
                == Math.min(getMaximumSheetHeightPx(), getAvailableSheetHeight());
    }

    /**
     * Returns the width of the bottom sheet itself. The sheet is not always as wide as the window:
     * it is capped to a fixed width on large windows and centred in the container. Before the sheet
     * is created the controller reports no width, so the window width is used instead.
     *
     * @return the sheet width in pixels.
     */
    private @Px int getSheetWidthPx() {
        @Px int maxSheetWidth = mBottomSheetController.getMaxSheetWidth();
        if (maxSheetWidth > 0) {
            return maxSheetWidth;
        }
        return mContentView.getContext().getResources().getDisplayMetrics().widthPixels;
    }

    /**
     * Returns the width available to the sheet's item list, which is inset from the edges of the
     * sheet by a side margin on each end.
     *
     * @param sheetWidthPx The width of the sheet itself.
     * @return the inset width in pixels, never negative.
     */
    private @Px int getInsetSheetWidthPx(@Px int sheetWidthPx) {
        return Math.max(0, sheetWidthPx - 2 * getSideMarginPx());
    }

    private boolean isListedItem(View childInSheetView) {
        int posInAdapter =
                assumeNonNull(mSheetItemListView).getChildAdapterPosition(childInSheetView);
        assumeNonNull(mSheetItemListView.getAdapter());
        return listedItemTypes()
                .contains(mSheetItemListView.getAdapter().getItemViewType(posInAdapter));
    }

    private boolean isFooterItem(View childInSheetView) {
        int posInAdapter =
                assumeNonNull(mSheetItemListView).getChildAdapterPosition(childInSheetView);
        assumeNonNull(mSheetItemListView.getAdapter());
        return footerItemTypes()
                .contains(mSheetItemListView.getAdapter().getItemViewType(posInAdapter));
    }

    @Override
    public @Nullable View getToolbarView() {
        return null;
    }

    @Override
    public boolean canDragSheet(@Nullable MotionEvent event) {
        if (event == null) {
            return false;
        }
        if (mSheetItemListView == null
                || !mSheetItemListView.isShown()
                || !mContentView.isShown()
                || mContentView.getWidth() <= 0) {
            return false;
        }
        mContentView.getLocationOnScreen(mCachedLocation);
        int contentLeft = mCachedLocation[0];
        int contentTop = mCachedLocation[1];
        int contentRight = contentLeft + mContentView.getWidth();

        float rawX = event.getRawX();
        float rawY = event.getRawY();
        if (rawX < contentLeft || rawX > contentRight || rawY < contentTop) {
            return false;
        }

        mSheetItemListView.getLocationOnScreen(mCachedLocation);
        int listTop = mCachedLocation[1];

        return rawY < listTop;
    }

    @Override
    public abstract BottomSheetType getSheetType();

    @Override
    public int getPriority() {
        return BottomSheetContent.ContentPriority.HIGH;
    }

    @Override
    public boolean hasCustomScrimLifecycle() {
        return false;
    }

    public BottomSheetRecyclerScrollListener getScrollListenerForTesting() {
        return mScrollListener;
    }

    BottomSheetObserver getBottomSheetObserverForTesting() {
        return mBottomSheetObserver;
    }

    @Override
    public boolean swipeToDismissEnabled() {
        return false;
    }

    @Override
    public boolean skipHalfStateOnScrollingDown() {
        // Skip the half state if a service requesting touch exploration is enabled.
        return AccessibilityState.isTouchExplorationEnabled();
    }

    @Override
    public float getFullHeightRatio() {
        // WRAP_CONTENT would be the right fit but this disables the HALF state.
        float maxAvailable = getAvailableSheetHeight();
        if (maxAvailable <= 0) return HeightMode.DEFAULT;
        return Math.min(getMaximumSheetHeightPx(), maxAvailable) / maxAvailable;
    }

    @Override
    public float getHalfHeightRatio() {
        // Disable the half state when touch exploration is enabled.
        if (skipHalfStateOnScrollingDown()) return HeightMode.DISABLED;
        float maxAvailable = getAvailableSheetHeight();
        if (maxAvailable <= 0) return HeightMode.DISABLED;
        return Math.min(getDesiredSheetHeightPx(), maxAvailable) / maxAvailable;
    }

    private @Px int getAvailableSheetHeight() {
        int maxHeight = mBottomSheetController.getMaxSheetHeight();
        return maxHeight > 0 ? maxHeight : mBottomSheetController.getContainerHeight();
    }

    @Override
    public void destroy() {
        mBottomSheetController.removeObserver(mBottomSheetObserver);
        if (mCurrentAdapter != null) {
            try {
                mCurrentAdapter.unregisterAdapterDataObserver(mAdapterDataObserver);
            } catch (IllegalStateException ignored) {
            }
            mCurrentAdapter = null;
        }
    }

    public void updateScreenHeight() {
        remeasure();
        // Use post() to ensure the RecyclerView has finished laying out the new items before the
        // sheet resizes.
        assumeNonNull(mSheetItemListView);
        mSheetItemListView.post(() -> mBottomSheetController.expandSheet());
    }

    /**
     * Applies RTL layout changes to the content view for testing purposes.
     *
     * <p>In production code, layout direction is set naturally by the system or parent view. In
     * render tests, this method can be called to explicitly set the layout direction based on
     * {@link LocalizationUtils#isLayoutRtl()}.
     */
    public void applyRtlLayoutForTesting() {
        int layoutDirection =
                LocalizationUtils.isLayoutRtl()
                        ? View.LAYOUT_DIRECTION_RTL
                        : View.LAYOUT_DIRECTION_LTR;
        mContentView.setLayoutDirection(layoutDirection);
    }

    @VisibleForTesting(otherwise = VisibleForTesting.PROTECTED)
    public RecyclerView getSheetItemListView() {
        return assertNonNull(mSheetItemListView);
    }
}
