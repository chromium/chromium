// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.bottomsheet;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;
import android.content.res.Resources;
import android.graphics.Color;
import android.graphics.Rect;
import android.view.MotionEvent;
import android.view.View.OnClickListener;
import android.view.ViewGroup;

import androidx.annotation.ColorInt;
import androidx.annotation.Px;
import androidx.annotation.StringRes;
import androidx.core.graphics.Insets;
import androidx.core.view.WindowInsetsAnimationCompat;
import androidx.core.view.WindowInsetsCompat;

import org.chromium.base.CallbackUtils;
import org.chromium.base.Log;
import org.chromium.base.MathUtils;
import org.chromium.base.ObserverList;
import org.chromium.base.ResettersForTesting;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent.GlowSpec;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent.HeightMode;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetView.SheetLayoutMode;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetView.TouchHandler;
import org.chromium.ui.accessibility.AccessibilityState;
import org.chromium.ui.base.LocalizationUtils;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.util.ColorUtils;
import org.chromium.ui.util.TokenHolder;

import java.util.List;
import java.util.function.Supplier;

/** Coordinates the bottom sheet UI lifecycle, state transitions, and event notifications. */
@NullMarked
class BottomSheetMediator implements TouchHandler {
    private static final String TAG = "BottomSheet";

    /** Duration for transition to {@link SheetState#FULL}. */
    static final int ANIMATION_DURATION_EXPAND_MS = 350;

    /** Duration for transition from {@link SheetState#FULL}. */
    static final int ANIMATION_DURATION_SHRINK_MS = 250;

    /**
     * The fraction of the way to the next state the sheet must be swiped to animate there when
     * released. This is the value used when there are 3 active states. A smaller value here means a
     * smaller swipe is needed to move the sheet around.
     */
    static final float THRESHOLD_TO_NEXT_STATE_3 = 0.4f;

    /** This is similar to {@link #THRESHOLD_TO_NEXT_STATE_3} but for 2 states instead of 3. */
    static final float THRESHOLD_TO_NEXT_STATE_2 = 0.3f;

    /** The height ratio for the sheet in the SheetState.HALF state. */
    static final float HALF_HEIGHT_RATIO = 0.75f;

    private static final GlowSpec DEFAULT_GLOW_SPEC = new GlowSpec(0, GlowSpec.ShadowSize.DEFAULT);
    private static @Nullable Boolean sIsSmallScreenForTesting;

    /** Applies layout and clipping updates to the bottom sheet's host container and ancestors. */
    interface SheetContainerDelegate {
        /**
         * Sets the top and bottom margins on the sheet container.
         *
         * @param topMargin The top margin in pixels.
         * @param bottomMargin The bottom margin in pixels.
         */
        void setContainerMargins(@Px int topMargin, @Px int bottomMargin);

        /**
         * Sets whether the sheet container clips its children to padding. Implementations also
         * ensure {@code clipChildren} remains {@code false} so shadows and popup glow are not
         * clipped.
         *
         * @param clipToPadding Whether children should be clipped to container padding.
         */
        void setContainerClipToPadding(boolean clipToPadding);

        /**
         * Controls whether container ancestors up to {@code android.R.id.content} are unclipped.
         * Implementations must be idempotent for repeated calls with the same value.
         *
         * @param unclipped Whether container ancestors should be unclipped.
         */
        void setAncestorsUnclipped(boolean unclipped);

        /**
         * Sets the vertical translation on the sheet container during IME transitions.
         *
         * @param translationY The vertical translation in pixels.
         */
        void setContainerTranslationY(float translationY);
    }

    /** Tracks a staged or active IME animation driving sheet container translation. */
    private static final class ImeTransition {
        final @Px int mPreparedContainerHeight;
        final float mStartSheetTranslationY;
        @Nullable WindowInsetsAnimationCompat mAnimation;
        @Px int mStartInset;
        @Px int mRestingBottom;
        int mLastProgressInset;

        ImeTransition(
                @Px int preparedContainerHeight,
                float startSheetTranslationY,
                int seedProgressInset) {
            mPreparedContainerHeight = preparedContainerHeight;
            mStartSheetTranslationY = startSheetTranslationY;
            mLastProgressInset = seedProgressInset;
        }
    }

    private final PropertyModel mModel;
    private final ObserverList<BottomSheetObserver> mObservers = new ObserverList<>();
    private final TokenHolder mKeyboardTokenHolder = new TokenHolder(CallbackUtils.emptyRunnable());
    private final float mMinHalfFullDistance;
    private final @Px int mDesktopBottomMargin;
    private final @Px int mLargeFormFactorWidth;
    private final @Px int mLargeFormFactorEdgeGap;
    private final @Px int mNarrowWidthThreshold;
    private final @Px int mNarrowWidth;

    /** The visible rect for the screen taking the keyboard into account. */
    private final Rect mVisibleViewportRect = new Rect();

    private final Resources mResources;

    private @Nullable BottomSheetContent mSheetContent;
    private @SheetState int mCurrentState = SheetState.HIDDEN;
    private @SheetState int mTargetState = SheetState.NONE;
    private @SheetState int mScrollingStartState = SheetState.NONE;
    private @SheetState int mStateBeforeKeyboardShown = SheetState.NONE;
    private @Px int mContainerWidth;
    private @Px int mContainerHeight;
    private boolean mAlwaysFullWidth;
    private int mKeyboardToken = TokenHolder.INVALID_TOKEN;
    private boolean mIsSheetOpen;
    private @Nullable BottomSheetSwipeDetector mSwipeDetector;
    private boolean mIsTouchEnabled = true;
    private @Nullable Supplier<Boolean> mIsHidingSupplier;
    private boolean mIsLargeFormFactor;

    private @Px int mAppHeaderHeight;
    private @Px int mTopInset;
    private @Px int mTopMargin;
    private @Px int mRequestedBottomMargin;
    private @Px int mBottomMargin;
    private @Nullable SheetContainerDelegate mSheetContainerDelegate;
    private @Nullable ImeTransition mImeTransition;
    private Supplier<Integer> mEdgeToEdgeBottomInsetSupplier = () -> 0;
    private Supplier<Integer> mKeyboardInsetSupplier = () -> 0;

    /**
     * Creates a new BottomSheetMediator.
     *
     * @param model The PropertyModel for the bottom sheet.
     * @param resources Android resources for loading layout dimensions.
     */
    BottomSheetMediator(PropertyModel model, Resources resources) {
        mModel = model;
        mResources = resources;
        mMinHalfFullDistance =
                resources.getDimensionPixelSize(R.dimen.bottom_sheet_min_full_half_distance);
        mDesktopBottomMargin =
                resources.getDimensionPixelSize(R.dimen.bottom_sheet_desktop_bottom_margin);
        mLargeFormFactorWidth =
                resources.getDimensionPixelSize(R.dimen.bottom_sheet_large_form_factor_width);
        mLargeFormFactorEdgeGap =
                resources.getDimensionPixelSize(R.dimen.bottom_sheet_large_form_factor_edge_gap);
        mNarrowWidthThreshold =
                resources.getDimensionPixelSize(R.dimen.bottom_sheet_narrow_width_threshold);
        mNarrowWidth = resources.getDimensionPixelSize(R.dimen.bottom_sheet_narrow_width);
        mModel.set(BottomSheetProperties.TOUCH_HANDLER, this);
        updateTopCornersRounded();
    }

    /**
     * Adds an observer to receive bottom sheet events.
     *
     * @param observer The observer to add.
     */
    void addObserver(BottomSheetObserver observer) {
        mObservers.addObserver(observer);
    }

    /**
     * Removes an observer from receiving bottom sheet events.
     *
     * @param observer The observer to remove.
     */
    void removeObserver(BottomSheetObserver observer) {
        mObservers.removeObserver(observer);
    }

    /**
     * Checks if an observer is registered.
     *
     * @param observer The observer to check.
     * @return True if the observer is registered, false otherwise.
     */
    boolean hasObserver(BottomSheetObserver observer) {
        return mObservers.hasObserver(observer);
    }

    /** Clears all registered observers when destroying the mediator. */
    void destroy() {
        if (mSheetContainerDelegate != null) {
            if (mModel.get(BottomSheetProperties.SHEET_LAYOUT_MODE)
                    == SheetLayoutMode.DESKTOP_POPUP) {
                mSheetContainerDelegate.setContainerClipToPadding(true);
            }
            if (isImeTransitionActive()) {
                mSheetContainerDelegate.setContainerTranslationY(0f);
            }
            mSheetContainerDelegate.setAncestorsUnclipped(false);
            mSheetContainerDelegate = null;
        }
        mImeTransition = null;
        mObservers.clear();
        mIsTouchEnabled = false;
        mEdgeToEdgeBottomInsetSupplier = () -> 0;
        mKeyboardInsetSupplier = () -> 0;
    }

    /**
     * Initializes the swipe detector for handling gesture navigation on the bottom sheet.
     *
     * @param context The Android context.
     * @param delegate The delegate bottom sheet that receives swipe gestures.
     */
    void initSwipeDetector(
            Context context, BottomSheetSwipeDetector.SwipeableBottomSheet delegate) {
        mSwipeDetector = new BottomSheetSwipeDetector(context, delegate);
    }

    void setSwipeDetectorForTesting(BottomSheetSwipeDetector swipeDetector) {
        mSwipeDetector = swipeDetector;
    }

    /**
     * Sets a supplier to determine if the bottom sheet is currently hiding.
     *
     * @param isHidingSupplier The supplier returning whether the sheet is hiding.
     */
    void setIsHidingSupplier(Supplier<Boolean> isHidingSupplier) {
        mIsHidingSupplier = isHidingSupplier;
    }

    /**
     * Sets whether touch events are enabled on the bottom sheet.
     *
     * @param enabled Whether touch events are enabled.
     */
    void setTouchEnabled(boolean enabled) {
        mIsTouchEnabled = enabled;
    }

    /**
     * @return Whether the user is currently scrolling the bottom sheet.
     */
    boolean isScrolling() {
        return mSwipeDetector != null && mSwipeDetector.isScrolling();
    }

