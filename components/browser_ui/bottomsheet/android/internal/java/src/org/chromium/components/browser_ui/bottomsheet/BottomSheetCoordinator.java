// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.bottomsheet;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.components.browser_ui.bottomsheet.BottomSheetContent.MAX_HEIGHT_RATIO;

import android.animation.Animator;
import android.animation.ValueAnimator;
import android.content.Context;
import android.content.res.Resources;
import android.graphics.Rect;
import android.view.MotionEvent;
import android.view.View;
import android.view.View.MeasureSpec;
import android.view.View.OnLayoutChangeListener;
import android.view.ViewGroup;
import android.view.ViewGroup.MarginLayoutParams;
import android.view.Window;

import androidx.annotation.ColorInt;
import androidx.annotation.Px;
import androidx.annotation.StringRes;
import androidx.annotation.VisibleForTesting;
import androidx.core.content.ContextCompat;
import androidx.core.view.WindowInsetsAnimationCompat;
import androidx.core.view.WindowInsetsCompat;

import org.chromium.base.Callback;
import org.chromium.base.Log;
import org.chromium.base.MathUtils;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent.HeightMode;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetView.SheetLayoutMode;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.browser_ui.widget.animation.CancelAwareAnimatorListener;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.ui.insets.InsetObserver.WindowInsetObserver;
import org.chromium.ui.insets.InsetObserver.WindowInsetsAnimationListener;
import org.chromium.ui.interpolators.Interpolators;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;

import java.util.List;
import java.util.function.Supplier;

/**
 * This class defines the bottom sheet that has multiple states and a persistently showing toolbar.
 * Namely, the states are: - PEEK: Only the toolbar is visible at the bottom of the screen. - HALF:
 * The sheet is expanded to consume around half of the screen. - FULL: The sheet is expanded to its
 * full height.
 *
 * <p>All the computation in this file is based off of the bottom of the screen instead of the top
 * for simplicity. This means that the bottom of the screen is 0 on the Y axis.
 */
