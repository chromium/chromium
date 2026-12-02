// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.side_ui;

import android.content.res.Resources;
import android.util.ArrayMap;
import android.view.View;
import android.view.ViewGroup.LayoutParams;

import androidx.annotation.Px;
import androidx.annotation.StringRes;

import com.google.errorprone.annotations.DoNotMock;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.AnchorSide;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.HeightType;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiId;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiSpecs.SideUiSize;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.UiUpdateRequest;
import org.chromium.ui.base.ViewUtils;

import java.util.Map;

/** Minimum implementation of {@link SideUiContainer} to allow setting/getting width for tests. */
@DoNotMock
@NullMarked
public final class TestSideUiContainer implements SideUiContainer {
    private static final int DEFAULT_MIN_WIDTH_DP = 1;
    private static final int DEFAULT_MAX_WIDTH_DP = 412;

    /** Height type for this container. */
    public @HeightType int mHeightType = HeightType.TOOLBAR;

    /** Map of {@link Tab} to whether this container has content to show for that tab. */
    public final Map<Tab, Boolean> mHasContentForTabMap = new ArrayMap<>();

    /** Number of times {@link #hasContentToShow} is called. */
    public int mNumHasContentToShowCalls;

    /** Number of times {@link #determineMinWidth} is called. */
    public int mNumDetermineMinWidthCalls;

    /** Number of times {@link #determineShowableSize} is called. */
    public int mNumDetermineShowableSizeCalls;

    /** Number of times {@link #onLayoutConstraintsUpdated} is called. */
    public int mNumOnLayoutConstraintsUpdatedCalls;

    /** The last {@code availableWidth} received by {@link #onLayoutConstraintsUpdated}. */
    public @Nullable @Px Integer mLastConstraintsAvailableWidth;

    /** The last {@code windowWidth} received by {@link #onLayoutConstraintsUpdated}. */
    public @Nullable @Px Integer mLastConstraintsWindowWidth;

    /** The last {@code isFullscreen} received by {@link #onLayoutConstraintsUpdated}. */
    public boolean mLastConstraintsIsFullscreen;

    /**
     * Whether browser top controls should remain locked when this container is showing.
     *
     * <p>This will be returned by {@link #shouldLockTopControls()}.
     */
    public boolean mShouldLockTopControls = true;

    /** The last {@code availableWidth} received by {@link #determineShowableSize}. */
    public @Nullable @Px Integer mLastAvailableWidth;

    /** The last {@code windowWidth} received by {@link #determineShowableSize}. */
    public @Nullable @Px Integer mLastWindowWidth;

    /** The last {@code isFullscreen} received by {@link #determineShowableSize}. */
    public boolean mLastIsFullscreen;

    /** The last {@code isFullscreen} received by {@link #determineMinWidth}. */
    public boolean mLastDetermineMinWidthIsFullscreen;

    /** Maximum width for this {@link SideUiContainer}. */
    public int mMaxWidthDp = DEFAULT_MAX_WIDTH_DP;

    /** Minimum width for this {@link SideUiContainer}. */
    public int mMinWidthDp = DEFAULT_MIN_WIDTH_DP;

    /** Whether this container is unshowable regardless of available width. */
    public boolean mIsUnshowable;

    /**
     * How much wider than its reserved width this container renders, i.e. how much of the web
     * contents it overlays. 0 for a container that doesn't overlay them.
     */
    public @Px int mOverlayWidth;

    /** Number of times {@link #onWillAutoClose} is called. */
    public int mNumOnWillAutoCloseReceived;

    /** The last {@code isShowable} received by {@link #onWillAutoClose}. */
    public @Nullable Boolean mLastIsShowableOnWillAutoClose;

    /** Number of times {@link #onWillAutoRestore} is called. */
    public int mNumOnWillAutoRestoreReceived;

    /**
     * Whether to call {@link SideUiCoordinator#updateUi} in {@link #onWillAutoClose}.
     *
     * <p>When this is true, it simulates a common mistake in a {@link SideUiContainer}. Please see
     * the documentation of {@link #onWillAutoClose} for details.
     */
    public boolean mRequestUiUpdateOnWillAutoClose;