    /**
     * Sets whether long press should move the bottom sheet.
     *
     * @param shouldLongPressMoveSheet Whether long press moves the sheet.
     */
    void setShouldLongPressMoveSheet(boolean shouldLongPressMoveSheet) {
        if (mSwipeDetector != null) {
            mSwipeDetector.setShouldLongPressMoveSheet(shouldLongPressMoveSheet);
        }
    }

    @Override
    public boolean onInterceptTouchEvent(MotionEvent e) {
        if (!isTouchEventInUsableArea(e.getY()) && e.getActionMasked() == MotionEvent.ACTION_DOWN) {
            return false;
        }

        // If touch is disabled, act like a black hole and consume touch events without doing
        // anything with them.
        if (!mIsTouchEnabled) return true;

        if (mIsHidingSupplier != null && mIsHidingSupplier.get()) return false;

        if (mSwipeDetector == null) return false;

        return mSwipeDetector.onInterceptTouchEvent(e);
    }

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        if (!isTouchEventInUsableArea(e.getY()) && e.getActionMasked() == MotionEvent.ACTION_DOWN) {
            return false;
        }

        // If touch is disabled, act like a black hole and consume touch events without doing
        // anything with them.
        if (!mIsTouchEnabled) return true;

        if (mSwipeDetector != null) {
            mSwipeDetector.onTouchEvent(e);
        }