@NullMarked
class BottomSheetCoordinator
        implements BottomSheetSwipeDetector.SwipeableBottomSheet, View.OnLayoutChangeListener {
    private static final String TAG = "BottomSheet";

    /** The desired height of a content that has just been shown or whose height was invalidated. */
    private static final float HEIGHT_UNSPECIFIED = -1.0f;

    /**
     * The maximum number of settle animations {@link #endAnimationsForTesting()} ends, in case
     * observers keep starting new ones.
     */
    static final int MAX_ANIMATIONS_ENDED_FOR_TESTING = 8;

    /** The view representing the bottom sheet. */
    private final BottomSheetView mView;

    /** A means of reporting an exception/stack without crashing. */
    private static @Nullable Callback<Throwable> sExceptionReporter;

    /** Coordinates sheet state transitions, lifecycle, and event dispatch. */
    private final BottomSheetMediator mMediator;

    /**
     * Reusable rect for querying the window visible display frame without per-frame allocations.
     */
    private final Rect mTmpDisplayFrame = new Rect();

    /** The default peek height of the sheet. */
    private final @Px int mDefaultPeekHeight;

    /** The model managing presentation properties of the bottom sheet. */
    private final PropertyModel mModel;

    private @Nullable WindowInsetObserver mWindowInsetObserver;
    private final Rect mPreviousVisibleViewportRect = new Rect();

    /** The view that contains the sheet. */
    private ViewGroup mSheetContainer;

    private @Nullable BottomSheetContainerDelegate mSheetContainerDelegate;

    /** The height of the screen in the previous layout pass. */
    private int mPreviousScreenHeight;

    /** The bottom inset in pixels from the previous container layout pass. */
    private @Px int mPreviousBottomInset;

    /** The animator used to move the sheet to a fixed state when released by the user. */
    private @Nullable ValueAnimator mSettleAnimator;

    /** The desired height of the current content view. */
    private float mContentDesiredHeight = HEIGHT_UNSPECIFIED;

    /**
     * The current offset of the sheet from the bottom of the screen in px. This does not include
     * added offset from the scrolling of the browser controls which allows the sheet's toolbar to
     * show and hide in-sync with the top toolbar.
     */
    private float mCurrentOffsetPx;

    /**
     * The last offset ratio sent to observers of onSheetOffsetChanged(). This is used to ensure the
     * min and max values are provided at least once (0 and 1).
     */
    private float mLastOffsetRatioSent;

    /** Whether {@link #destroy()} has been called. */
    private boolean mIsDestroyed;

    /** How many {@link #setInternalCurrentState} dispatches are currently running. */
    private int mStateDispatchDepth;

    /** The reason for the latest state change dispatched to observers. */
    private @StateChangeReason int mLastStateChangeReason = StateChangeReason.NONE;

    /** The ratio in the range [0, 1] that the browser controls are hidden. */
    private float mBrowserControlsHiddenRatio;

    /** The window for the bottom sheet. */
    private @MonotonicNonNull Window mWindow;

    /** Observer for inset changes. */
    private InsetObserver mInsetObserver;

    private @Nullable WindowInsetsAnimationListener mWindowInsetsAnimationListener;
    private @Nullable OnLayoutChangeListener mContainerLayoutChangeListener;

    /** The last recorded app header height, in px. */
    private int mAppHeaderHeight;

    /** The last recorded top inset, in px. */
    private @Px int mTopInset;

    private @ColorInt int mSheetBgColor;
    private boolean mIsRelayingOutContainer;

    @Override
    public boolean shouldGestureMoveSheet(MotionEvent initialEvent, MotionEvent currentEvent) {
        return mMediator.shouldGestureMoveSheet(
                currentEvent.getRawX(), getOffsetFromBrowserControls());
    }

    /**
     * Constructor for the bottom sheet coordinator.
     *
     * @param view The inflated {@link BottomSheetView}.
     */
    BottomSheetCoordinator(BottomSheetView view) {
        mView = view;
        Context context = mView.getContext();
        Resources res = mView.getResources();
        mDefaultPeekHeight = res.getDimensionPixelSize(R.dimen.bottom_sheet_peek_height);
        mSheetBgColor = getNonModalBottomSheetBgColor(context);

        mModel = buildModel();
        mMediator = new BottomSheetMediator(mModel, res);
        mMediator.initSwipeDetector(context, this);
        mMediator.setIsHidingSupplier(this::isHiding);
        PropertyModelChangeProcessor.create(mModel, mView, BottomSheetViewBinder::bind);
    }

    /** Returns the underlying {@link BottomSheetView}. */
    BottomSheetView getView() {
        return mView;
    }

    private PropertyModel buildModel() {
        return new PropertyModel.Builder(BottomSheetProperties.ALL_KEYS)
                .with(
                        BottomSheetProperties.CLOSE_BUTTON_CLICK_LISTENER,
                        v -> setSheetState(SheetState.HIDDEN, true, StateChangeReason.CLOSE_BUTTON))
                .with(BottomSheetProperties.SHEET_WIDTH_PX, ViewGroup.LayoutParams.MATCH_PARENT)
                .with(BottomSheetProperties.CONTAINER_HEIGHT, ViewGroup.LayoutParams.MATCH_PARENT)
                .build();
    }

    /**
     * @param reporter A means of reporting an exception without crashing.
     */
    static void setExceptionReporter(Callback<Throwable> reporter) {
        sExceptionReporter = reporter;
    }

    /** Called when the activity containing the {@link BottomSheetCoordinator} is destroyed. */
    void destroy() {
        mIsDestroyed = true;
        if (mInsetObserver != null) {
            if (mWindowInsetObserver != null) {
                mInsetObserver.removeObserver(mWindowInsetObserver);
                mWindowInsetObserver = null;
            }
        }
        if (mWindowInsetsAnimationListener != null) {
            mInsetObserver.removeWindowInsetsAnimationListener(mWindowInsetsAnimationListener);
            mWindowInsetsAnimationListener = null;
        }
        if (mContainerLayoutChangeListener != null) {
            mSheetContainer.removeOnLayoutChangeListener(mContainerLayoutChangeListener);
            mContainerLayoutChangeListener = null;
        }
        mMediator.destroy();
        mSheetContainerDelegate = null;
        endAnimations();
    }

    /**
     * Ends the current settle animation. An animation started while ending it is kept; see {@link
     * #endAnimationsForTesting()}.
     */
    void endAnimations() {
        ValueAnimator animator = mSettleAnimator;
        if (animator == null) return;
        animator.end();
        // Ending the animation can synchronously start a new one, e.g. the next content's opening
        // animation once the sheet is hidden. Don't drop it.
        if (mSettleAnimator == animator) mSettleAnimator = null;
    }

    /**
     * @return Whether the sheet is in the process of hiding.
     */
    boolean isHiding() {
        return mSettleAnimator != null && getTargetSheetState() == SheetState.HIDDEN;
    }

    /**
     * Adds layout change listeners to the views that the bottom sheet depends on. Namely the
     * heights of the root view and control container are important as they are used in many of the
     * calculations in this class.
     *
     * @param window Android window for getting insets.
     * @param keyboardDelegate Delegate for hiding the keyboard.
     * @param alwaysFullWidth Whether bottom sheet is always full-width.
     * @param edgeToEdgeBottomInsetSupplier The supplier of the bottom inset in DP when e2e is on.
     * @param appHeaderHeight The app header height, in px.
     * @param bottomMargin The extra margin to add to the bottom of sheet container.
     * @param insetObserver An observer for inset changes.
     * @param isLargeFormFactor Whether the device is on a platform that supports a large form
     *     factor.
     */
    @Initializer
    public void init(
            Window window,
            KeyboardVisibilityDelegate keyboardDelegate,
            boolean alwaysFullWidth,
            Supplier<Integer> edgeToEdgeBottomInsetSupplier,
            int appHeaderHeight,
            int bottomMargin,
            InsetObserver insetObserver,
            boolean isLargeFormFactor) {
        mWindow = window;
        mInsetObserver = insetObserver;
        mMediator.setEdgeToEdgeBottomInsetSupplier(edgeToEdgeBottomInsetSupplier);
        mMediator.setKeyboardInsetSupplier(mInsetObserver.getSupplierForKeyboardInset());
        mSheetContainer = (ViewGroup) mView.getParent();
        BottomSheetContainerDelegate delegate = new BottomSheetContainerDelegate(mSheetContainer);
        mSheetContainerDelegate = delegate;
        mMediator.setSheetContainerDelegate(delegate);
        onAppHeaderHeightChanged(appHeaderHeight);
        setBottomMargin(bottomMargin);

        mMediator.setHandlebarClickListener(v -> toggleSheetState());

        mMediator.setSheetContainerDimensions(
                mSheetContainer.getWidth(), mSheetContainer.getHeight());
        mMediator.setAlwaysFullWidth(alwaysFullWidth);
        mMediator.setIsLargeFormFactor(isLargeFormFactor);

        sizeAndPositionSheetInParent();

        // Listen to height changes on the root.
        mContainerLayoutChangeListener =
                (v, left, top, right, bottom, oldLeft, oldTop, oldRight, oldBottom) ->
                        onContainerLayoutChange(left, top, right, bottom, oldTop, keyboardDelegate);
        mSheetContainer.addOnLayoutChangeListener(mContainerLayoutChangeListener);

        mWindowInsetsAnimationListener =
                new WindowInsetsAnimationListener() {
                    @Override
                    public void onPrepare(WindowInsetsAnimationCompat animation) {
                        maybeCacheStateForImeAnimation(animation);
                        mMediator.onPrepareImeAnimation(animation.getTypeMask());
                        mMediator.notifyBeforeInsetAnimationStart();
                    }

                    @Override
                    public void onStart(
                            WindowInsetsAnimationCompat animation,
                            WindowInsetsAnimationCompat.BoundsCompat bounds) {
                        onInsetChanged();
                        if (!BottomSheetFeatureMap.sBottomSheetSmoothKeyboardTransition
                                .isEnabled()) {
                            mMediator.resetImeTransition();
                            return;
                        }
                        mMediator.onStartImeAnimation(
                                animation,
                                bounds,
                                mInsetObserver.getLastRawWindowInsets(),
                                mInsetObserver.isKeyboardInOverlayMode());
                    }

                    @Override
                    public void onProgress(
                            WindowInsetsCompat insets, List<WindowInsetsAnimationCompat> list) {
                        if (!mMediator.isImeTransitionActive()) {
                            onInsetChanged();
                            return;
                        }
                        boolean hasNonImeAnimation = hasNonImeAnimation(list);
                        if (hasNonImeAnimation) {
                            onInsetChanged();
                        }
                        if (mMediator.onProgressImeAnimation(
                                insets, list, mInsetObserver.getLastRawWindowInsets())) {
                            if (!hasNonImeAnimation) {
                                updateViewport();
                            }
                            return;
                        }
                        if (!hasNonImeAnimation) {
                            onInsetChanged();
                        }
                    }

                    @Override
                    public void onEnd(WindowInsetsAnimationCompat animation) {
                        mMediator.onEndImeAnimation(animation);
                        onInsetChanged();
                        mMediator.notifyInsetAnimationEnd();
                    }
                };
        mInsetObserver.addWindowInsetsAnimationListener(mWindowInsetsAnimationListener);
        mWindowInsetObserver =
                new WindowInsetObserver() {
                    @Override
                    public void onInsetChanged() {
                        BottomSheetCoordinator.this.onInsetChanged();
                    }
                };
        mInsetObserver.addObserver(mWindowInsetObserver);
        updateViewport();
        mPreviousVisibleViewportRect.set(mMediator.getVisibleViewportRect());

        // Listen to height changes on the toolbar.
        mMediator.setToolbarSizeChangedCallback(
                () -> {
                    if (!mMediator.isScrolling() && isRunningSettleAnimation()) return;

                    setSheetState(getSheetState(), false);
                });

        mSheetContainer.removeView(mView);
    }

    private void onInsetChanged() {
        if (getCurrentSheetContent() == null) {
            return;
        }
        invalidateContentDesiredHeight();
        updateContentContainerHeight();
        if (isSheetOpen()) {
            mMediator.setSheetTranslationY(
                    mMediator.calculateSheetTranslationY(
                            mCurrentOffsetPx, getOffsetFromBrowserControls()));
        }
        if (!mView.isLayoutRequested()) {
            mPreviousVisibleViewportRect.set(mMediator.getVisibleViewportRect());
        }
    }

    @VisibleForTesting
    @Px
    int getContentBottomPadding() {
        return mMediator.calculateContentBottomPadding();
    }

    @Px
    int getEdgeToEdgeBottomInset() {
        return mMediator.getEdgeToEdgeBottomInset();
    }

    private void onContainerLayoutChange(
            int left,
            int top,
            int right,
            int bottom,
            int oldTop,
            KeyboardVisibilityDelegate keyboardDelegate) {
        if (mIsRelayingOutContainer) return;

        // Compute the new height taking the keyboard into account.
        // TODO(mdjones): Share this logic with LocationBarLayout: crbug.com/725725.
        int previousWidth = mMediator.getSheetContainerWidth();
        int previousHeight = mMediator.getSheetContainerHeight();
        if (previousHeight > 0 && top != oldTop) {
            mMediator.resetImeTransition();
        }
        int containerWidth = right - left;
        int containerHeight = bottom - top;
        mMediator.setSheetContainerDimensions(containerWidth, containerHeight);
        if (previousWidth != containerWidth || previousHeight != containerHeight) {
            onContainerSizeChanged();
        }

        boolean insetOrHeightChanged = updateViewportAndBottomInset(previousHeight);
        if (!maybeRevertStateOnLayoutChange() && insetOrHeightChanged) {
            resettleSheetOnContainerChange(keyboardDelegate);
        }

        updateContentContainerHeight();

        // Any layout request triggered on `mView` (or its descendants) during
        // `onContainerLayoutChange()` is dropped when `mSheetContainer.layout()` clears
        // `PFLAG_FORCE_LAYOUT` right after `OnLayoutChangeListener`s run. Measure and lay out
        // `mSheetContainer` again within the same layout pass so the stale layout is never drawn.
        if (mView.getParent() == mSheetContainer && mView.isLayoutRequested()) {
            mIsRelayingOutContainer = true;
            try {
                mSheetContainer.measure(
                        MeasureSpec.makeMeasureSpec(containerWidth, MeasureSpec.EXACTLY),
                        MeasureSpec.makeMeasureSpec(containerHeight, MeasureSpec.EXACTLY));
                mSheetContainer.layout(left, top, right, bottom);
            } finally {
                mIsRelayingOutContainer = false;
            }
        }
        if (mMediator.isImeTransitionActive()) {
            mMediator.syncImeTranslationAfterLayout(mInsetObserver.getLastRawWindowInsets());
        }
    }

    private void onContainerSizeChanged() {
        maybePromoteHalfStateOnSizeChange();
        invalidateContentDesiredHeight();
        sizeAndPositionSheetInParent();
        mMediator.notifyContainerSizeChanged();
    }

    private boolean updateViewportAndBottomInset(@Px int previousHeight) {
        updateViewport();
        Rect visibleViewportRect = mMediator.getVisibleViewportRect();
        boolean viewportChanged = !mPreviousVisibleViewportRect.equals(visibleViewportRect);
        mPreviousVisibleViewportRect.set(visibleViewportRect);
        @Px int e2eBottomInset = getEdgeToEdgeBottomInset();
        boolean insetOrHeightChanged =
                previousHeight != mMediator.getSheetContainerHeight()
                        || mPreviousBottomInset != e2eBottomInset
                        || viewportChanged;
        mPreviousBottomInset = e2eBottomInset;
        if (insetOrHeightChanged) {
            invalidateContentDesiredHeight();
        }
        return insetOrHeightChanged;
    }

    private void maybePromoteHalfStateOnSizeChange() {
        if (isHalfStateEnabled()) return;

        @SheetState int currentState = getSheetState();
        if (currentState == SheetState.HALF) {
            setSheetState(SheetState.FULL, false);
        } else if (currentState == SheetState.SCROLLING
                && getTargetSheetState() == SheetState.HALF) {
            // Let the animation resume to the full height.
            mMediator.setTargetSheetState(SheetState.FULL);
        }
    }

    private void resettleSheetOnContainerChange(KeyboardVisibilityDelegate keyboardDelegate) {
        // If we are in the middle of a touch event stream (i.e. scrolling while keyboard is up)
        // don't set the sheet state. Instead allow the gesture detector to position the sheet and
        // make sure the keyboard hides.
        if (mMediator.isScrolling()) {
            keyboardDelegate.hideKeyboard(mView);
            return;
        }

        @SheetState int targetState = getTargetSheetState();
        if (targetState != SheetState.NONE) {
            cancelAnimation();
            createSettleAnimation(targetState, StateChangeReason.NONE);
            return;
        }

        endAnimations();
        setSheetState(getSheetState(), false);
    }

    /**
     * Detects keyboard being closed upon layout changes. Done lazily during layout changes instead
     * of directly in a keyboard visibility listener due since layout changes will not have been
     * processed yet in the bottom sheet.
     *
     * @return True if the sheet state was reverted to its pre-keyboard state.
     */
    private boolean maybeRevertStateOnLayoutChange() {
        assert mWindow != null;

        // If the screen height has changed, reset the cached state since it may no longer be valid.
        @Px int decorHeight = mWindow.getDecorView().getHeight();
        @SheetState
        int stateToRestore =
                mMediator.maybeRevertStateOnLayoutChange(
                        decorHeight, mPreviousScreenHeight, isKeyboardShowing());
        mPreviousScreenHeight = decorHeight;
        if (stateToRestore != SheetState.NONE) {
            setSheetState(stateToRestore, /* animate= */ false);
            return true;
        }
        return false;
    }

    private boolean isKeyboardShowing() {
        return mInsetObserver.getSupplierForKeyboardInset().get() > 0;
    }

    private void maybeCacheStateForImeAnimation(WindowInsetsAnimationCompat animation) {
        mMediator.maybeCacheStateForImeAnimation(animation.getTypeMask(), isKeyboardShowing());
    }

    private static boolean hasNonImeAnimation(List<WindowInsetsAnimationCompat> animations) {
        for (int i = 0; i < animations.size(); i++) {
            if ((animations.get(i).getTypeMask() & ~WindowInsetsCompat.Type.ime()) != 0) {
                return true;
            }
        }
        return false;
    }

    /**
     * @param ratio The current browser controls hidden ratio.
     */
    void setBrowserControlsHiddenRatio(float ratio) {
        mBrowserControlsHiddenRatio = ratio;

        if (getSheetState() == SheetState.HIDDEN) return;
        int state = isHalfStateEnabled() ? SheetState.HALF : SheetState.PEEK;
        if (getCurrentOffsetPx() > getSheetHeightForState(state)) return;

        // Updating the offset will automatically account for the browser controls.
        setSheetOffsetFromBottom(getCurrentOffsetPx(), StateChangeReason.SWIPE);
    }

    @Override
    public boolean isContentScrolledToTop() {
        BottomSheetContent content = getCurrentSheetContent();
        return content == null || content.getVerticalScrollOffset() <= 0;
    }

    @Override
    public float getCurrentOffsetPx() {
        return mCurrentOffsetPx;
    }

    @Override
    public float getMinOffsetPx() {
        return (swipeToDismissEnabled() ? getHiddenRatio() : getPeekRatio()) * getMaxSheetHeight();
    }

    @Override
    public boolean shouldDragSheet(@Nullable MotionEvent event) {
        if (event == null) {
            return false;
        }
        BottomSheetContent content = getCurrentSheetContent();
        if (content != null && content.canDragSheet(event)) {
            return true;
        }
        return mView.isEventInToolbar(event);
    }

    /**
     * @return Whether flinging down hard enough will close the sheet.
     */
    private boolean swipeToDismissEnabled() {
        return mMediator.swipeToDismissEnabled();
    }

    /**
     * @return The minimum sheet state that the user can swipe to. i.e. flinging down will either
     *     close the sheet or peek it.
     */
    @SheetState
    int getMinSwipableSheetState() {
        return mMediator.getMinSwipableSheetState();
    }

    /**
     * Get the state that the bottom sheet should open to with the provided content.
     *
     * @return The minimum opened state for the current content.
     */
    @SheetState
    int getOpeningState() {
        return mMediator.getOpeningState();
    }

    @Override
    public float getMaxOffsetPx() {
        return getFullRatio() * getMaxSheetHeight();
    }

    /**
     * Show content in the bottom sheet's content area.
     *
     * @param content The {@link BottomSheetContent} to show, or null if no content should be shown.
     */
    void showContent(final @Nullable BottomSheetContent content) {
        // If the desired content is already showing, do nothing.
        BottomSheetContent currentContent = getCurrentSheetContent();
        if (currentContent == content) return;

        // Remove this as listener from previous content layout and size changes.
        if (currentContent != null) {
            currentContent.getContentView().removeOnLayoutChangeListener(this);
        }

        if (content != null && mView.getParent() == null) {
            mSheetContainer.addView(mView);
        } else if (content == null) {
            if (mSheetContainer.getParent() == null) {
                throw new RuntimeException(
                        "Attempting to detach sheet that was not in the hierarchy!");
            }
            mSheetContainer.removeView(mView);
        }

        onSheetContentChanged(content);
    }

    /**
     * A notification that the sheet is exiting the peek state into one that shows content.
     *
     * @param reason The reason the sheet was opened, if any.
     */
    private void onSheetOpened(@StateChangeReason int reason) {
        if (!mMediator.onSheetOpened(reason)) return;
        mMediator.setSheetFocusable(true);
    }

    /**
     * A notification that the sheet has returned to the peeking state.
     *
     * @param reason The {@link StateChangeReason} that the sheet was closed, if any.
     */
    private void onSheetClosed(@StateChangeReason int reason) {
        if (!mMediator.onSheetClosed(reason)) return;
        mMediator.setSheetFocusable(false);
    }

    /** Cancels and nulls the height animation if it exists. */
    private void cancelAnimation() {
        if (mSettleAnimator == null) return;
        mSettleAnimator.cancel();
        mSettleAnimator = null;
    }

    /**
     * Resets the target state once the sheet has settled. Observers may have started a new settle
     * animation while being notified, e.g. for the next content once the sheet is hidden. Keep its
     * target state.
     */
    private void resetTargetSheetStateIfSettled() {
        if (!BottomSheetFeatureMap.sBottomSheetDeferContentSwapOnHidden.isEnabled()
                || !isRunningSettleAnimation()) {
            mMediator.setTargetSheetState(SheetState.NONE);
        }
    }

    /**
     * Creates the sheet's animation to a target state.
     *
     * @param targetState The target state.
     * @param reason The reason the sheet started animation.
     */
    private void createSettleAnimation(
            @SheetState final int targetState, @StateChangeReason final int reason) {
        mMediator.setTargetSheetState(targetState);
        mSettleAnimator =
                ValueAnimator.ofFloat(getCurrentOffsetPx(), getSheetHeightForState(targetState));
        long duration = mMediator.getSettleDuration(targetState);
        mSettleAnimator.setDuration(duration);
        mSettleAnimator.setInterpolator(Interpolators.EMPHASIZED);

        // When the animation is canceled or ends, reset the handle to null.
        mSettleAnimator.addListener(
                new CancelAwareAnimatorListener() {
                    @Override
                    public void onEnd(Animator animator) {
                        if (mIsDestroyed) return;

                        mSettleAnimator = null;
                        setInternalCurrentState(targetState, reason);
                        if (isLargeFormFactorUiEnabled()
                                && !mIsDestroyed
                                && getSheetState() == targetState) {
                            // Re-synchronize sheet offset after observers run in
                            // setInternalCurrentState, ensuring any layout or measurement
                            // adjustments made by observers (e.g. BottomSheetListViewBase or
                            // EnhancedTargetDevicePickerView) are immediately reflected in
                            // mCurrentOffsetPx and view translation.
                            setSheetOffsetFromBottom(getSheetHeightForState(targetState), reason);
                        }
                        resetTargetSheetStateIfSettled();
                    }
                });

        mSettleAnimator.addUpdateListener(
                animator -> {
                    // Cancelled animation on M seem to continue updating, block them.
                    if (animator != mSettleAnimator) return;

                    setSheetOffsetFromBottom((Float) animator.getAnimatedValue(), reason);
                });

        setInternalCurrentState(SheetState.SCROLLING, reason);
        mSettleAnimator.start();
    }

    /**
     * @return Get the height in px that the sheet is offset due to the browser controls.
     */
    private float getOffsetFromBrowserControls() {
        BottomSheetContent content = getCurrentSheetContent();
        if (content == null || !content.hideOnScroll()) return 0;

        // We only care about peek/half state.
        int state = getSheetState();

        // Returns non-zero offset for the opening animation. This keeps the animation running
        // below the bottom of the screen.
        @SheetState int targetState = getTargetSheetState();
        if (mMediator.isAlwaysFullWidth()
                && state == SheetState.SCROLLING
                && targetState == SheetState.PEEK
                && mBrowserControlsHiddenRatio == MAX_HEIGHT_RATIO) {
            state = targetState;
        }
        if (state != SheetState.PEEK && state != SheetState.HALF) return 0;
        return getSheetHeightForState(state) * mBrowserControlsHiddenRatio;
    }

    /**
     * Sets the sheet's offset relative to the bottom of the screen.
     *
     * @param offset The offset that the sheet should be.
     * @param reason The reason for the sheet offset to change to report to listeners.
     */
    void setSheetOffsetFromBottom(float offset, @StateChangeReason int reason) {
        setSheetOffsetFromBottom(offset, reason, /* reportOpenClosed= */ true);
    }

    /**
     * Sets the sheet's offset relative to the bottom of the screen.
     *
     * @param offset The offset that the sheet should be.
     * @param reason The reason for the sheet offset to change to report to listeners.
     * @param reportOpenClosed {@code true} to allow reporting the sheet opened or closed as a
     *     result of this change. {@code reason} is never used when this is {@code false}.
     */
    void setSheetOffsetFromBottom(
            float offset, @StateChangeReason int reason, boolean reportOpenClosed) {
        mCurrentOffsetPx = offset;

        boolean isSheetOpen = isSheetOpen();
        float translationY =
                mMediator.calculateSheetTranslationY(
                        mCurrentOffsetPx, getOffsetFromBrowserControls());

        updateViewport();
        if (isSheetOpen && !shouldUpdateSheetVerticalOffsetOrHeight(translationY)) {
            return;
        }

        mMediator.setSheetTranslationY(translationY);
        updateContentContainerHeight();

        if (reportOpenClosed) {
            updateSheetOpenClosedState(isSheetOpen, reason);
        }

        sendOffsetChangeEvents();
    }

    private boolean shouldUpdateSheetVerticalOffsetOrHeight(float translationY) {
        boolean translationChanged =
                !MathUtils.areFloatsEqual(translationY, mMediator.getSheetTranslationY());
        boolean heightNeedsUpdate =
                isFullHeightResizeContent()
                        && mMediator.getContainerHeight() != getResizingContentContainerHeight();
        return translationChanged || heightNeedsUpdate;
    }

    private void updateSheetOpenClosedState(boolean isSheetOpen, @StateChangeReason int reason) {
        @SheetState int targetState = getTargetSheetState();
        @SheetState int minOpenableState = getMinOpenableState(isSheetOpen, targetState);
        float minScrollableHeight = getSheetHeightForState(minOpenableState);
        boolean isAtMinHeight = MathUtils.areFloatsEqual(getCurrentOffsetPx(), minScrollableHeight);
        boolean heightLessThanPeek = getCurrentOffsetPx() < minScrollableHeight;

        if (isSheetOpen && (heightLessThanPeek || isAtMinHeight)) {
            onSheetClosed(reason);
        } else if (!isSheetOpen
                && targetState != SheetState.HIDDEN
                && getCurrentOffsetPx() > minScrollableHeight) {
            onSheetOpened(reason);
        }
    }

    private @SheetState int getMinOpenableState(boolean isSheetOpen, @SheetState int targetState) {
        // Do open/close computation based on the minimum allowed state by the sheet's content.
        // Note that when transitioning from hidden to peek, even dismissable sheets may want to
        // have a peek state.
        if (isPeekStateEnabled() && (!isSheetOpen || targetState == SheetState.PEEK)) {
            return SheetState.PEEK;
        }
        return getMinSwipableSheetState();
    }

    @Override
    public void setSheetOffset(float offset, boolean shouldAnimate) {
        cancelAnimation();
        if (getCurrentSheetContent() == null) return;

        if (shouldAnimate) {
            float velocityY = getCurrentOffsetPx() - offset;

            @SheetState int targetState = getTargetSheetState(offset, -velocityY);

            setSheetState(targetState, true, StateChangeReason.SWIPE);
        } else {
            setInternalCurrentState(SheetState.SCROLLING, StateChangeReason.SWIPE);
            setSheetOffsetFromBottom(offset, StateChangeReason.SWIPE);
        }
    }

    /** Returns the ratio of the height of the screen that the hidden state is. */
    @VisibleForTesting
    float getHiddenRatio() {
        return mMediator.getHiddenRatio();
    }

    /** Return whether the peeking state for the sheet's content is enabled. */
    boolean isPeekStateEnabled() {
        return mMediator.isPeekStateEnabled();
    }

    /** Return whether the half-height of the sheet is enabled. */
    private boolean isHalfStateEnabled() {
        return mMediator.isHalfStateEnabled();
    }

    /** Return whether the height mode for the full state is WRAP_CONTENT. */
    private boolean isFullHeightWrapContent() {
        return mMediator.isFullHeightWrapContent();
    }

    /** Return whether the height mode for the full state is RESIZE_CONTENT. */
    private boolean isFullHeightResizeContent() {
        return mMediator.isFullHeightResizeContent();
    }

    private @Px int getResizingContentContainerHeight() {
        return mMediator.calculateContentContainerHeight(
                getSheetHeightForState(SheetState.FULL), mCurrentOffsetPx, getHandlebarHeight());
    }

    /** Returns the resolved PEEK height in pixels for the current content. */
    public int getPeekHeightPx() {
        int containerHeight = mMediator.getSheetContainerHeight();
        if (containerHeight <= 0 || !isPeekStateEnabled()) return 0;

        BottomSheetContent content = getCurrentSheetContent();
        View toolbarView =
                (content == null || content.getPeekHeight() == HeightMode.DEFAULT)
                        ? getToolbarView()
                        : null;

        int toolbarHeight;
        if (toolbarView == null) {
            toolbarHeight = mDefaultPeekHeight;
        } else {
            toolbarHeight = toolbarView.getHeight();
            if (toolbarHeight == 0) {
                // If the toolbar is not laid out yet and has a fixed height layout parameter, we
                // assume that the toolbar will have this height in the future.
                ViewGroup.LayoutParams layoutParams = toolbarView.getLayoutParams();
                if (layoutParams != null) {
                    if (layoutParams.height > 0) {
                        toolbarHeight = layoutParams.height;
                    } else {
                        toolbarView.measure(
                                MeasureSpec.makeMeasureSpec(
                                        getMaxSheetWidth(), MeasureSpec.EXACTLY),
                                MeasureSpec.makeMeasureSpec(
                                        getMaxSheetHeight(), MeasureSpec.AT_MOST));
                        toolbarHeight = toolbarView.getMeasuredHeight();
                    }
                }
            }
        }

        return mMediator.getPeekHeight(toolbarHeight, getHandlebarHeight());
    }

    /** Returns the ratio of the maximum sheet height that the peeking state is. */
    public float getPeekRatio() {
        if (getMaxSheetHeight() <= 0) return 0;
        return mMediator.getPeekRatio(getPeekHeightPx());
    }

    private @Nullable View getToolbarView() {
        BottomSheetContent content = getCurrentSheetContent();
        return content != null ? content.getToolbarView() : null;
    }

    /**
     * @return The ratio of the height of the screen that the half expanded state is.
     */
    @VisibleForTesting
    float getHalfRatio() {
        return mMediator.getHalfRatio();
    }

    /**
     * @return The ratio of the height of the screen that the fully expanded state is.
     */
    @VisibleForTesting
    float getFullRatio() {
        BottomSheetContent content = getCurrentSheetContent();
        if (mMediator.getSheetContainerHeight() <= 0 || content == null) return 0;

        float customFullRatio = content.getFullHeightRatio();
        assert customFullRatio != HeightMode.DISABLED : "The full height cannot be DISABLED.";

        if (isFullHeightWrapContent()) {
            ensureContentDesiredHeightIsComputed();
            int maxSheetHeight = getMaxSheetHeight();
            return Math.min(maxSheetHeight, mContentDesiredHeight) / maxSheetHeight;
        } else if (isFullHeightResizeContent()) {
            float maxRatioCap = content.getMaxResizeContentHeightRatio();
            if (maxRatioCap <= 0.0f || maxRatioCap > MAX_HEIGHT_RATIO) {
                return MAX_HEIGHT_RATIO;
            }
            return maxRatioCap;
        }

        // If the customFullRatio is RESIZE_CONTENT, but half height is not enabled, set the full
        // ratio to 1.0f.
        return customFullRatio == HeightMode.DEFAULT || customFullRatio == HeightMode.RESIZE_CONTENT
                ? MAX_HEIGHT_RATIO
                : customFullRatio;
    }

    /**
     * @return The height of the container that the bottom sheet exists in.
     */
    public float getSheetContainerHeight() {
        return mMediator.getSheetContainerHeight();
    }

    /**
     * @return The width of the container that the bottom sheet exists in.
     */
    public float getSheetContainerWidth() {
        return mMediator.getSheetContainerWidth();
    }

    /** Return the background color of the sheet. */
    @ColorInt
    int getSheetBackgroundColor() {
        return mSheetBgColor;
    }

    /**
     * Sends notifications if the sheet is transitioning from the peeking to half expanded state and
     * from the peeking to fully expanded state. The peek to half events are only sent when the
     * sheet is between the peeking and half states.
     */
    private void sendOffsetChangeEvents() {
        float offsetWithBrowserControls = getCurrentOffsetPx() - getOffsetFromBrowserControls();

        // Do not send events for states less than the hidden state unless 0 has not been sent.
        if (offsetWithBrowserControls <= getSheetHeightForState(SheetState.HIDDEN)
                && mLastOffsetRatioSent <= 0) {
            return;
        }

        int containerHeight = mMediator.getSheetContainerHeight();
        float screenRatio =
                containerHeight > 0 ? offsetWithBrowserControls / (float) containerHeight : 0;

        // This ratio is relative to the peek and full positions of the sheet.
        float maxHiddenFullRatio = getFullRatio() - getHiddenRatio();
        float hiddenFullRatio =
                maxHiddenFullRatio == 0
                        ? 0
                        : MathUtils.clamp(
                                (screenRatio - getHiddenRatio()) / maxHiddenFullRatio, 0, 1);

        if (offsetWithBrowserControls < getSheetHeightForState(SheetState.HIDDEN)) {
            mLastOffsetRatioSent = 0;
        } else {
            mLastOffsetRatioSent =
                    MathUtils.areFloatsEqual(hiddenFullRatio, 0) ? 0 : hiddenFullRatio;
        }

        updateBackgroundColor();
        mMediator.notifySheetOffsetChanged(mLastOffsetRatioSent, getCurrentOffsetPx());
    }

    /**
     * @see #setSheetState(int, boolean, int)
     */
    void setSheetState(@SheetState int state, boolean animate) {
        setSheetState(state, animate, StateChangeReason.NONE);
    }

    /**
     * Moves the sheet to the provided state.
     *
     * @param state The state to move the panel to. This cannot be SheetState.SCROLLING or
     *     SheetState.NONE.
     * @param animate If true, the sheet will animate to the provided state, otherwise it will move
     *     there instantly.
     * @param reason The reason the sheet state is changing. This can be specified to indicate to
     *     observers that a more specific event has occurred, otherwise STATE_CHANGE_REASON_NONE can
     *     be used.
     */
    void setSheetState(@SheetState int state, boolean animate, @StateChangeReason int reason) {
        assert state != SheetState.NONE;

        // Setting state to SCROLLING is not a valid operation. This can happen only when
        // we're already in the scrolling state. Make it no-op.
        @SheetState int currentState = getSheetState();
        if (state == SheetState.SCROLLING) {
            // TODO(mdjones): The isRunningSettleAnimation should hold but currently doesn't.
            assert currentState == SheetState.SCROLLING; // && isRunningSettleAnimation();
            return;
        }

        if (state == SheetState.HALF && !isHalfStateEnabled()) state = SheetState.FULL;

        cancelAnimation();
        mMediator.setTargetSheetState(state);
        if (getCurrentSheetContent() != null) {
            @StringRes int resId = getAccessibilityStringIdForState(state);
            updateA11yPaneTitle(mView.getResources().getString(resId));
        }

        @SheetState int targetState = getTargetSheetState();
        if (animate
                && (state != currentState
                        || mCurrentOffsetPx != getSheetHeightForState(targetState))) {
            createSettleAnimation(state, reason);
        } else {
            setSheetOffsetFromBottom(getSheetHeightForState(state), reason);
            setInternalCurrentState(getTargetSheetState(), reason);
            resetTargetSheetStateIfSettled();
        }
    }

    private @StringRes int getAccessibilityStringIdForState(@SheetState int state) {
        return mMediator.getAccessibilityStringIdForState(state);
    }

    /**
     * @return The target state that the sheet is moving to during animation. If the sheet is
     *     stationary or a target state has not been determined, SheetState.NONE will be returned.
     */
    int getTargetSheetState() {
        return mMediator.getTargetSheetState();
    }

    /**
     * @return The current state of the bottom sheet. If the sheet is animating, this will be the
     *     state the sheet is animating to.
     */
    @SheetState
    int getSheetState() {
        return mMediator.getSheetState();
    }

    /**
     * @return Whether the sheet is currently open.
     */
    boolean isSheetOpen() {
        return mMediator.isSheetOpen();
    }

    private void updateSheetLayoutMode(@SheetLayoutMode int mode) {
        mMediator.setSheetLayoutMode(mode);
        boolean isPopup = mode == SheetLayoutMode.DESKTOP_POPUP;
        mMediator.updateContainerBottomMargin();
        mMediator.updateCloseButton(isPopup, getCurrentSheetContent());
    }

    /**
     * Set the current state of the bottom sheet. This is for internal use to notify observers of
     * state change events.
     *
     * @param state The current state of the sheet.
     * @param reason The reason the state is changing if any.
     */
    @VisibleForTesting
    void setInternalCurrentState(@SheetState int state, @StateChangeReason int reason) {
        @SheetState int currentState = getSheetState();
        if (state == currentState) return;

        BottomSheetContent content = getCurrentSheetContent();
        // If we somehow got here with null content, force the sheet to close without animation.
        // See https://crbug.com/1126872 for more information.
        if (content == null && state != SheetState.HIDDEN) {
            Throwable throwable =
                    new Throwable(
                            "This is not a crash. See https://crbug.com/1126872 for details.");
            PostTask.postTask(
                    TaskTraits.BEST_EFFORT_MAY_BLOCK,
                    () -> assumeNonNull(sExceptionReporter).onResult(throwable));

            setSheetState(SheetState.HIDDEN, false);
            return;
        }

        // TODO(mdjones): This shouldn't be able to happen, but does occasionally during layout.
        //                Fix the race condition that is making this happen.
        if (state == SheetState.NONE) {
            setSheetState(getTargetSheetState(getCurrentOffsetPx(), 0), false);
            return;
        }

        mMediator.setInternalCurrentState(state);

        if (state == SheetState.HALF || state == SheetState.FULL) {
            if (isLargeFormFactorUiEnabled() || isFullHeightResizeContent()) {
                updateContentContainerHeight();
            }
        }

        // Observers can change the sheet state while being notified, which dispatches again from
        // inside this call. Only commit the state once the outermost dispatch has returned.
        mLastStateChangeReason = reason;
        mStateDispatchDepth++;
        try {
            mMediator.notifySheetStateChanged(state, reason);
        } finally {
            mStateDispatchDepth--;
        }
        if (mStateDispatchDepth == 0) {
            mMediator.notifySheetStateChangeCommitted(getSheetState(), mLastStateChangeReason);
        }
    }

    /**
     * If the animation to settle the sheet in one of its states is running.
     *
     * @return True if the animation is running.
     */
    private boolean isRunningSettleAnimation() {
        return mSettleAnimator != null;
    }

    /**
     * @return The content currently being displayed in the sheet.
     */
    @Nullable BottomSheetContent getCurrentSheetContent() {
        return mMediator.getCurrentSheetContent();
    }

    /**
     * Gets the height of the bottom sheet based on a provided state.
     *
     * @param state The state to get the height from.
     * @return The height of the sheet at the provided state.
     */
    @VisibleForTesting
    float getSheetHeightForState(@SheetState int state) {
        return getRatioForState(state) * getMaxSheetHeight();
    }

    /**
     * @return The max possible height that the sheet can be.
     */
    @Px
    int getMaxSheetHeight() {
        return mMediator.getMaxSheetHeight();
    }

    @Override
    @VisibleForTesting
    public boolean isLargeFormFactorUiEnabled() {
        return mMediator.isLargeFormFactorUiEnabled();
    }

    /** Toggles the sheet state between its open states when the handlebar is clicked. */
    public void toggleSheetState() {
        boolean isHalfStateEnabled = isHalfStateEnabled();
        // Early exit if the sheet only supports one open state (FULL).
        if (!isHalfStateEnabled && !isPeekStateEnabled()) return;

        @SheetState int currentState = getSheetState();
        if (currentState == SheetState.FULL) {
            // We know at least one other state is enabled here.
            // Go to HALF if enabled, otherwise it must be PEEK.
            setSheetState(
                    isHalfStateEnabled ? SheetState.HALF : SheetState.PEEK,
                    /* animate= */ true,
                    StateChangeReason.NONE);
        } else if (currentState == SheetState.HALF) {
            setSheetState(SheetState.FULL, /* animate= */ true, StateChangeReason.NONE);
        } else if (currentState == SheetState.PEEK) {
            setSheetState(
                    isHalfStateEnabled ? SheetState.HALF : SheetState.FULL,
                    /* animate= */ true,
                    StateChangeReason.NONE);
        }
    }

    /**
     * @return The maximum width of the bottom sheet based on its current state and container.
     */
    public int getMaxSheetWidth() {
        return mMediator.getMaxSheetWidth();
    }

    /**
     * @return Whether the sheet covers the full width of the container, or is limited to only
     *     partial width.
     */
    public boolean isFullWidth() {
        return mMediator.isFullWidth();
    }

    /** Center and size the sheet in its container. */
    private void sizeAndPositionSheetInParent() {
        mMediator.sizeAndPositionSheetInParent();
    }

    private void ensureContentDesiredHeightIsComputed() {
        if (mContentDesiredHeight != HEIGHT_UNSPECIFIED) {
            return;
        }
        BottomSheetContent content = getCurrentSheetContent();
        View contentView = assumeNonNull(content).getContentView();
        @Px int handlebarHeight = getHandlebarHeight();
        @Px int bottomPadding = getContentBottomPadding();
        @Px
        int maxContentHeight = Math.max(0, getMaxSheetHeight() - handlebarHeight - bottomPadding);
        contentView.measure(
                MeasureSpec.makeMeasureSpec(getMaxSheetWidth(), MeasureSpec.EXACTLY),
                MeasureSpec.makeMeasureSpec(maxContentHeight, MeasureSpec.AT_MOST));
        mContentDesiredHeight =
                Math.min(getMaxSheetHeight(), contentView.getMeasuredHeight() + handlebarHeight);
    }

    private int getHandlebarHeight() {
        BottomSheetContent content = getCurrentSheetContent();
        if (content == null || !content.showHandlebar()) {
            return 0;
        }
        return mView.getHandlebarMeasuredHeight(getMaxSheetWidth(), getMaxSheetHeight());
    }

    private float getRatioForState(int state) {
        switch (state) {
            case SheetState.HIDDEN:
                return getHiddenRatio();
            case SheetState.PEEK:
                return getPeekRatio();
            case SheetState.HALF:
                return getHalfRatio();
            case SheetState.FULL:
                return getFullRatio();
        }

        throw new IllegalArgumentException("Invalid state: " + state);
    }

    /**
     * Adds an observer to the bottom sheet.
     *
     * @param observer The observer to add.
     */
    void addObserver(BottomSheetObserver observer) {
        mMediator.addObserver(observer);
    }

    /**
     * Removes an observer to the bottom sheet.
     *
     * @param observer The observer to remove.
     */
    void removeObserver(BottomSheetObserver observer) {
        mMediator.removeObserver(observer);
    }

    BottomSheetMediator getMediatorForTesting() {
        return mMediator;
    }

    /**
     * Gets the target state of the sheet based on the sheet's height and velocity.
     *
     * @param sheetHeight The current height of the sheet.
     * @param yVelocity The current Y velocity of the sheet. If this value is positive, the movement
     *     is from bottom to top.
     * @return The target state of the bottom sheet.
     */
    @SheetState
    private int getTargetSheetState(float sheetHeight, float yVelocity) {
        return mMediator.getTargetSheetState(
                sheetHeight,
                yVelocity,
                getSheetHeightForState(SheetState.PEEK),
                getSheetHeightForState(SheetState.FULL));
    }

    /**
     * Forces the small screen state for testing.
     *
     * @param isSmallScreen Whether the screen should be considered small for testing.
     */
    public static void setSmallScreenForTesting(boolean isSmallScreen) {
        BottomSheetMediator.setSmallScreenForTesting(isSmallScreen); // IN-TEST
    }

    /** Returns whether the screen is considered small, disabling the half state. */
    public boolean isSmallScreen() {
        return mMediator.isSmallScreen();
    }

    /**
     * Called when the sheet content has changed, to update dependent state and notify observers.
     *
     * @param content The new sheet content, or null if the sheet has no content.
     */
    protected void onSheetContentChanged(final @Nullable BottomSheetContent content) {
        mMediator.setSheetContent(content);
        resetCachedKeyboardState();

        boolean shouldLongPressMoveSheet =
                content == null ? false : content.shouldLongPressMoveSheet();
        mMediator.setShouldLongPressMoveSheet(shouldLongPressMoveSheet);

        configureSheetAppearanceForContent(content);
        configureWrapContentLayout(content);

        updateContentContainerHeight();
        // Update the color before notify the observers, as some might read the sheet bg color.
        updateBackgroundColor();
        mPreviousVisibleViewportRect.set(mMediator.getVisibleViewportRect());
        mMediator.notifySheetContentChanged(content);
    }

    private void configureSheetAppearanceForContent(@Nullable BottomSheetContent content) {
        updateSheetLayoutMode(mMediator.resolveSheetLayoutMode());
        boolean showHandlebar = content != null && content.showHandlebar();
        mMediator.setHandlebarVisible(showHandlebar);
        sizeAndPositionSheetInParent();
    }

    private void configureWrapContentLayout(@Nullable BottomSheetContent content) {
        if (content == null || !isFullHeightWrapContent()) return;

        // Listen for layout/size changes.
        content.getContentView().addOnLayoutChangeListener(this);

        ensureContentIsWrapped(/* animate= */ true);

        // HALF state is forbidden when wrapping the content.
        if (getSheetState() == SheetState.HALF) {
            setSheetState(SheetState.FULL, /* animate= */ true);
        }
    }

    private void updateContentContainerHeight() {
        assert mWindow != null;
        updateViewport();

        mMediator.updateVerticalLayout(
                mWindow.getDecorView().getHeight(),
                getHandlebarHeight(),
                mCurrentOffsetPx,
                getFullHeightForVerticalLayoutPx(),
                getTargetOrCurrentStateHeightPx());
    }

    private float getFullHeightForVerticalLayoutPx() {
        if (!mMediator.isLargeFormFactorUiEnabled() && !mMediator.isFullHeightResizeContent()) {
            return 0f;
        }
        return getSheetHeightForState(SheetState.FULL);
    }

    private @Px int getTargetOrCurrentStateHeightPx() {
        if (!mMediator.isLargeFormFactorUiEnabled()
                || mMediator.isFullHeightResizeContent()
                || mMediator.isFullHeightWrapContent()) {
            return 0;
        }
        return (int) getSheetHeightForState(mMediator.getTargetOrCurrentState());
    }

    private void updateViewport() {
        assert mWindow != null;

        View decorView = mWindow.getDecorView();
        WindowInsetsCompat insets = mInsetObserver.getLastRawWindowInsets();
        if (insets == null) {
            decorView.getWindowVisibleDisplayFrame(mTmpDisplayFrame);
            mMediator.updateViewportFromDisplayFrame(mTmpDisplayFrame, decorView.getBottom());
            return;
        }

        mMediator.updateViewportFromWindowInsets(
                insets, decorView.getWidth(), decorView.getHeight());
    }

    /** Called when the sheet content layout changed. */
    @Override
    public void onLayoutChange(
            View v,
            int left,
            int top,
            int right,
            int bottom,
            int oldLeft,
            int oldTop,
            int oldRight,
            int oldBottom) {
        // When there is a device rotation, mContentWidth needs to be updated before the new
        // view is drawn.
        ensureContentIsWrapped(/* animate= */ true);

        // If the sheet height changes mid-animation, make sure we animate to that height.
        // TODO(330357665): This animation will look rough in most cases, we should investigate a
        //                  way to smooth this.
        int newHeight = bottom - top;
        int oldHeight = oldBottom - oldTop;
        if (isRunningSettleAnimation() && isFullHeightWrapContent() && oldHeight != newHeight) {
            @SheetState int target = getTargetSheetState();
            if (target != SheetState.NONE) {
                cancelAnimation();
                setSheetState(target, /* animate= */ true);
            }
        }
    }

    /**
     * Updates the sheet container's top margin to avoid drawing the sheet into the app header.
     *
     * @param appHeaderHeight The app header height.
     */
    void onAppHeaderHeightChanged(int appHeaderHeight) {
        assert mSheetContainer != null : "Sheet container should not be null.";
        var params = (MarginLayoutParams) mSheetContainer.getLayoutParams();
        if (params.topMargin != Math.max(mAppHeaderHeight, mTopInset)) {
            // Log to track cases where the top margin was updated by some other source.
            Log.i(
                    TAG,
                    "Current top margin="
                            + params.topMargin
                            + ", previous app header height="
                            + mAppHeaderHeight
                            + ", new app header height="
                            + appHeaderHeight
                            + ", top inset="
                            + mTopInset);
        }
        mAppHeaderHeight = appHeaderHeight;
        updateSheetContainerTopMargin();
    }

    /**
     * Updates the sheet container's top margin to avoid drawing the sheet into the status bar when
     * drawing edge-to-edge on top.
     *
     * @param topInset The top inset in px.
     */
    void onTopInsetChanged(@Px int topInset) {
        mTopInset = topInset;
        updateSheetContainerTopMargin();
    }

    private void updateSheetContainerTopMargin() {
        assert mSheetContainer != null : "Sheet container should not be null.";
        var params = (MarginLayoutParams) mSheetContainer.getLayoutParams();
        int targetTopMargin = Math.max(mAppHeaderHeight, mTopInset);
        if (targetTopMargin != params.topMargin) {
            params.topMargin = targetTopMargin;
            mSheetContainer.setLayoutParams(params);
            mMediator.resetImeTransition();
        }
    }

    @Px
    int getContainerBottomMargin() {
        return mMediator.getContainerBottomMargin();
    }

    void setBottomMargin(@Px int bottomMargin) {
        @Px int previousEdgeToEdgeBottomInset = getEdgeToEdgeBottomInset();
        mMediator.setBottomMargin(bottomMargin);
        if (getCurrentSheetContent() == null
                || getEdgeToEdgeBottomInset() == previousEdgeToEdgeBottomInset) {
            return;
        }
        // The edge-to-edge bottom inset only applies while the container has no bottom margin.
        // Apply the content padding that depends on it now, before the layout pass that resizes
        // the container. Padding changed from a layout callback during that pass would not be laid
        // out, leaving the bottom of the content clipped (crbug.com/572884371).
        updateContentContainerHeight();
    }

    void onSheetBackgroundColorOverrideChanged() {
        updateBackgroundColor();
        mMediator.notifySheetBackgroundColorOverrideChanged();
    }

    @VisibleForTesting
    void updateBackgroundColor() {
        if (getCurrentSheetContent() == null) return;
        Context context = mView.getContext();
        int colorNonModal = getNonModalBottomSheetBgColor(context);
        int colorModal = getModalBottomSheetBgColor(context);

        int newColor =
                mMediator.getBackgroundColor(
                        colorNonModal,
                        colorModal,
                        getMaxOffsetPx(),
                        getPeekRatio() * getMaxSheetHeight(),
                        getCurrentOffsetPx());
        updateSheetBgColorTint(newColor);
    }

    private void updateSheetBgColorTint(@ColorInt int newColor) {
        if (mSheetBgColor == newColor) return;
        mSheetBgColor = newColor;
        mMediator.setBackgroundColor(mSheetBgColor);
    }

    private void ensureContentIsWrapped(boolean animate) {
        invalidateContentDesiredHeight();
        @SheetState int currentState = getSheetState();
        if (currentState == SheetState.HIDDEN || currentState == SheetState.PEEK) return;

        // The SCROLLING state is used when animating the sheet height or when the user is swiping
        // the sheet. If it is the latter, we should not change the sheet height.
        if (!isRunningSettleAnimation() && currentState == SheetState.SCROLLING) return;
        setSheetState(currentState, animate);
    }

    private void invalidateContentDesiredHeight() {
        mContentDesiredHeight = HEIGHT_UNSPECIFIED;
    }

    private void updateA11yPaneTitle(CharSequence msg) {
        mMediator.setAccessibilityPaneTitle(msg);
    }

    private void resetCachedKeyboardState() {
        mMediator.resetCachedKeyboardState();
    }

    /**
     * WARNING: This destroys the state of the BottomSheet. Only use in tests and only use once.
     * Puts the sheet into a scrolling state that can't be reached in tests otherwise.
     *
     * @param sheetHeightInPx The height in px that the sheet should be "scrolled" to.
     * @param yUpwardsVelocity The sheet's upwards y velocity when reaching the scrolled height.
     * @return The state the bottom sheet would target when the scrolling ends.
     */
    @SheetState
    int forceScrollingStateForTesting(float sheetHeightInPx, float yUpwardsVelocity) {
        mMediator.setScrollingStartState(getSheetState());
        mMediator.setSheetStateForTesting(SheetState.SCROLLING);
        return getTargetSheetState(sheetHeightInPx, yUpwardsVelocity);
    }

    void setSheetContainerForTesting(ViewGroup sheetContainer) {
        mSheetContainer = sheetContainer;
        if (mSheetContainerDelegate != null) {
            mSheetContainerDelegate.setSheetContainerForTesting(sheetContainer); // IN-TEST
        }
        mMediator.setSheetContainerDimensions(
                sheetContainer.getWidth(), sheetContainer.getHeight());
    }

    void setEdgeToEdgeBottomInsetSupplierForTesting(
            Supplier<Integer> edgeToEdgeBottomInsetSupplier) {
        mMediator.setEdgeToEdgeBottomInsetSupplier(edgeToEdgeBottomInsetSupplier);
    }

    Rect getVisibleViewportRectForTesting() {
        return mMediator.getVisibleViewportRect();
    }

    /** Ends settle animations until none is left, including ones started while ending another. */
    void endAnimationsForTesting() {
        for (int i = 0; mSettleAnimator != null; i++) {
            if (i == MAX_ANIMATIONS_ENDED_FOR_TESTING) {
                throw new IllegalStateException("Settle animations keep restarting.");
            }
            endAnimations();
        }
    }

    /** Seeks the running settle animation to {@code fraction} without ending it. */
    void setSettleAnimationFractionForTesting(float fraction) {
        assumeNonNull(mSettleAnimator).setCurrentFraction(fraction);
    }

    /**
     * Get the color to use for bottom sheet that's shown on a scrim. The sheet on scrim has
     * different color based on light / dark theme, since the scrim can cause contrast issue between
     * the sheet background and the scrim behind.
     *
     * @param context The {@link Context} used to retrieve attrs, colors, and dimens.
     * @return The {@link ColorInt} for the background of a bottom sheet showing on a scrim
     */
    private static @ColorInt int getModalBottomSheetBgColor(Context context) {
        return ContextCompat.getColor(context, R.color.bottom_sheet_bg_color);
    }

    /**
     * Get the color to use for non-modal bottom sheet.
     *
     * @param context The {@link Context} used to retrieve attrs, colors, and dimens.
     * @return The {@link ColorInt} for the background of a bottom sheet showing on a scrim
     */
    private static @ColorInt int getNonModalBottomSheetBgColor(Context context) {
        return SemanticColorUtils.getColorSurface(context);
    }

    boolean hasKeyboardTokenForTesting() {
        return mMediator.hasKeyboardTokenForTesting();
    }

    @SheetState
    int getStateBeforeKeyboardShownForTesting() {
        return mMediator.getStateBeforeKeyboardShownForTesting();
    }

    /**
     * Returns the projected height of the sheet's content container in pixels for the current
     * target IME state, or 0 if no sheet content is currently shown in HALF or FULL state.
     *
     * @return The projected content container height in pixels, or 0 if unavailable.
     */
    public @Px int getProjectedContentHeightForIme() {
        if (mWindow == null) {
            return 0;
        }

        View decorView = mWindow.getDecorView();
        @Px int decorHeight = decorView.getHeight();
        if (decorHeight <= 0) return 0;

        WindowInsetsCompat insets = mInsetObserver.getLastRawWindowInsets();
        @Px
        int topInset =
                insets != null ? insets.getInsets(WindowInsetsCompat.Type.statusBars()).top : 0;
        if (mSheetContainer.isAttachedToWindow() && mSheetContainer.isLaidOut()) {
            int[] containerLoc = new int[2];
            int[] decorLoc = new int[2];
            mSheetContainer.getLocationInWindow(containerLoc);
            decorView.getLocationInWindow(decorLoc);
            topInset = Math.max(containerLoc[1] - decorLoc[1], mTopInset);
        }

        return mMediator.getProjectedContentHeightForIme(
                insets, decorHeight, topInset, mAppHeaderHeight, getHandlebarHeight());
    }
}