    /** Number of times {@link #onUiUpdateStarting} is called. */
    public int mNumOnUiUpdateStartingReceived;

    /** The last {@code oldReservedWidth} received by {@link #onUiUpdateStarting}. */
    public @Nullable @Px Integer mLastOldReservedWidthOnUpdateStarting;

    /** The last {@code newReservedWidth} received by {@link #onUiUpdateStarting}. */
    public @Nullable @Px Integer mLastNewReservedWidthOnUpdateStarting;

    /** The last {@code oldHeightType} received by {@link #onUiUpdateStarting}. */
    public @HeightType int mLastOldHeightTypeOnUpdateStarting;

    /** The last {@code newHeightType} received by {@link #onUiUpdateStarting}. */
    public @HeightType int mLastNewHeightTypeOnUpdateStarting;

    /** Number of times {@link #onUiUpdateCompleted} is called. */
    public int mNumOnUiUpdateCompletedReceived;

    /** The last {@code oldReservedWidth} received by {@link #onUiUpdateCompleted}. */
    public @Nullable @Px Integer mLastOldReservedWidthOnUpdateCompleted;

    /** The last {@code newReservedWidth} received by {@link #onUiUpdateCompleted}. */
    public @Nullable @Px Integer mLastNewReservedWidthOnUpdateCompleted;

    /** The last {@code oldHeightType} received by {@link #onUiUpdateCompleted}. */
    public @HeightType int mLastOldHeightTypeOnUpdateCompleted;

    /** The last {@code newHeightType} received by {@link #onUiUpdateCompleted}. */
    public @HeightType int mLastNewHeightTypeOnUpdateCompleted;

    /** Whether this container reports that it supports manual resizing. */
    public boolean mSupportsManualResize;

    /** The content description resource id returned for the resize handle. */
    public @StringRes int mResizeHandleContentDescriptionRes = Resources.ID_NULL;

    /** The last width received by {@link #onResizeLive}. */
    public @Nullable @Px Integer mLastResizeLiveWidth;

    /** The last width received by {@link #onResizeCommitted}. */
    public @Nullable @Px Integer mLastResizeCommittedWidth;

    private final SideUiCoordinator mSideUiCoordinator;
    private final View mSideUiContainerView;
    private final @SideUiId int mSideUiId;
    private final @AnchorSide int mAnchorSide;

    public TestSideUiContainer(
            SideUiCoordinator sideUiCoordinator,
            View sideUiContainerView,
            @SideUiId int sideUiId,
            @AnchorSide int anchorSide) {
        mSideUiCoordinator = sideUiCoordinator;
        mSideUiContainerView = sideUiContainerView;
        mSideUiId = sideUiId;
        mAnchorSide = anchorSide;
    }

    @Override
    public View getView() {
        return mSideUiContainerView;
    }

    @Override
    public @SideUiId int getSideUiId() {
        return mSideUiId;
    }

    @Override
    public @Px @Nullable Integer determineMinWidth(boolean isFullscreen) {
        assert mMinWidthDp >= 0 && mMinWidthDp <= mMaxWidthDp;

        mNumDetermineMinWidthCalls++;
        mLastDetermineMinWidthIsFullscreen = isFullscreen;
        if (mIsUnshowable) return null;
        return ViewUtils.dpToPx(mSideUiContainerView.getContext(), mMinWidthDp);
    }