        return true;
    }

    /**
     * Updates the close button visibility in the model.
     *
     * @param isPopup Whether the sheet is currently displayed in desktop popup mode.
     * @param content The current sheet content.
     */
    void updateCloseButton(boolean isPopup, @Nullable BottomSheetContent content) {
        boolean showCloseButton = BottomSheetUtils.shouldShowFrameworkCloseButton(isPopup, content);
        mModel.set(BottomSheetProperties.CLOSE_BUTTON_VISIBILITY, showCloseButton);
    }

    /**
     * Gets the current sheet state.
     *
     * @return The current {@link SheetState}.
     */
    @SheetState
    int getSheetState() {
        return mCurrentState;
    }

    /**
     * Gets the target sheet state.
     *
     * @return The target {@link SheetState}.
     */
    @SheetState
    int getTargetSheetState() {
        return mTargetState;
    }

    /**
     * Sets the target sheet state.
     *
     * @param targetState The target {@link SheetState}.
     */
    void setTargetSheetState(@SheetState int targetState) {
        mTargetState = targetState;
    }

    /**
     * Resolves the active target state if settling, or the current stationary state, falling back
     * to {@link SheetState#FULL}.
     */
    @SheetState
    int getTargetOrCurrentState() {
        if (mTargetState != SheetState.NONE && mTargetState != SheetState.SCROLLING) {
            return mTargetState;
        }
        if (mCurrentState != SheetState.NONE && mCurrentState != SheetState.SCROLLING) {
            return mCurrentState;
        }
        return SheetState.FULL;
    }

    void setEdgeToEdgeBottomInsetSupplier(Supplier<Integer> edgeToEdgeBottomInsetSupplier) {
        mEdgeToEdgeBottomInsetSupplier = edgeToEdgeBottomInsetSupplier;
    }

    void setKeyboardInsetSupplier(Supplier<Integer> keyboardInsetSupplier) {
        mKeyboardInsetSupplier = keyboardInsetSupplier;
    }

    @Px
    int getEdgeToEdgeBottomInset() {
        if (mBottomMargin != 0) return 0;
        Integer bottomInsetDp = mEdgeToEdgeBottomInsetSupplier.get();
        assert bottomInsetDp != null;
        @Px int bottomInset = ViewUtils.dpToPx(mResources.getDisplayMetrics(), bottomInsetDp);
        @Px int keyboardInset = mKeyboardInsetSupplier.get();
        return Math.max(0, bottomInset - keyboardInset);
    }

    /**
     * Resolves the effective edge-to-edge bottom inset for the current content and target/current
     * state. Sheets that cover the bottom controls handle the bottom safe-area inset internally
     * when expanded (HALF/FULL), so 0 is returned there; in PEEK mode, the full edge-to-edge bottom
     * inset is still applied.
     */
    @Px
    int getEffectiveEdgeToEdgeBottomInset() {
        return contentCoversBottomControls() && getTargetOrCurrentState() != SheetState.PEEK
                ? 0
                : getEdgeToEdgeBottomInset();
    }

    /**
     * Returns whether the sheet is currently open.
     *
     * @return True if the sheet is open.
     */
    boolean isSheetOpen() {
        return mIsSheetOpen;
    }

    /**
     * Gets the state before the current scrolling sequence began.
     *
     * @return The scrolling start {@link SheetState}.
     */
    @SheetState
    int getScrollingStartState() {
        return mScrollingStartState;
    }

    /**
     * Sets the state before the current scrolling sequence began.
     *
     * @param state The scrolling start {@link SheetState}.
     */
    void setScrollingStartState(@SheetState int state) {
        mScrollingStartState = state;
    }

    /**
     * Updates the internal current sheet state, start state, and properties.
     *
     * @param state The new {@link SheetState}.
     */
    void setInternalCurrentState(@SheetState int state) {
        if (state == SheetState.HIDDEN
                || state == SheetState.SCROLLING
                || (isImeTransitionActive() && state != mCurrentState)) {
            resetImeTransition();
        }
        mScrollingStartState =
                state == SheetState.SCROLLING
                        ? (mCurrentState != SheetState.SCROLLING ? mCurrentState : SheetState.NONE)
                        : SheetState.NONE; // Not scrolling anymore.
        mModel.set(BottomSheetProperties.CONTAINER_TOUCH_ENABLED, state != SheetState.SCROLLING);
        mCurrentState = state;
        if (state == SheetState.HALF || state == SheetState.FULL) {
            // TalkBack will announce the pane title via sendPaneChangeAccessibilityEvent and
            // shift focus when the state settles. We set the focusability here so it is ready
            // when the pane change event is dispatched below. We avoid setting a container-level
            // contentDescription on BottomSheet so that non-interactive descendant views inside
            // the sheet remain discoverable to screen readers during linear navigation.
            setSheetFocusable(true);
        }
        mModel.set(BottomSheetProperties.CURRENT_SHEET_STATE, state);
    }

    /**
     * Sets the current sheet state for testing.
     *
     * @param state The new {@link SheetState}.
     */
    void setSheetStateForTesting(@SheetState int state) {
        mCurrentState = state;
    }

    /**
     * Gets the current sheet content.
     *
     * @return The current {@link BottomSheetContent}, or null.
     */
    @Nullable BottomSheetContent getCurrentSheetContent() {
        return mSheetContent;
    }

    /**
     * Sets the current sheet content and pushes content views and glow spec to the model.
     *
     * @param content The new {@link BottomSheetContent}, or null.
     */
    void setSheetContent(@Nullable BottomSheetContent content) {
        resetImeTransition();
        mSheetContent = content;
        mModel.set(
                BottomSheetProperties.CONTENT_VIEW,
                content != null ? content.getContentView() : null);
        mModel.set(
                BottomSheetProperties.TOOLBAR_VIEW,
                content != null ? content.getToolbarView() : null);
        mModel.set(BottomSheetProperties.GLOW_SPEC, getGlowSpecOrDefault(content));
        updateTopCornersRounded();
    }

    private GlowSpec getGlowSpecOrDefault(@Nullable BottomSheetContent content) {
        if (content == null) return DEFAULT_GLOW_SPEC;
        GlowSpec spec = content.getSheetBackgroundGlowSpecOverride();
        return spec != null ? spec : DEFAULT_GLOW_SPEC;
    }

    /**
     * Handles sheet open state transition and notifies observers.
     *
     * @param reason The reason the sheet opened.
     * @return True if the sheet transitioned to open, false if already open.
     */
    boolean onSheetOpened(@StateChangeReason int reason) {
        if (mIsSheetOpen) return false;
        mIsSheetOpen = true;
        updateTopCornersRounded();
        for (BottomSheetObserver o : mObservers) {
            o.onSheetOpened(reason);
        }
        return true;
    }

    /**
     * Handles sheet closed state transition and notifies observers.
     *
     * @param reason The reason the sheet closed.
     * @return True if the sheet transitioned to closed, false if already closed.
     */
    boolean onSheetClosed(@StateChangeReason int reason) {
        if (!mIsSheetOpen) return false;
        mIsSheetOpen = false;
        updateTopCornersRounded();
        for (BottomSheetObserver o : mObservers) {
            o.onSheetClosed(reason);
        }
        return true;
    }

    /**
     * Notifies observers that the sheet state changed.
     *
     * @param newState The new sheet state.
     * @param reason The reason the state changed.
     */
    void notifySheetStateChanged(@SheetState int newState, @StateChangeReason int reason) {
        for (BottomSheetObserver o : mObservers) {
            o.onSheetStateChanged(newState, reason);
        }
    }

    /**
     * Notifies observers that every observer has been notified of the latest state change.
     *
     * @param newState The current sheet state.
     * @param reason The reason for the latest state change.
     */
    void notifySheetStateChangeCommitted(@SheetState int newState, @StateChangeReason int reason) {
        for (BottomSheetObserver o : mObservers) {
            o.onSheetStateChangeCommitted(newState, reason);
        }
    }

    /**
     * Notifies observers that the sheet offset changed.
     *
     * @param heightFraction The height fraction of the sheet.
     * @param offsetPx The offset in pixels.
     */
    void notifySheetOffsetChanged(float heightFraction, float offsetPx) {
        for (BottomSheetObserver o : mObservers) {
            o.onSheetOffsetChanged(heightFraction, offsetPx);
        }
    }

    /**
     * Notifies observers that the sheet content changed.
     *
     * @param content The new sheet content.
     */
    void notifySheetContentChanged(@Nullable BottomSheetContent content) {
        for (BottomSheetObserver o : mObservers) {
            o.onSheetContentChanged(content);
        }
    }

    /** Notifies observers that the container size changed. */
    void notifyContainerSizeChanged() {
        for (BottomSheetObserver obs : mObservers) {
            obs.onContainerSizeChanged(mContainerWidth, mContainerHeight);
        }
    }

    /**
     * Sets the app header height in pixels and updates the sheet container margins.
     *
     * @param appHeaderHeight The app header height in pixels.
     */
    void setAppHeaderHeight(@Px int appHeaderHeight) {
        mAppHeaderHeight = appHeaderHeight;
        updateContainerMargins();
    }

    /**
     * Sets the top inset in pixels and updates the sheet container margins.
     *
     * @param topInset The top inset in pixels.
     */
    void setTopInset(@Px int topInset) {
        mTopInset = topInset;
        updateContainerMargins();
    }

    /**
     * Sets the requested bottom margin of the sheet container in pixels and updates the effective
     * bottom margin.
     *
     * @param bottomMargin The requested bottom margin in pixels.
     */
    void setBottomMargin(@Px int bottomMargin) {
        mRequestedBottomMargin = bottomMargin;
        updateContainerMargins();
    }

    /**
     * Sets the delegate invoked synchronously to apply container layout and clipping updates to the
     * view hierarchy before observers are notified.
     */
    void setSheetContainerDelegate(SheetContainerDelegate delegate) {
        mSheetContainerDelegate = delegate;
    }

    /**
     * Recomputes the effective top and bottom margins of the sheet container, applies them via the
     * registered container delegate, and notifies observers if the effective bottom margin changed.
     *
     * <p>Callers must invoke this after the app header height, top inset, requested bottom margin,
     * large-form-factor flag, or sheet content changes (e.g. via {@link #setBottomMargin} or layout
     * mode updates).
     */
    void updateContainerMargins() {
        @Px int targetTopMargin = Math.max(mAppHeaderHeight, mTopInset);
        boolean topMarginChanged = mTopMargin != targetTopMargin;
        mTopMargin = targetTopMargin;

        // Enforce the baseline visual requirements for large form factor devices: ensure the sheet
        // physically floats above the logical bottom by attaching a rigid bottom margin offset.
        @Px
        int effectiveBottomMargin =
                mRequestedBottomMargin + (isLargeFormFactorUiEnabled() ? mDesktopBottomMargin : 0);

        @Px int previousBottomMargin = mBottomMargin;
        boolean bottomMarginChanged = previousBottomMargin != effectiveBottomMargin;
        mBottomMargin = effectiveBottomMargin;
        if (mSheetContainerDelegate != null) {
            mSheetContainerDelegate.setContainerMargins(mTopMargin, mBottomMargin);
        }

        if (topMarginChanged) {
            resetImeTransition();
        }
        if (!bottomMarginChanged) return;
        if (mImeTransition != null && mImeTransition.mAnimation != null) {
            // During a closing IME animation on a web page with BottomSheetAsBrowserControls,
            // BottomControlsStacker may defer restoring the bottom chin/toolbar margin until the
            // renderer commits bottomControlsMinHeightOffset after onStart(). Preserve an active
            // closing transition when the margin grows so syncImeTranslationAfterLayout() can
            // refresh restingBottom after relayout; reset on open or margin shrink.
            boolean isClosing = mContainerHeight > mImeTransition.mPreparedContainerHeight;
            if (!isClosing || effectiveBottomMargin <= previousBottomMargin) {
                resetImeTransition();
            }
        }
        notifyContainerBottomMarginChanged(mBottomMargin);
    }

    /** Returns the effective bottom margin of the sheet container in pixels. */
    @Px
    int getContainerBottomMargin() {
        return mBottomMargin;
    }

    /**
     * Notifies observers that the container bottom margin changed.
     *
     * @param bottomMargin The new bottom margin in pixels.
     */
    void notifyContainerBottomMarginChanged(@Px int bottomMargin) {
        for (BottomSheetObserver obs : mObservers) {
            obs.onContainerBottomMarginChanged(bottomMargin);
        }
    }

    /** Notifies observers that the sheet background color override changed. */
    void notifySheetBackgroundColorOverrideChanged() {
        for (BottomSheetObserver o : mObservers) {
            o.onSheetBackgroundColorOverrideChanged();
        }
    }

    /** Notifies observers before the inset animation starts. */
    void notifyBeforeInsetAnimationStart() {
        for (BottomSheetObserver obs : mObservers) {
            obs.beforeInsetAnimationStart();
        }
    }

    /** Notifies observers when the inset animation ends. */
    void notifyInsetAnimationEnd() {
        for (BottomSheetObserver obs : mObservers) {
            obs.onInsetAnimationEnd();
        }
    }

    PropertyModel getModelForTesting() {
        return mModel;
    }

    ObserverList<BottomSheetObserver> getObserversForTesting() {
        return mObservers;
    }

    /**
     * Finds the target state for the sheet based on the current state, offset, and velocity.
     *
     * <p>Note: {@code halfHeight} is derived internally ({@code getHalfRatio() *
     * getMaxSheetHeight()}), whereas {@code peekHeight} and {@code fullHeight} remain passed from
     * {@link BottomSheetCoordinator} because {@code PEEK} requires measuring toolbar and handlebar
     * views and {@code FULL} requires {@code ensureContentDesiredHeightIsComputed()} for {@code
     * WRAP_CONTENT}.
     *
     * @param sheetHeight The current sheet height in flux.
     * @param yVelocity The vertical velocity of the sheet in flux.
     * @param peekHeight The height of the PEEK state in pixels.
     * @param fullHeight The height of the FULL state in pixels.
     * @return The target {@link SheetState}.
     */
    @SheetState
    int getTargetSheetState(
            float sheetHeight, float yVelocity, float peekHeight, float fullHeight) {
        boolean isHalfStateEnabled = isHalfStateEnabled();
        boolean isPeekStateEnabled = isPeekStateEnabled();
        boolean swipeToDismissEnabled = swipeToDismissEnabled();
        float halfHeight = getHalfRatio() * getMaxSheetHeight();
        @SheetState
        int minSwipableState =
                (swipeToDismissEnabled || !isPeekStateEnabled)
                        ? SheetState.HIDDEN
                        : SheetState.PEEK;
        float minOffset = minSwipableState == SheetState.HIDDEN ? 0f : peekHeight;
        float maxOffset = fullHeight;

        if (sheetHeight <= minOffset) return minSwipableState;
        if (sheetHeight >= maxOffset) return SheetState.FULL;

        boolean isMovingDownward = yVelocity < 0;

        // If velocity shouldn't affect dismissing the sheet, reverse effect on the sheet height.
        if (isMovingDownward && !swipeToDismissEnabled) sheetHeight -= yVelocity;

        // Find the two states that the sheet height is between.
        @SheetState int prevState = mScrollingStartState;
        @SheetState
        int nextState =
                isMovingDownward
                        ? getLargestCollapsingState(
                                isMovingDownward,
                                sheetHeight,
                                isHalfStateEnabled,
                                isPeekStateEnabled,
                                minSwipableState,
                                peekHeight,
                                halfHeight,
                                fullHeight)
                        : getSmallestExpandingState(
                                isMovingDownward,
                                sheetHeight,
                                isHalfStateEnabled,
                                isPeekStateEnabled,
                                minSwipableState,
                                peekHeight,
                                halfHeight,
                                fullHeight);

        // Go into the next state only if the threshold for minimal change has been cleared.
        return hasCrossedThresholdToNextState(
                        prevState,
                        nextState,
                        sheetHeight,
                        isMovingDownward,
                        peekHeight,
                        halfHeight,
                        fullHeight)
                ? nextState
                : prevState;
    }

    /**
     * Returns whether the sheet was scrolled far enough to transition into the next state.
     *
     * @param prev The state before the scrolling transition happened.
     * @param next The state before the scrolling transitions into.
     * @param sheetHeight The current sheet height in flux.
     * @param sheetMovesDown True if the sheet moves down.
     * @param peekHeight The height of the PEEK state in pixels.
     * @param halfHeight The height of the HALF state in pixels.
     * @param fullHeight The height of the FULL state in pixels.
     * @return True, iff the sheet was scrolled far enough to transition from |prev| to |next|.
     */
    boolean hasCrossedThresholdToNextState(
            @SheetState int prev,
            @SheetState int next,
            float sheetHeight,
            boolean sheetMovesDown,
            float peekHeight,
            float halfHeight,
            float fullHeight) {
        if (next == prev) return false;
        // Moving from an internal/temporary state always works:
        if (prev == SheetState.NONE || prev == SheetState.SCROLLING) return true;
        float lowerBound = getHeightForState(prev, peekHeight, halfHeight, fullHeight);
        float distance = getHeightForState(next, peekHeight, halfHeight, fullHeight) - lowerBound;
        if (distance == 0) return true;
        return Math.abs((sheetHeight - lowerBound) / distance)
                > getThresholdToNextState(prev, next, sheetMovesDown);
    }

    /**
     * The threshold to enter a state depends on whether a transition skips the half state. The more
     * states to cross, the smaller the (percentual) threshold. A small threshold is used iff:
     *
     * <ul>
     *   <li>It doesn't move into the HALF state,
     *   <li>Skipping the HALF state is allowed, and
     *   <li>The distance is large enough to skip the HALF state
     * </ul>
     *
     * @param prev The state before the scrolling transition happened.
     * @param next The state before the scrolling transitions into.
     * @param sheetMovesDown True if the sheet moves down.
     * @return a threshold (as percentage of the scroll distance covered).
     */
    float getThresholdToNextState(
            @SheetState int prev, @SheetState int next, boolean sheetMovesDown) {
        if (next == SheetState.HALF) return THRESHOLD_TO_NEXT_STATE_3;
        boolean crossesHalf =
                (sheetMovesDown && prev > SheetState.HALF && next < SheetState.HALF)
                        || (!sheetMovesDown && prev < SheetState.HALF && next > SheetState.HALF);
        if (!crossesHalf) return THRESHOLD_TO_NEXT_STATE_3;
        if (!shouldSkipHalfStateOnScrollingDown()) return THRESHOLD_TO_NEXT_STATE_3;
        return THRESHOLD_TO_NEXT_STATE_2;
    }

    /**
     * @return Whether the half state should be skipped when moving the sheet down.
     */
    boolean shouldSkipHalfStateOnScrollingDown() {
        return mSheetContent == null || mSheetContent.skipHalfStateOnScrollingDown();
    }

    private float getHeightForState(
            @SheetState int state, float peekHeight, float halfHeight, float fullHeight) {
        switch (state) {
            case SheetState.PEEK:
                return peekHeight;
            case SheetState.HALF:
                return halfHeight;
            case SheetState.FULL:
                return fullHeight;
            case SheetState.HIDDEN:
            case SheetState.NONE:
            case SheetState.SCROLLING:
            default:
                return 0f;
        }
    }

    /**
     * Returns the largest, acceptable state whose height is smaller than the given sheet height.
     * E.g. if a sheet is between FULL and HALF, collapsing states are PEEK and HALF. Although HALF
     * is closer to the sheet's height, it might have to be skipped. Then, PEEK is returned instead.
     *
     * @param sheetMovesDown If the sheet moves down, some smaller states might be skipped.
     * @param sheetHeight The current sheet height in flux.
     * @param isHalfStateEnabled Whether the HALF state is enabled.
     * @param isPeekStateEnabled Whether the PEEK state is enabled.
     * @param minSwipableState The minimum swipable sheet state.
     * @param peekHeight The height of the PEEK state in pixels.
     * @param halfHeight The height of the HALF state in pixels.
     * @param fullHeight The height of the FULL state in pixels.
     * @return The largest, acceptable, collapsing state.
     */
    private @SheetState int getLargestCollapsingState(
            boolean sheetMovesDown,
            float sheetHeight,
            boolean isHalfStateEnabled,
            boolean isPeekStateEnabled,
            @SheetState int minSwipableState,
            float peekHeight,
            float halfHeight,
            float fullHeight) {
        @SheetState int largestCollapsingState = minSwipableState;
        boolean skipHalfState = !isHalfStateEnabled || shouldSkipHalfStateOnScrollingDown();
        for (@SheetState int i = largestCollapsingState + 1; i < SheetState.FULL; i++) {
            if (i == SheetState.PEEK && !isPeekStateEnabled) continue;
            if (i == SheetState.HALF && skipHalfState) continue;

            float h = getHeightForState(i, peekHeight, halfHeight, fullHeight);
            if (sheetHeight > h || (sheetHeight == h && !sheetMovesDown)) {
                largestCollapsingState = i;
            }
        }
        return largestCollapsingState;
    }

    /**
     * Returns the smallest, acceptable state whose height is larger than the given sheet height.
     * E.g. if the sheet is between PEEK and HALF, expanding states are HALF and FULL. Although HALF
     * is closer to the sheet's height, it might not be enabled. Then, FULL is returned instead.
     *
     * @param sheetMovesDown If the sheet moves down, some collapsing states might be skipped. This
     *     affects the smallest possible expanding state as well.
     * @param sheetHeight The current sheet height in flux.
     * @param isHalfStateEnabled Whether the HALF state is enabled.
     * @param isPeekStateEnabled Whether the PEEK state is enabled.
     * @param minSwipableState The minimum swipable sheet state.
     * @param peekHeight The height of the PEEK state in pixels.
     * @param halfHeight The height of the HALF state in pixels.
     * @param fullHeight The height of the FULL state in pixels.
     * @return The smallest, acceptable, expanding state.
     */
    private @SheetState int getSmallestExpandingState(
            boolean sheetMovesDown,
            float sheetHeight,
            boolean isHalfStateEnabled,
            boolean isPeekStateEnabled,
            @SheetState int minSwipableState,
            float peekHeight,
            float halfHeight,
            float fullHeight) {
        @SheetState
        int largestCollapsingState =
                getLargestCollapsingState(
                        sheetMovesDown,
                        sheetHeight,
                        isHalfStateEnabled,
                        isPeekStateEnabled,
                        minSwipableState,
                        peekHeight,
                        halfHeight,
                        fullHeight);
        @SheetState int smallestExpandingState = SheetState.FULL;
        for (@SheetState int i = smallestExpandingState - 1; i > largestCollapsingState; i--) {
            if (i == SheetState.HALF && !isHalfStateEnabled) continue;
            if (i == SheetState.PEEK && !isPeekStateEnabled) continue;

            float h = getHeightForState(i, peekHeight, halfHeight, fullHeight);
            if (sheetHeight <= h) {
                smallestExpandingState = i;
            }
        }

        return smallestExpandingState;
    }

    /**
     * Gets the duration for settling the sheet in milliseconds.
     *
     * @param targetState The {@link SheetState} to settle into.
     * @return The settle duration in milliseconds.
     */
    long getSettleDuration(@SheetState int targetState) {
        return targetState == SheetState.FULL
                ? ANIMATION_DURATION_EXPAND_MS
                : ANIMATION_DURATION_SHRINK_MS;
    }

    /**
     * Test whether a motion event y-coordinate is in the usable area of the sheet (i.e. not on the
     * shadow shown above the sheet).
     *
     * @param y The y coordinate of the motion event relative to the bottom sheet view.
     * @return Whether the event is considered to be in the usable area of the sheet.
     */
    boolean isTouchEventInUsableArea(float y) {
        return y > 0;
    }

    /**
     * Updates the visible viewport bounds from a window visible display frame.
     *
     * @param displayFrame The display frame rect.
     * @param decorBottom The bottom position of the window decor view in pixels.
     */
    void updateViewportFromDisplayFrame(Rect displayFrame, @Px int decorBottom) {
        mVisibleViewportRect.set(displayFrame);
        if (!contentCoversBottomControls()) {
            mVisibleViewportRect.bottom =
                    Math.min(mVisibleViewportRect.bottom, decorBottom - getEdgeToEdgeBottomInset());
        }
        mVisibleViewportRect.bottom = Math.max(mVisibleViewportRect.bottom, 0);
    }

    /**
     * Updates the visible viewport bounds from window insets and decor view dimensions.
     *
     * @param insets The raw window insets.
     * @param decorWidth The window decor view width in pixels.
     * @param decorHeight The window decor view height in pixels.
     */
    void updateViewportFromWindowInsets(
            WindowInsetsCompat insets, @Px int decorWidth, @Px int decorHeight) {
        int insetTypeMask = WindowInsetsCompat.Type.ime() | WindowInsetsCompat.Type.statusBars();
        if (!contentCoversBottomControls()) {
            insetTypeMask |= WindowInsetsCompat.Type.systemBars();
        }
        Insets combinedInsets = insets.getInsets(insetTypeMask);
        @Px int bottomInset = combinedInsets.bottom;
        if (!contentCoversBottomControls()) {
            bottomInset = Math.max(bottomInset, getEdgeToEdgeBottomInset());
        }
        bottomInset = Math.min(bottomInset, decorHeight);

        mVisibleViewportRect.set(
                combinedInsets.left,
                combinedInsets.top,
                decorWidth - combinedInsets.right,
                decorHeight - bottomInset);
    }

    Rect getVisibleViewportRect() {
        return mVisibleViewportRect;
    }

    Rect getVisibleViewportRectForTesting() {
        return getVisibleViewportRect();
    }

    /**
     * Calculates the height of the content container when resizing content at full height.
     *
     * @param fullHeightPx The sheet height in pixels for the FULL state.
     * @param currentOffsetPx The current sheet offset in pixels.
     * @param handlebarHeight The measured handlebar height in pixels.
     * @return The calculated content container height in pixels.
     */
    @Px
    int calculateContentContainerHeight(
            float fullHeightPx, float currentOffsetPx, @Px int handlebarHeight) {
        float halfHeightPx = getHalfRatio() * getMaxSheetHeight();
        int newHeight = (int) MathUtils.clamp(currentOffsetPx, halfHeightPx, fullHeightPx);
        return Math.max(0, Math.min(mVisibleViewportRect.height(), newHeight) - handlebarHeight);
    }

    /**
     * Updates the vertical layout properties of the bottom sheet content container and background
     * in the model in a single pass.
     *
     * @param decorHeight The window decor view height in pixels.
     * @param handlebarHeight The measured handlebar height in pixels.
     * @param currentOffsetPx The current vertical offset of the sheet from the bottom in pixels.
     * @param fullHeightPx The sheet height for the FULL state in pixels.
     * @param stateHeightPx The sheet height for the target or current state in pixels.
     */
    void updateVerticalLayout(
            @Px int decorHeight,
            @Px int handlebarHeight,
            float currentOffsetPx,
            float fullHeightPx,
            @Px int stateHeightPx) {
        setContentTopMargin(handlebarHeight);
        setContainerHeight(
                calculateTargetContainerHeight(
                        fullHeightPx, currentOffsetPx, stateHeightPx, handlebarHeight));
        setContentBottomPadding(calculateContentBottomPadding());
        setBackgroundHeight(calculateTargetBackgroundHeight(fullHeightPx));
        setKeyboardCurtainHeight(decorHeight);
        updateVisibleBackgroundHeight(currentOffsetPx, fullHeightPx);
    }

    /**
     * Calculates the vertical translation of the sheet view in pixels, clamped to {@code >= 0f}.
     *
     * @param currentOffsetPx The current vertical offset of the sheet from the bottom in pixels.
     * @param browserControlsOffset The vertical offset from browser controls in pixels.
     * @return The non-negative vertical translation in pixels.
     */
    float calculateSheetTranslationY(float currentOffsetPx, float browserControlsOffset) {
        // The browser controls offset is added here so that the sheet's toolbar behaves like the
        // browser controls do.
        @Px int e2eBottomInset = getEffectiveEdgeToEdgeBottomInset();
        float bottomInsetAdjustment =
                currentOffsetPx <= 0 ? 0f : Math.min(currentOffsetPx, e2eBottomInset);
        float translationY =
                (mContainerHeight - currentOffsetPx)
                        + browserControlsOffset
                        - bottomInsetAdjustment;
        return Math.max(0f, translationY);
    }

    // Adaptive UI's half sheet pins its button bar from this sizing: on phones the container is
    // MATCH_PARENT with the edge-to-edge inset as bottom padding, on large form factors it is
    // sized to the state.
    // LINT.IfChange(ContentContainerSizing)
    int calculateTargetContainerHeight(
            float fullHeightPx,
            float currentOffsetPx,
            @Px int stateHeightPx,
            @Px int handlebarHeight) {
        if (isFullHeightResizeContent()) {
            return calculateContentContainerHeight(fullHeightPx, currentOffsetPx, handlebarHeight);
        }
        if (!isLargeFormFactorUiEnabled()) {
            return ViewGroup.LayoutParams.MATCH_PARENT;
        }
        if (isFullHeightWrapContent()) {
            return ViewGroup.LayoutParams.WRAP_CONTENT;
        }
        return stateHeightPx - handlebarHeight;
    }

    @Px
    int calculateContentBottomPadding() {
        return (isFullHeightResizeContent() || isLargeFormFactorUiEnabled())
                ? 0
                : getEffectiveEdgeToEdgeBottomInset();
    }

    // LINT.ThenChange(//components/browser_ui/adaptive_ui/android/java/src/org/chromium/components/browser_ui/adaptive_ui/AdaptiveUiSheetCoordinator.java:ContentContainerSizing)

    int calculateTargetBackgroundHeight(float fullHeightPx) {
        return isLargeFormFactorUiEnabled()
                ? (int) fullHeightPx
                : ViewGroup.LayoutParams.MATCH_PARENT;
    }

    /**
     * Shrinks the background and shadow to match the visible height of the sheet on LFF (desktop
     * currently).
     *
     * <p>When a user drags the sheet downward, the internal view doesn't actually resize; it just
     * gets pushed off-screen. This method visually trims the background to ensure the bottom
     * rounded corners and drop shadows stay perfectly aligned with the bottom of the window instead
     * of disappearing below it.
     */
    void updateVisibleBackgroundHeight(float currentOffsetPx, float fullHeightPx) {
        if (!isLargeFormFactorUiEnabled()) {
            setVisibleBackgroundHeight(0);
            return;
        }

        // The true visual height of the sheet's cosmetic wrapper.
        int visibleHeight = (int) Math.max(0, currentOffsetPx);
        if (visibleHeight == 0) {
            return;
        }

        // Ensure we don't accidentally ask for a bounds size larger than the actual layout limits.
        int targetFullHeight = (int) fullHeightPx;
        if (targetFullHeight > 0) {
            visibleHeight = Math.min(visibleHeight, targetFullHeight);
        }

        setVisibleBackgroundHeight(visibleHeight);
    }

    /**
     * Sets the container height in the model.
     *
     * @param height The container height in pixels or ViewGroup.LayoutParams constant.
     */
    void setContainerHeight(int height) {
        mModel.set(BottomSheetProperties.CONTAINER_HEIGHT, height);
    }

    /** Returns the container height from the model. */
    int getContainerHeight() {
        return mModel.get(BottomSheetProperties.CONTAINER_HEIGHT);
    }

    /**
     * Sets the sheet layout mode in the model and updates container and ancestor clipping.
     *
     * @param mode The sheet layout mode.
     */
    void setSheetLayoutMode(@SheetLayoutMode int mode) {
        @SheetLayoutMode int previousMode = mModel.get(BottomSheetProperties.SHEET_LAYOUT_MODE);
        mModel.set(BottomSheetProperties.SHEET_LAYOUT_MODE, mode);
        if (previousMode != mode) {
            resetImeTransition();
        }
        if (mSheetContainerDelegate != null) {
            mSheetContainerDelegate.setContainerClipToPadding(
                    mode != SheetLayoutMode.DESKTOP_POPUP);
        }
        updateAncestorsUnclipped();
        updateTopCornersRounded();
    }

    /** Returns whether an IME container translation transition is currently active. */
    boolean isImeTransitionActive() {
        return mImeTransition != null && mImeTransition.mAnimation != null;
    }

    private void updateAncestorsUnclipped() {
        if (mSheetContainerDelegate == null) return;
        mSheetContainerDelegate.setAncestorsUnclipped(
                mModel.get(BottomSheetProperties.SHEET_LAYOUT_MODE) == SheetLayoutMode.DESKTOP_POPUP
                        || isImeTransitionActive());
    }

    /** Sets whether the device is on a platform that supports a large form factor. */
    void setIsLargeFormFactor(boolean isLargeFormFactor) {
        mIsLargeFormFactor = isLargeFormFactor;
    }

    /** Returns whether the large form factor popup UI is enabled for the current content. */
    boolean isLargeFormFactorUiEnabled() {
        if (mSheetContent == null) return false;
        return mIsLargeFormFactor && mSheetContent.supportsLargeFormFactor();
    }

    /** Returns whether the large form factor fallback UI is enabled for the current content. */
    boolean isLargeFormFactorFallbackUiEnabled() {
        if (mSheetContent == null) return false;
        return mIsLargeFormFactor && !mSheetContent.supportsLargeFormFactor();
    }

    /** Resolves the {@link SheetLayoutMode} for the current form factor and sheet content. */
    @SheetLayoutMode
    int resolveSheetLayoutMode() {
        if (isLargeFormFactorUiEnabled()) {
            return SheetLayoutMode.DESKTOP_POPUP;
        }
        if (isLargeFormFactorFallbackUiEnabled()) {
            return SheetLayoutMode.DESKTOP_FALLBACK;
        }
        return SheetLayoutMode.STANDARD;
    }

    /**
     * Sets the sheet width in the model.
     *
     * @param width The sheet width in pixels.
     */
    void setSheetWidth(@Px int width) {
        mModel.set(BottomSheetProperties.SHEET_WIDTH_PX, width);
    }

    /** Updates the measured width and height of the outer sheet container. */
    void setSheetContainerDimensions(@Px int width, @Px int height) {
        if (mContainerWidth > 0 && mContainerWidth != width) {
            resetImeTransition();
        }
        mContainerWidth = width;
        mContainerHeight = height;
    }

    /** Returns the width of the outer sheet container in pixels. */
    @Px
    int getSheetContainerWidth() {
        return mContainerWidth;
    }

    /** Returns the height of the outer sheet container in pixels. */
    @Px
    int getSheetContainerHeight() {
        return mContainerHeight;
    }

    /** Sets whether the bottom sheet always uses the full width of the container. */
    void setAlwaysFullWidth(boolean alwaysFullWidth) {
        mAlwaysFullWidth = alwaysFullWidth;
    }

    /** Returns whether the bottom sheet always uses the full width of the container. */
    boolean isAlwaysFullWidth() {
        return mAlwaysFullWidth;
    }

    /**
     * Forces the small screen state for testing.
     *
     * @param isSmallScreen Whether the screen should be considered small for testing.
     */
    static void setSmallScreenForTesting(boolean isSmallScreen) {
        Boolean oldValue = sIsSmallScreenForTesting;
        sIsSmallScreenForTesting = isSmallScreen;
        ResettersForTesting.register(() -> sIsSmallScreenForTesting = oldValue);
    }

    /** Returns whether the screen is considered small, disabling the half state. */
    boolean isSmallScreen() {
        if (sIsSmallScreenForTesting != null) return sIsSmallScreenForTesting;

        float halfRatio = HALF_HEIGHT_RATIO;
        if (mSheetContent != null) {
            float customHalf = mSheetContent.getHalfHeightRatio();
            if (customHalf > 0 && customHalf < HALF_HEIGHT_RATIO) {
                halfRatio = customHalf;
            }
        }

        // A small screen is defined by there being less than 140dp between half and full states.
        float fullToHalfDiff = (1 - halfRatio) * mContainerHeight;
        return fullToHalfDiff < mMinHalfFullDistance;
    }

    /** Returns the maximum possible height that the sheet can be in pixels. */
    @Px
    int getMaxSheetHeight() {
        if (isLargeFormFactorUiEnabled()) {
            // Clamp the height to leave an empty gap at the top of the window equal to the
            // desktop bottom margin (24dp). The bottom margin is already accounted for in
            // mSheetContainer's layout bounds (mContainerHeight).
            return Math.max(0, mContainerHeight - mDesktopBottomMargin);
        }
        return mContainerHeight;
    }

    /** Returns the maximum width of the bottom sheet based on its current state and container. */
    @Px
    int getMaxSheetWidth() {
        if (!mAlwaysFullWidth) {
            if (isLargeFormFactorUiEnabled()) {
                // Clamp the sheet's width to ensure a dedicated 16dp horizontal gap from the edge
                // of the window when it becomes constrained.
                return Math.max(
                        0,
                        Math.min(
                                mLargeFormFactorWidth,
                                mContainerWidth - 2 * mLargeFormFactorEdgeGap));
            }
            if (mContainerWidth > mNarrowWidthThreshold) {
                return mNarrowWidth;
            }
        }
        return mContainerWidth;
    }

    /** Returns whether the sheet covers the full width of the container. */
    boolean isFullWidth() {
        return getMaxSheetWidth() >= mContainerWidth;
    }

    /** Centers and sizes the sheet horizontally in its parent container. */
    void sizeAndPositionSheetInParent() {
        int maxSheetWidth = getMaxSheetWidth();
        setSheetWidth(maxSheetWidth);
        setSheetTranslationX(
                (LocalizationUtils.isLayoutRtl() ? -1 : 1)
                        * (mContainerWidth - maxSheetWidth)
                        / 2f);
        updateTopCornersRounded();
    }

    private void updateTopCornersRounded() {
        if (mSheetContent == null) {
            mModel.set(BottomSheetProperties.TOP_CORNERS_ROUNDED, true);
            return;
        }
        boolean rounded =
                mSheetContent.shouldRoundTopCornersAtPeek()
                        || !isFullWidth()
                        || mModel.get(BottomSheetProperties.SHEET_LAYOUT_MODE)
                                == SheetLayoutMode.DESKTOP_POPUP
                        || !isPeekStateEnabled()
                        || mIsSheetOpen;
        mModel.set(BottomSheetProperties.TOP_CORNERS_ROUNDED, rounded);
    }

    /**
     * Sets the keyboard curtain height in the model.
     *
     * @param height The keyboard curtain height in pixels.
     */
    void setKeyboardCurtainHeight(@Px int height) {
        mModel.set(BottomSheetProperties.KEYBOARD_CURTAIN_HEIGHT, height);
    }

    /**
     * Sets the background color in the model.
     *
     * @param color The background color.
     */
    void setBackgroundColor(@ColorInt int color) {
        mModel.set(BottomSheetProperties.BACKGROUND_COLOR, color);
    }

    /**
     * Sets the accessibility pane title in the model.
     *
     * @param title The pane title.
     */
    void setAccessibilityPaneTitle(@Nullable CharSequence title) {
        mModel.set(BottomSheetProperties.ACCESSIBILITY_PANE_TITLE, title);
    }

    /**
     * Sets the sheet translation Y in the model.
     *
     * @param translationY The translation Y in pixels.
     */
    void setSheetTranslationY(float translationY) {
        mModel.set(BottomSheetProperties.SHEET_TRANSLATION_Y, translationY);
    }

    /** Returns the sheet translation Y from the model. */
    float getSheetTranslationY() {
        return mModel.get(BottomSheetProperties.SHEET_TRANSLATION_Y);
    }

    /**
     * Sets the sheet translation X in the model.
     *
     * @param translationX The translation X in pixels.
     */
    void setSheetTranslationX(float translationX) {
        mModel.set(BottomSheetProperties.SHEET_TRANSLATION_X, translationX);
    }

    /**
     * Sets handlebar visibility in the model.
     *
     * @param visible Whether the handlebar is visible.
     */
    void setHandlebarVisible(boolean visible) {
        mModel.set(BottomSheetProperties.HANDLEBAR_VISIBLE, visible);
    }

    /**
     * Sets the content and toolbar top margin in the model.
     *
     * @param topMargin The top margin in pixels.
     */
    void setContentTopMargin(@Px int topMargin) {
        mModel.set(BottomSheetProperties.CONTENT_TOP_MARGIN, topMargin);
    }

    /**
     * Sets the visible background height in the model.
     *
     * @param height The visible background height in pixels.
     */
    void setVisibleBackgroundHeight(@Px int height) {
        mModel.set(BottomSheetProperties.VISIBLE_BACKGROUND_HEIGHT, height);
    }

    /**
     * Sets whether the sheet is focusable in the model.
     *
     * @param focusable Whether the sheet is focusable.
     */
    void setSheetFocusable(boolean focusable) {
        mModel.set(BottomSheetProperties.SHEET_FOCUSABLE, focusable);
    }

    /**
     * Sets bottom padding on the content container in the model.
     *
     * @param paddingBottom The bottom padding in pixels.
     */
    void setContentBottomPadding(@Px int paddingBottom) {
        mModel.set(BottomSheetProperties.CONTENT_BOTTOM_PADDING, paddingBottom);
    }

    /**
     * Sets the background height in the model.
     *
     * @param height The target background height in pixels.
     */
    void setBackgroundHeight(int height) {
        mModel.set(BottomSheetProperties.BACKGROUND_HEIGHT, height);
    }

    /**
     * Sets the click listener for the drag handlebar in the model.
     *
     * @param listener The click listener.
     */
    void setHandlebarClickListener(@Nullable OnClickListener listener) {
        mModel.set(BottomSheetProperties.HANDLEBAR_CLICK_LISTENER, listener);
    }

    /**
     * Sets the callback invoked when the toolbar holder's size changes in the model.
     *
     * @param callback The callback to invoke on toolbar size change, or null.
     */
    void setToolbarSizeChangedCallback(@Nullable Runnable callback) {
        mModel.set(BottomSheetProperties.TOOLBAR_SIZE_CHANGED_CALLBACK, callback);
    }

    /** Updates the background glow specification in the model based on current content. */
    void updateBackgroundGlow() {
        setGlowSpec(getGlowSpecOrDefault(mSheetContent));
    }

    /**
     * Sets the glow spec in the model.
     *
     * @param spec The glow specification.
     */
    void setGlowSpec(GlowSpec spec) {
        mModel.set(BottomSheetProperties.GLOW_SPEC, spec);
    }

    /** Returns the ratio of the height of the screen that the hidden state is. */
    float getHiddenRatio() {
        return 0;
    }

    /** Returns the ratio of the maximum sheet height that the peeking state is. */
    float getPeekRatio(@Px int peekHeight) {
        int maxSheetHeight = getMaxSheetHeight();
        if (maxSheetHeight <= 0) return 0;
        return (float) peekHeight / maxSheetHeight;
    }

    /**
     * @return The ratio of the height of the screen that the half expanded state is.
     */
    float getHalfRatio() {
        if (mContainerHeight <= 0 || !isHalfStateEnabled()) return 0;

        float customHalfRatio = assumeNonNull(mSheetContent).getHalfHeightRatio();
        assert customHalfRatio != HeightMode.WRAP_CONTENT
                : "Half-height cannot be WRAP_CONTENT. This is only supported for full-height.";

        return customHalfRatio == HeightMode.DEFAULT ? HALF_HEIGHT_RATIO : customHalfRatio;
    }

    /** Returns the resolved PEEK height in pixels for the current content. */
    @Px
    int getPeekHeight(@Px int toolbarHeight, @Px int handlebarHeight) {
        if (mContainerHeight <= 0 || !isPeekStateEnabled()) return 0;

        // If the content has a custom peek ratio set, use that instead of computing one.
        if (mSheetContent != null) {
            int peekHeight = mSheetContent.getPeekHeight();
            if (peekHeight != HeightMode.DEFAULT) {
                assert peekHeight != HeightMode.WRAP_CONTENT : "The peek mode can't wrap content.";
                assert peekHeight > 0 : "Custom peek height must be positive.";
                if (mSheetContent.showHandlebar()) {
                    peekHeight += handlebarHeight;
                }
                // If the max sheet height is smaller than the custom peek height (e.g. when
                // entering
                // Picture-in-Picture mode where the window shrinks dynamically, or LFF desktop
                // modes
                // where top gaps exist), we cap the peek height to the max sheet height instead of
                // throwing an AssertionError. This gracefully allows the bottom sheet to occupy the
                // max allowed size rather than crashing the app.
                int maxSheetHeight = getMaxSheetHeight();
                if (peekHeight > maxSheetHeight) {
                    Log.w(
                            TAG,
                            "Custom peek height (%d) exceeds max sheet height (%d), capping to"
                                    + " max sheet height.",
                            peekHeight,
                            maxSheetHeight);
                    peekHeight = maxSheetHeight;
                }
                return peekHeight;
            }
        }

        if (mSheetContent != null && mSheetContent.showHandlebar()) {
            toolbarHeight += handlebarHeight;
        }
        return toolbarHeight;
    }

    /** Return whether the peeking state for the sheet's content is enabled. */
    boolean isPeekStateEnabled() {
        return mSheetContent != null && mSheetContent.getPeekHeight() != HeightMode.DISABLED;
    }

    /** Return whether the half-height of the sheet is enabled. */
    boolean isHalfStateEnabled() {
        if (mSheetContent == null) return false;

        // Half state is invalid on small screens, when wrapping content at full height, and when
        // explicitly disabled.
        return !isSmallScreen()
                && mSheetContent.getHalfHeightRatio() != HeightMode.DISABLED
                && mSheetContent.getFullHeightRatio() != HeightMode.WRAP_CONTENT;
    }

    /** Return whether the height mode for the full state is WRAP_CONTENT. */
    boolean isFullHeightWrapContent() {
        return mSheetContent != null
                && mSheetContent.getFullHeightRatio() == HeightMode.WRAP_CONTENT;
    }

    /** Return whether the height mode for the full state is RESIZE_CONTENT. */
    boolean isFullHeightResizeContent() {
        if (mSheetContent == null) return false;
        return isHalfStateEnabled()
                && mSheetContent.getFullHeightRatio() == HeightMode.RESIZE_CONTENT;
    }

    /**
     * @return Whether flinging down hard enough will close the sheet.
     */
    boolean swipeToDismissEnabled() {
        return mSheetContent != null ? mSheetContent.swipeToDismissEnabled() : true;
    }

    /**
     * @return The minimum sheet state that the user can swipe to. i.e. flinging down will either
     *     close the sheet or peek it.
     */
    @SheetState
    int getMinSwipableSheetState() {
        return swipeToDismissEnabled() || !isPeekStateEnabled()
                ? SheetState.HIDDEN
                : SheetState.PEEK;
    }

    /**
     * Get the state that the bottom sheet should open to with the provided content.
     *
     * @return The minimum opened state for the current content.
     */
    @SheetState
    int getOpeningState() {
        if (mSheetContent == null) {
            return SheetState.HIDDEN;
        } else if (isPeekStateEnabled()) {
            return SheetState.PEEK;
        } else if (isHalfStateEnabled()) {
            return SheetState.HALF;
        }
        return SheetState.FULL;
    }

    boolean shouldGestureMoveSheet(float currentX, float offsetFromBrowserControls) {
        // If the sheet is scrolling off-screen or in the process of hiding, gestures should not
        // affect it.
        boolean isHiding = mIsHidingSupplier != null && mIsHidingSupplier.get();
        if (offsetFromBrowserControls > 0 || isHiding) return false;

        // If the sheet is already open, or an accessibility service that can perform gestures or
        // uses touch exploration is enabled, there is no need to restrict the swipe area.
        if (isSheetOpen()
                || AccessibilityState.isPerformGesturesEnabled()
                || AccessibilityState.isTouchExplorationEnabled()) {
            return true;
        }
        float startX = mVisibleViewportRect.left;
        float endX = mContainerWidth + startX;
        return currentX > startX && currentX < endX;
    }

    void setIsSheetOpenForTesting(boolean isSheetOpen) {
        mIsSheetOpen = isSheetOpen;
        updateTopCornersRounded();
    }

    void maybeCacheStateForImeAnimation(int typeMask, boolean isKeyboardShowing) {
        if ((typeMask & WindowInsetsCompat.Type.ime()) == 0) return;
        if (mStateBeforeKeyboardShown != SheetState.NONE) return;
        // This captures the BottomSheet state prior to a layout pass, so isKeyboardShowing will
        // still return false.
        if (isKeyboardShowing) return;
        if (isScrolling()) return;

        @SheetState
        int stateToCache = mCurrentState == SheetState.SCROLLING ? mTargetState : mCurrentState;
        if (stateToCache == SheetState.NONE || stateToCache == SheetState.SCROLLING) return;

        assert mKeyboardToken == TokenHolder.INVALID_TOKEN;
        assert !mKeyboardTokenHolder.hasTokens();

        // The bottom sheet state will not have been updated yet at this point, so
        // store for later use.
        mStateBeforeKeyboardShown = stateToCache;
        mKeyboardToken = mKeyboardTokenHolder.acquireToken();
    }

    @SheetState
    int maybeRevertStateOnLayoutChange(
            int currentDecorHeight, int previousScreenHeight, boolean isKeyboardShowing) {
        // If the screen height has changed, reset the cached state since it may no longer be valid.
        if (previousScreenHeight != currentDecorHeight) {
            resetCachedKeyboardState();
            if (previousScreenHeight > 0) {
                resetImeTransition();
            }
        }

        @SheetState int stateToRestore = SheetState.NONE;

        if (!isKeyboardShowing
                && mKeyboardToken != TokenHolder.INVALID_TOKEN
                && mStateBeforeKeyboardShown != SheetState.NONE
                && isFullHeightResizeContent()) {
            assert mKeyboardTokenHolder.hasTokens();
            stateToRestore = mStateBeforeKeyboardShown;
            resetCachedKeyboardState();
        }
        return stateToRestore;
    }

    void resetCachedKeyboardState() {
        mStateBeforeKeyboardShown = SheetState.NONE;
        if (mKeyboardToken != TokenHolder.INVALID_TOKEN) {
            mKeyboardTokenHolder.releaseToken(mKeyboardToken);
            mKeyboardToken = TokenHolder.INVALID_TOKEN;
        }
    }

    /** Captures the pre-IME container height and sheet translation before inset layout. */
    void onPrepareImeAnimation(int typeMask) {
        if (!BottomSheetFeatureMap.sBottomSheetSmoothKeyboardTransition.isEnabled()
                || (typeMask & WindowInsetsCompat.Type.ime()) == 0) {
            return;
        }
        int seedInset = -1;
        if (mImeTransition != null && mImeTransition.mAnimation != null) {
            seedInset = mImeTransition.mLastProgressInset;
            resetImeTransition();
        }
        // Snapshot the un-translated sheet translation before layout. On interrupted open<->close
        // reversals this cancels algebraically with seedInset at onStart(), preserving exact
        // 0px top continuity without stalling on overshoot past the reversal inset.
        mImeTransition = new ImeTransition(mContainerHeight, getSheetTranslationY(), seedInset);
    }

    /** Starts tracking an IME animation and seeds Frame 0 container translation. */
    void onStartImeAnimation(
            WindowInsetsAnimationCompat animation,
            WindowInsetsAnimationCompat.BoundsCompat bounds,
            @Nullable WindowInsetsCompat targetInsets,
            boolean isKeyboardInOverlayMode) {
        if (!BottomSheetFeatureMap.sBottomSheetSmoothKeyboardTransition.isEnabled()) {
            resetImeTransition();
            return;
        }
        if ((animation.getTypeMask() & WindowInsetsCompat.Type.ime()) == 0) {
            return;
        }
        ImeTransition staged = mImeTransition;
        resetImeTransition();
        if (staged == null || staged.mAnimation != null || targetInsets == null) {
            return;
        }
        @Px int lowerBottom = bounds.getLowerBound().bottom;
        @Px int upperBottom = bounds.getUpperBound().bottom;
        @Px int targetIme = targetInsets.getInsets(WindowInsetsCompat.Type.ime()).bottom;
        @Px
        int navBarBottom = targetInsets.getInsets(WindowInsetsCompat.Type.navigationBars()).bottom;
        boolean isOpening = targetIme > lowerBottom;
        boolean isHiding = mIsHidingSupplier != null && mIsHidingSupplier.get();
        boolean resizedInImeDirection =
                isOpening
                        ? mContainerHeight < staged.mPreparedContainerHeight
                        : mContainerHeight > staged.mPreparedContainerHeight;
        if (staged.mPreparedContainerHeight <= 0
                || mContainerHeight <= 0
                || !resizedInImeDirection
                || isKeyboardInOverlayMode
                || mSheetContent == null
                || isHiding
                || mCurrentState == SheetState.HIDDEN
                || mCurrentState == SheetState.SCROLLING
                || upperBottom <= lowerBottom) {
            return;
        }
        @Px int heightDelta = Math.abs(mContainerHeight - staged.mPreparedContainerHeight);
        @Px int restingBottom = computeImeRestingBottom(upperBottom, heightDelta, navBarBottom);
        @Px int startInset = isOpening ? lowerBottom : upperBottom;
        @Px int startBottom = Math.max(startInset, restingBottom);
        @Px int targetBottom = Math.max(targetIme, restingBottom);
        boolean hasValidTravel =
                isOpening ? targetBottom > startBottom : startBottom > targetBottom;
        if (upperBottom <= Math.max(navBarBottom, restingBottom)
                || !hasValidTravel
                || MathUtils.areFloatsEqual(
                        staged.mStartSheetTranslationY, getSheetTranslationY())) {
            return;
        }
        int seedInset = staged.mLastProgressInset >= 0 ? staged.mLastProgressInset : startInset;
        staged.mAnimation = animation;
        staged.mStartInset = startInset;
        staged.mRestingBottom = restingBottom;
        staged.mLastProgressInset = seedInset;
        mImeTransition = staged;
        updateAncestorsUnclipped();
        // Seed Frame 0 immediately so the sheet starts from its pre-IME top before draw.
        applyImeContainerTranslation(targetInsets, seedInset);
    }

    /** Updates container translation for the active IME animation; returns true if handled. */
    boolean onProgressImeAnimation(
            WindowInsetsCompat insets,
            List<WindowInsetsAnimationCompat> animations,
            @Nullable WindowInsetsCompat targetInsets) {
        ImeTransition transition = mImeTransition;
        if (transition == null
                || transition.mAnimation == null
                || !animations.contains(transition.mAnimation)) {
            return false;
        }
        @Px int currentIme = insets.getInsets(WindowInsetsCompat.Type.ime()).bottom;
        transition.mLastProgressInset = currentIme;
        applyImeContainerTranslation(targetInsets, currentIme);
        return true;
    }

    /** Completes the active IME animation when its corresponding animation ends. */
    void onEndImeAnimation(WindowInsetsAnimationCompat animation) {
        if (mImeTransition != null && animation == mImeTransition.mAnimation) {
            resetImeTransition();
        }
    }

    /** Re-syncs active IME translation after a container layout change (e.g. delayed margin). */
    void syncImeTranslationAfterLayout(@Nullable WindowInsetsCompat targetInsets) {
        ImeTransition transition = mImeTransition;
        if (transition == null || transition.mAnimation == null) return;
        if (targetInsets == null) {
            resetImeTransition();
            return;
        }
        @Px int targetIme = targetInsets.getInsets(WindowInsetsCompat.Type.ime()).bottom;
        if (targetIme < transition.mStartInset) {
            if (mContainerHeight <= transition.mPreparedContainerHeight) {
                resetImeTransition();
                return;
            }
            @Px
            int navBarBottom =
                    targetInsets.getInsets(WindowInsetsCompat.Type.navigationBars()).bottom;
            @Px
            int newRestingBottom =
                    computeImeRestingBottom(
                            transition.mStartInset,
                            mContainerHeight - transition.mPreparedContainerHeight,
                            navBarBottom);
            if (transition.mStartInset <= Math.max(navBarBottom, newRestingBottom)) {
                resetImeTransition();
                return;
            }
            transition.mRestingBottom = newRestingBottom;
        } else if (mContainerHeight >= transition.mPreparedContainerHeight) {
            resetImeTransition();
            return;
        }
        applyImeContainerTranslation(targetInsets, transition.mLastProgressInset);
    }

    /** Cancels any staged or active IME container-translation transition. */
    void resetImeTransition() {
        ImeTransition transition = mImeTransition;
        if (transition == null) return;
        boolean wasActive = transition.mAnimation != null;
        mImeTransition = null;
        if (wasActive) {
            if (mSheetContainerDelegate != null) {
                mSheetContainerDelegate.setContainerTranslationY(0f);
            }
            updateAncestorsUnclipped();
        }
    }

    private @Px int computeImeRestingBottom(
            @Px int upperBottom, @Px int containerHeightDelta, @Px int navBarBottom) {
        @Px int marginFloor = Math.max(0, upperBottom - containerHeightDelta);
        if (mBottomMargin != 0
                || (contentCoversBottomControls()
                        && getTargetOrCurrentState() != SheetState.PEEK)) {
            return marginFloor;
        }
        return Math.max(marginFloor, navBarBottom);
    }

    private void applyImeContainerTranslation(
            @Nullable WindowInsetsCompat targetInsets, @Px int currentIme) {
        ImeTransition transition = mImeTransition;
        if (transition == null || mSheetContainerDelegate == null || targetInsets == null) {
            return;
        }
        @Px int targetIme = targetInsets.getInsets(WindowInsetsCompat.Type.ime()).bottom;
        @Px int startBottom = Math.max(transition.mStartInset, transition.mRestingBottom);
        @Px int targetBottom = Math.max(targetIme, transition.mRestingBottom);
        int totalTravel = targetBottom - startBottom;
        if (totalTravel == 0) {
            mSheetContainerDelegate.setContainerTranslationY(0f);
            return;
        }
        @Px int currentBottom = Math.max(currentIme, transition.mRestingBottom);
        float remaining =
                MathUtils.clamp((float) (targetBottom - currentBottom) / totalTravel, 0f, 1f);
        float translationY =
                (transition.mStartSheetTranslationY - getSheetTranslationY()) * remaining;
        mSheetContainerDelegate.setContainerTranslationY(translationY == 0f ? 0f : translationY);
    }

    @ColorInt
    int getBackgroundColor(
            int colorNonModal,
            int colorModal,
            float maxOffset,
            float minOffset,
            float currentOffset) {
        if (mSheetContent == null) return colorNonModal;

        if (mSheetContent.hasSolidBackgroundColor()) {
            int overrideColor = mSheetContent.getSheetBackgroundColorOverride();
            if (overrideColor != Color.TRANSPARENT) {
                return overrideColor;
            }
        }

        // Calculate the color based on the ratio between PEEK / FULL state.
        boolean isResizableSheet = isHalfStateEnabled() || isPeekStateEnabled();
        if (!isResizableSheet || maxOffset <= minOffset || colorModal == colorNonModal) {
            return BottomSheetUtils.isSheetNonModal(mSheetContent) ? colorNonModal : colorModal;
        }

        float colorRatio = Math.max(0, currentOffset - minOffset) / (maxOffset - minOffset);
        return ColorUtils.overlayColor(colorNonModal, colorModal, colorRatio);
    }

    @StringRes
    int getAccessibilityStringIdForState(@SheetState int state) {
        assert mSheetContent != null : "Sheet content cannot be null";
        switch (state) {
            case SheetState.PEEK:
                return mSheetContent.getSheetClosedAccessibilityStringId();
            case SheetState.HALF:
                return mSheetContent.getSheetHalfHeightAccessibilityStringId();
            case SheetState.FULL:
                return mSheetContent.getSheetFullHeightAccessibilityStringId();
            case SheetState.HIDDEN:
                return mSheetContent.getSheetHiddenAccessibilityStringId();
            default:
                assert false : "Invalid sheet state: " + state;
                return Resources.ID_NULL;
        }
    }

    boolean hasKeyboardTokenForTesting() {
        return mKeyboardToken != TokenHolder.INVALID_TOKEN;
    }

    @SheetState
    int getStateBeforeKeyboardShownForTesting() {
        return mStateBeforeKeyboardShown;
    }

    private boolean contentCoversBottomControls() {
        return mSheetContent != null && mSheetContent.coversBottomControls();
    }

    /**
     * Projects the container height in pixels for a given target IME inset.
     *
     * @param insets The {@link WindowInsetsCompat} containing target insets.
     * @param decorHeight The total height of the decor view in pixels.
     * @param topInset The top inset in pixels.
     * @return The projected container height in pixels.
     */
    @Px
    int getProjectedContainerHeight(
            @Nullable WindowInsetsCompat insets, @Px int decorHeight, @Px int topInset) {
        @Px
        int targetImeInsetPx =
                insets != null ? insets.getInsets(WindowInsetsCompat.Type.ime()).bottom : 0;
        @Px
        int systemBarBottomInset =
                insets != null ? insets.getInsets(WindowInsetsCompat.Type.systemBars()).bottom : 0;

        Integer e2eBottomInsetDp = mEdgeToEdgeBottomInsetSupplier.get();
        @Px
        int rawE2eBottomInset =
                e2eBottomInsetDp != null
                        ? ViewUtils.dpToPx(mResources.getDisplayMetrics(), e2eBottomInsetDp)
                        : 0;
        boolean isDrawingToBottomEdge = rawE2eBottomInset > 0;

        // When drawing to the bottom edge and the IME inset does not exceed the bottom system
        // bar inset, EdgeToEdgeControllerImpl#consumeWindowInsets consumes Type.ime()
        // (Insets.NONE) alongside navigationBars(), so EdgeToEdgeLayoutCoordinator applies 0
        // bottom padding.
        @Px
        int rootBottomPadding =
                (isDrawingToBottomEdge && targetImeInsetPx <= systemBarBottomInset)
                        ? 0
                        : Math.max(
                                targetImeInsetPx, isDrawingToBottomEdge ? 0 : systemBarBottomInset);
        @Px int containerBottomMargin = getContainerBottomMargin();
        return Math.max(
                0,
                decorHeight
                        - Math.max(topInset, mTopMargin)
                        - rootBottomPadding
                        - containerBottomMargin);
    }

    /**
     * Projects the visible viewport height in pixels for a given target IME inset.
     *
     * @param insets The {@link WindowInsetsCompat} containing target insets.
     * @param decorHeight The total height of the decor view in pixels.
     * @param coversBottomControls Whether the sheet content covers bottom controls.
     * @return The projected viewport height in pixels.
     */
    @Px
    int getProjectedViewportHeight(
            @Nullable WindowInsetsCompat insets,
            @Px int decorHeight,
            boolean coversBottomControls) {
        @Px
        int targetImeInsetPx =
                insets != null ? insets.getInsets(WindowInsetsCompat.Type.ime()).bottom : 0;
        @Px
        int statusBarTop =
                insets != null ? insets.getInsets(WindowInsetsCompat.Type.statusBars()).top : 0;
        @Px
        int systemBarBottomInset =
                insets != null ? insets.getInsets(WindowInsetsCompat.Type.systemBars()).bottom : 0;

        Integer e2eBottomInsetDp = mEdgeToEdgeBottomInsetSupplier.get();
        @Px
        int rawE2eBottomInset =
                e2eBottomInsetDp != null
                        ? ViewUtils.dpToPx(mResources.getDisplayMetrics(), e2eBottomInsetDp)
                        : 0;
        @Px
        int effectiveE2eInset =
                mBottomMargin != 0 ? 0 : Math.max(0, rawE2eBottomInset - targetImeInsetPx);
        @Px
        int viewportBottomInset =
                coversBottomControls
                        ? targetImeInsetPx
                        : Math.max(
                                targetImeInsetPx,
                                Math.max(systemBarBottomInset, effectiveE2eInset));
        return Math.max(0, decorHeight - statusBarTop - Math.min(viewportBottomInset, decorHeight));
    }

    /**
     * Calculates the projected height of the sheet's content container in pixels for the current
     * target IME state purely, without mutating any mediator or coordinator layout state.
     *
     * @param insets The {@link WindowInsetsCompat} containing target insets.
     * @param decorHeight The total height of the decor view in pixels.
     * @param topInset The top inset in pixels.
     * @param handlebarHeight The handlebar height in pixels.
     * @return The projected content container height in pixels, or 0 if inactive/hidden.
     */
    @Px
    int getProjectedContentHeightForIme(
            @Nullable WindowInsetsCompat insets,
            @Px int decorHeight,
            @Px int topInset,
            @Px int handlebarHeight) {
        if (mSheetContent == null) {
            return 0;
        }

        @Px
        int projectedContainerHeight = getProjectedContainerHeight(insets, decorHeight, topInset);
        if (projectedContainerHeight <= 0) {
            return 0;
        }

        BottomSheetContent content = mSheetContent;
        float halfRatio = isHalfStateEnabled() ? getHalfRatio() : HALF_HEIGHT_RATIO;
        if (halfRatio <= 0) {
            float customHalf = content.getHalfHeightRatio();
            halfRatio = (customHalf > 0 && customHalf <= 1.0f) ? customHalf : HALF_HEIGHT_RATIO;
        }
        float fullToHalfDiff = (1.0f - halfRatio) * projectedContainerHeight;
        boolean isProjectedSmallScreen =
                sIsSmallScreenForTesting != null
                        ? sIsSmallScreenForTesting
                        : fullToHalfDiff < mMinHalfFullDistance;
        boolean isProjectedHalfEnabled =
                !isProjectedSmallScreen
                        && content.getHalfHeightRatio() != HeightMode.DISABLED
                        && content.getFullHeightRatio() != HeightMode.WRAP_CONTENT;
        boolean isProjectedFullResizeContent =
                isProjectedHalfEnabled && content.getFullHeightRatio() == HeightMode.RESIZE_CONTENT;

        @Px
        int imeInset = insets != null ? insets.getInsets(WindowInsetsCompat.Type.ime()).bottom : 0;
        @SheetState
        int state =
                (mTargetState != SheetState.NONE && mTargetState != SheetState.SCROLLING)
                        ? mTargetState
                        : mCurrentState;
        if (imeInset == 0
                && mKeyboardToken != TokenHolder.INVALID_TOKEN
                && mStateBeforeKeyboardShown != SheetState.NONE
                && isProjectedFullResizeContent) {
            state = mStateBeforeKeyboardShown;
        }
        if (state != SheetState.HALF && state != SheetState.FULL) {
            return 0;
        }

        @SheetState int targetState = state;
        if (targetState == SheetState.HALF && !isProjectedHalfEnabled) {
            targetState = SheetState.FULL;
        }

        @Px
        int projectedMaxSheetHeight =
                isLargeFormFactorUiEnabled()
                        ? Math.max(0, projectedContainerHeight - mDesktopBottomMargin)
                        : projectedContainerHeight;
        if (projectedMaxSheetHeight <= 0) {
            return 0;
        }

        boolean coversBottomControls = contentCoversBottomControls();
        if (isProjectedFullResizeContent) {
            float maxRatioCap = content.getMaxResizeContentHeightRatio();
            float fullRatio =
                    (maxRatioCap <= 0.0f || maxRatioCap > BottomSheetContent.MAX_HEIGHT_RATIO)
                            ? BottomSheetContent.MAX_HEIGHT_RATIO
                            : maxRatioCap;
            float targetOffsetPx =
                    targetState == SheetState.HALF
                            ? projectedMaxSheetHeight * halfRatio
                            : Math.min(
                                    projectedMaxSheetHeight, projectedMaxSheetHeight * fullRatio);
            @Px
            int projectedViewportHeight =
                    getProjectedViewportHeight(insets, decorHeight, coversBottomControls);
            return Math.max(
                    0,
                    Math.min(projectedViewportHeight, Math.round(targetOffsetPx))
                            - handlebarHeight);
        }

        // Non-RESIZE_CONTENT sheet fallback.
        float customFullRatio = content.getFullHeightRatio();
        float fullRatio =
                (customFullRatio == HeightMode.DEFAULT
                                || customFullRatio == HeightMode.RESIZE_CONTENT)
                        ? BottomSheetContent.MAX_HEIGHT_RATIO
                        : customFullRatio;
        float targetOffsetPx =
                targetState == SheetState.HALF
                        ? projectedMaxSheetHeight * halfRatio
                        : Math.min(projectedMaxSheetHeight, projectedMaxSheetHeight * fullRatio);

        if (isLargeFormFactorUiEnabled()) {
            return Math.max(0, Math.round(targetOffsetPx) - handlebarHeight);
        }

        Integer e2eBottomInsetDp = mEdgeToEdgeBottomInsetSupplier.get();
        @Px
        int rawE2eBottomInset =
                e2eBottomInsetDp != null
                        ? ViewUtils.dpToPx(mResources.getDisplayMetrics(), e2eBottomInsetDp)
                        : 0;
        @Px
        int targetImeInsetPx =
                insets != null ? insets.getInsets(WindowInsetsCompat.Type.ime()).bottom : 0;
        @Px int contentBottomPadding = 0;
        if (mBottomMargin == 0 && !(coversBottomControls && targetState != SheetState.PEEK)) {
            contentBottomPadding = Math.max(0, rawE2eBottomInset - targetImeInsetPx);
        }

        return Math.max(
                0,
                Math.min(projectedMaxSheetHeight, Math.round(targetOffsetPx))
                        - handlebarHeight
                        - contentBottomPadding);
    }
}