    @Override
    public SideUiSize determineShowableSize(
            @Px int availableWidth, @Px int windowWidth, boolean isFullscreen) {
        assert availableWidth >= 0 && availableWidth <= windowWidth;
        assert mMinWidthDp >= 0 && mMinWidthDp <= mMaxWidthDp;

        mNumDetermineShowableSizeCalls++;
        mLastAvailableWidth = availableWidth;
        mLastWindowWidth = windowWidth;
        mLastIsFullscreen = isFullscreen;

        @Px int minWidth = ViewUtils.dpToPx(mSideUiContainerView.getContext(), mMinWidthDp);
        @Px int maxWidth = ViewUtils.dpToPx(mSideUiContainerView.getContext(), mMaxWidthDp);

        if (mIsUnshowable || availableWidth < minWidth) {
            return new SideUiSize(0, HeightType.NOT_APPLICABLE);
        }

        @Px int reservedWidth = availableWidth < maxWidth ? availableWidth : maxWidth;
        @Px int renderedWidth = reservedWidth + mOverlayWidth;
        return renderedWidth == 0
                ? new SideUiSize(0, HeightType.NOT_APPLICABLE)
                : new SideUiSize(reservedWidth, renderedWidth, mHeightType);
    }

    @Override
    @AnchorSide
    public int getAnchorSide() {
        return mAnchorSide;
    }

    @Override
    public boolean hasContentToShow(Tab tab) {
        mNumHasContentToShowCalls++;
        return mHasContentForTabMap.getOrDefault(tab, true);
    }

    @Override
    public void setRenderedWidth(int renderedWidth) {
        LayoutParams layoutParams = mSideUiContainerView.getLayoutParams();
        layoutParams.width = renderedWidth;
        mSideUiContainerView.setLayoutParams(layoutParams);
    }

    @Override
    public boolean shouldLockTopControls() {
        return mShouldLockTopControls;
    }

    @Override
    public void onUiUpdateStarting(
            @Px int oldReservedWidth,
            @Px int newReservedWidth,
            @HeightType int oldHeightType,
            @HeightType int newHeightType) {
        mNumOnUiUpdateStartingReceived++;
        mLastOldReservedWidthOnUpdateStarting = oldReservedWidth;
        mLastNewReservedWidthOnUpdateStarting = newReservedWidth;
        mLastOldHeightTypeOnUpdateStarting = oldHeightType;
        mLastNewHeightTypeOnUpdateStarting = newHeightType;
    }

    @Override
    public void onLayoutConstraintsUpdated(
            @Px int availableWidth, @Px int windowWidth, boolean isFullscreen) {
        mNumOnLayoutConstraintsUpdatedCalls++;
        mLastConstraintsAvailableWidth = availableWidth;
        mLastConstraintsWindowWidth = windowWidth;
        mLastConstraintsIsFullscreen = isFullscreen;
    }

    @Override
    public void onUiUpdateCompleted(
            @Px int oldReservedWidth,
            @Px int newReservedWidth,
            @HeightType int oldHeightType,
            @HeightType int newHeightType) {
        mNumOnUiUpdateCompletedReceived++;
        mLastOldReservedWidthOnUpdateCompleted = oldReservedWidth;
        mLastNewReservedWidthOnUpdateCompleted = newReservedWidth;
        mLastOldHeightTypeOnUpdateCompleted = oldHeightType;
        mLastNewHeightTypeOnUpdateCompleted = newHeightType;
    }

    @Override
    public void onWillAutoClose(boolean isShowable) {
        mNumOnWillAutoCloseReceived++;
        mLastIsShowableOnWillAutoClose = isShowable;

        if (mRequestUiUpdateOnWillAutoClose) {
            mSideUiCoordinator.updateUi(
                    new UiUpdateRequest(mSideUiId, /* suppressAnimations= */ true));
        }
    }

    @Override
    public void onWillAutoRestore() {
        mNumOnWillAutoRestoreReceived++;
    }

    @Override
    public boolean supportsManualResize() {
        return mSupportsManualResize;
    }

    @Override
    public @StringRes int getResizeHandleContentDescriptionRes() {
        return mResizeHandleContentDescriptionRes;
    }

    @Override
    public void onResizeLive(@Px int proposedWidthPx) {
        mLastResizeLiveWidth = proposedWidthPx;
    }

    @Override
    public void onResizeCommitted(@Px int finalWidthPx) {
        mLastResizeCommittedWidth = finalWidthPx;
    }
}
