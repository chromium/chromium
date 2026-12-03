// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.bottomsheet;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.graphics.Color;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;

import androidx.annotation.ColorInt;
import androidx.annotation.Px;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.Callback;
import org.chromium.base.DeviceInfo;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.browser_ui.desktop_windowing.AppHeaderState;
import org.chromium.components.browser_ui.desktop_windowing.DesktopWindowStateManager;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager;
import org.chromium.components.browser_ui.widget.scrim.ScrimProperties;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.util.TokenHolder;

import java.util.ArrayList;
import java.util.Iterator;
import java.util.List;
import java.util.PriorityQueue;
import java.util.function.Supplier;

/**
 * This class is responsible for managing the content shown by the {@link BottomSheetCoordinator}.
 * Features wishing to show content in the {@link BottomSheetCoordinator} UI must implement {@link
 * BottomSheetContent} and call {@link #requestShowContent(BottomSheetContent, boolean)} which will
 * return true if the content was actually shown (see full doc on method).
 */
@NullMarked
class BottomSheetControllerImpl implements ManagedBottomSheetController {
    /** The initial capacity for the priority queue handling pending content show requests. */
    private static final int INITIAL_QUEUE_CAPACITY = 1;

    /**
     * A list of observers maintained by this controller until the bottom sheet is created, at which
     * point they will be added to the bottom sheet.
     */
    private final List<BottomSheetObserver> mPendingSheetObservers;

    /** A means of accessing the ScrimManager. */
    private final Supplier<@Nullable ScrimManager> mScrimManagerSupplier;

    /** Manages suppressing and unsuppressing the bottom sheet. */
    private final SuppressionManager mSuppressionManager = new SuppressionManager();

    /** A supplier indicating whether back press should be handled by the bottom sheet. */
    private final SettableNonNullObservableSupplier<Boolean> mBackPressStateChangedSupplier =
            ObservableSuppliers.createNonNull(false);

    /**
     * A {@link BackPressHandler} to handle back press when the bottom sheet is open and/or has
     * sheet content.
     */
    private final BackPressHandler mBackPressHandler;

    /** Whether or not always use the full width of the container. */
    private final boolean mAlwaysFullWidth;

    private final Supplier<Integer> mEdgeToEdgeBottomInsetSupplier;
    private final KeyboardVisibilityDelegate mKeyboardVisibilityDelegate;
    private final @Nullable DesktopWindowStateManager mDesktopWindowStateManager;

    /**
     * An observer that observes changes to the bottom sheet content {@code
     * BottomSheetContent#mBackPressStateChangedSupplier} and updates the {@code
     * BottomSheetControllerImpl#mBackPressStateChangedSupplier}.
     */
    private final Callback<Boolean> mContentBackPressStateChangedObserver =
            contentWillHandleBackPress -> updateBackPressStateChangedSupplier();

    /** A handle to the {@link BottomSheetCoordinator} that this class controls. */
    private @MonotonicNonNull BottomSheetCoordinator mBottomSheet;

    private @Nullable BottomSheetCoordinator mBottomSheetForTesting;

    /**
     * The container that the sheet exists in. This is one layer inside of the root coordinator view
     * to support the view's shadow.
     */
    private @MonotonicNonNull ViewGroup mBottomSheetContainer;

    /** A queue for content that is waiting to be shown in the {@link BottomSheetCoordinator}. */
    private @MonotonicNonNull PriorityQueue<BottomSheetContent> mContentQueue;

    /** Whether the controller is already processing a hide request for the tab. */
    private boolean mIsProcessingHideRequest;

    /** Whether the currently processing show request is suppressing existing content. */
    private boolean mIsSuppressingCurrentContent;

    /** A runnable that initializes the bottom sheet when necessary. */
    private @Nullable Runnable mSheetInitializer;

    // TODO: Avoid the controller changing state while observers are being notified of a state
    // change, so this pending swap state isn't needed.
    /**
     * Whether the sheet was hidden and its content is replaced (and destroyed) once every observer
     * has been notified of {@link SheetState#HIDDEN}. See {@link #finishPendingContentSwap}.
     */
    private boolean mHasPendingContentSwap;

    private boolean mScrimVisible;
    private int mAppHeaderHeight;
    private @Px int mTopInset;
    private int mBottomControlsOffset;
    private boolean mIsAnchoredToBottomControls;
    private final boolean mEnableLargeFormFactorUi;

    /**
     * Build a new controller of the bottom sheet.
     *
     * @param scrimManagerSupplier A supplier of the scrimManagerSupplier that shows when the bottom
     *     sheet is opened.
     * @param window A means of accessing the screen size.
     * @param keyboardDelegate A means of hiding the keyboard.
     * @param root The view that should contain the sheet.
     * @param alwaysFullWidth Whether bottom sheet is full-width.
     * @param edgeToEdgeBottomInsetSupplier The supplier of bottom inset when e2e is on.
     * @param desktopWindowStateManager The {@link DesktopWindowStateManager} for the app header.
     * @param insetObserver The {@link InsetObserver} for inset changes.
     * @param enableLargeFormFactorUi Whether to use a different UI explicitly designed for bottom
     *     sheets when operating in a desktop or large form factor environment.
     */
    public BottomSheetControllerImpl(
            final Supplier<@Nullable ScrimManager> scrimManagerSupplier,
            Window window,
            KeyboardVisibilityDelegate keyboardDelegate,
            Supplier<ViewGroup> root,
            boolean alwaysFullWidth,
            Supplier<Integer> edgeToEdgeBottomInsetSupplier,
            @Nullable DesktopWindowStateManager desktopWindowStateManager,
            InsetObserver insetObserver,
            boolean enableLargeFormFactorUi) {
        mScrimManagerSupplier = scrimManagerSupplier;
        mPendingSheetObservers = new ArrayList<>();
        mAlwaysFullWidth = alwaysFullWidth;
        mEdgeToEdgeBottomInsetSupplier = edgeToEdgeBottomInsetSupplier;
        mKeyboardVisibilityDelegate = keyboardDelegate;
        mDesktopWindowStateManager = desktopWindowStateManager;
        if (mDesktopWindowStateManager != null) {
            mDesktopWindowStateManager.addObserver(this);
        }
        mEnableLargeFormFactorUi = enableLargeFormFactorUi;

        mSheetInitializer =
                () -> {
                    initializeSheet(window, keyboardDelegate, root, insetObserver);
                };

        mBackPressHandler =
                new BackPressHandler() {
                    @Override
                    public @BackPressResult int handleBackPress() {
                        assert mBottomSheet != null
                                && !mSuppressionManager.isSuppressed()
                                && mBottomSheet.getCurrentSheetContent() != null;
                        if (mBottomSheet
                                .getCurrentSheetContent()
                                .getBackPressStateChangedSupplier()
                                .get()) {
                            mBottomSheet.getCurrentSheetContent().onBackPressed();
                            return BackPressResult.SUCCESS;
                        }
                        int sheetState = mBottomSheet.getMinSwipableSheetState();
                        mBottomSheet.setSheetState(sheetState, true, StateChangeReason.BACK_PRESS);
                        return BackPressResult.SUCCESS;
                    }

                    @Override
                    public NonNullObservableSupplier<Boolean> getHandleBackPressChangedSupplier() {
                        return mBackPressStateChangedSupplier;
                    }
                };
    }

    // AppHeaderObserver implementation
    @Override
    public void onAppHeaderStateChanged(AppHeaderState newState) {
        int appHeaderHeight = newState.getAppHeaderHeight();
        if (appHeaderHeight == mAppHeaderHeight) return;
        mAppHeaderHeight = appHeaderHeight;
        if (mBottomSheet != null) {
            mBottomSheet.onAppHeaderHeightChanged(mAppHeaderHeight);
        }
    }

    @Override
    public void onTopInsetChanged(@Px int topInset) {
        if (topInset == mTopInset) return;
        mTopInset = topInset;
        if (mBottomSheet != null) {
            mBottomSheet.onTopInsetChanged(mTopInset);
        }
    }

    @VisibleForTesting
    boolean isLargeFormFactor() {
        return mEnableLargeFormFactorUi && DeviceInfo.isDesktop();
    }

    @Override
    public BackPressHandler getBottomSheetBackPressHandler() {
        return mBackPressHandler;
    }

    /**
     * Do the actual initialization of the bottom sheet.
     *
     * @param window A means of accessing the screen size.
     * @param keyboardDelegate A means of hiding the keyboard.
     * @param root The view that should contain the sheet.
     * @param insetObserver The {@link InsetObserver} for inset changes.
     */
    private void initializeSheet(
            Window window,
            KeyboardVisibilityDelegate keyboardDelegate,
            Supplier<ViewGroup> root,
            InsetObserver insetObserver) {
        mBottomSheetContainer = root.get();
        if (mBottomSheetContainer == null) {
            return;
        }
        mBottomSheetContainer.setVisibility(View.VISIBLE);

        if (mBottomSheetForTesting != null) {
            mBottomSheet = mBottomSheetForTesting;
        } else {
            var rootView = root.get();
            int layoutId =
                    isLargeFormFactor() ? R.layout.bottom_sheet_desktop : R.layout.bottom_sheet;
            LayoutInflater.from(rootView.getContext()).inflate(layoutId, mBottomSheetContainer);
            mBottomSheet = new BottomSheetCoordinator(rootView.findViewById(R.id.bottom_sheet));
        }

        mBottomSheet.init(
                window,
                keyboardDelegate,
                mAlwaysFullWidth,
                mEdgeToEdgeBottomInsetSupplier,
                mAppHeaderHeight,
                mBottomControlsOffset,
                insetObserver,
                isLargeFormFactor());
        if (mTopInset != 0) {
            mBottomSheet.onTopInsetChanged(mTopInset);
        }

        // Initialize the queue with a comparator that checks content priority.
        mContentQueue = new PriorityQueue<>(INITIAL_QUEUE_CAPACITY, this::comparePrecedence);

        PropertyModel scrimProperties = createScrimParams();

        mBottomSheet.addObserver(
                new BottomSheetObserver() {
                    /**
                     * Whether the scrim was shown for the last content. TODO(mdjones): We should
                     * try to make sure the content in the sheet is not nulled prior to the close
                     * event occurring; sheets that don't have a peek state make this difficult
                     * since the sheet needs to be hidden before it is closed.
                     */
                    private boolean mScrimShown;

                    @Override
                    public void onSheetOpened(@StateChangeReason int reason) {
                        // The scrim may start visible, meaning we won't get an update. Manually
                        // trigger an update to account for this possibility.
                        ScrimManager scrimManager = mScrimManagerSupplier.get();
                        assumeNonNull(scrimManager);
                        adjustBottomSheetZAxis();
                        if (!shouldShowScrim(mBottomSheet.getCurrentSheetContent())) {
                            updateBackPressStateChangedSupplier();
                            return;
                        }

                        if (isLargeFormFactor()
                                && mBottomSheet.getCurrentSheetContent() != null
                                && mBottomSheet
                                        .getCurrentSheetContent()
                                        .supportsLargeFormFactor()) {
                            scrimProperties.set(
                                    ScrimProperties.BACKGROUND_COLOR,
                                    mBottomSheet
                                            .getView()
                                            .getContext()
                                            .getColor(R.color.bottom_sheet_desktop_scrim));
                        }

                        scrimManager.showScrim(scrimProperties);
                        mScrimShown = true;
                        onScrimVisibilityChanged(true);
                        updateBackPressStateChangedSupplier();
                    }

                    @Override
                    public void onSheetClosed(@StateChangeReason int reason) {
                        // Hide the scrim if the current content doesn't have a custom scrim
                        // lifecycle.
                        if (mScrimShown) {
                            ScrimManager scrimManager = mScrimManagerSupplier.get();
                            assumeNonNull(scrimManager);
                            scrimManager.hideScrim(scrimProperties, /* animate= */ true);
                            mScrimShown = false;
                        }

                        // Reset property to default correctly for any future sheets.
                        scrimProperties.set(ScrimProperties.BACKGROUND_COLOR, null);

                        boolean deferContentSwap =
                                BottomSheetFeatureMap.sBottomSheetDeferContentSwapOnHidden
                                        .isEnabled();
                        // Try to swap contents unless the sheet's content has a custom lifecycle.
                        // A content that is hiding is being dismissed or swapped out already, and
                        // one that is queued was swapped out by requestShowContent(): don't queue
                        // those again.
                        if (mBottomSheet.getCurrentSheetContent() != null
                                && !mBottomSheet.getCurrentSheetContent().hasCustomLifecycle()
                                && (!deferContentSwap
                                        || (!mIsProcessingHideRequest
                                                && !mBottomSheet.isHiding()))) {
                            // If the sheet is closed, it is an opportunity for another content to
                            // try to take its place if it is a higher priority.
                            BottomSheetContent content = mBottomSheet.getCurrentSheetContent();
                            BottomSheetContent nextContent = mContentQueue.peek();
                            if (content != null
                                    && nextContent != null
                                    && (!deferContentSwap || !mContentQueue.contains(content))
                                    && canIncomingSupersede(content, nextContent)) {
                                if (deferContentSwap) {
                                    // Like requestShowContent() does, keep the content to come back
                                    // after the next content, unless that one discards it.
                                    if (!shouldBlockRequeueOnSwap(nextContent)) {
                                        mContentQueue.add(content);
                                    }
                                } else {
                                    mContentQueue.add(content);
                                }
                                mBottomSheet.setSheetState(SheetState.HIDDEN, true);
                            }
                        }
                        updateBackPressStateChangedSupplier();
                    }

                    @Override
                    public void onSheetStateChanged(@SheetState int state, int reason) {
                        // If hiding request is in progress, destroy the current sheet content being
                        // hidden even when it is in suppressed state. See
                        // https://crbug.com/1057966.
                        if (state != SheetState.HIDDEN
                                || (!mIsProcessingHideRequest
                                        && mSuppressionManager.isSuppressed())) {
                            return;
                        }
                        if (BottomSheetFeatureMap.sBottomSheetDeferContentSwapOnHidden
                                .isEnabled()) {
                            // Let every observer see HIDDEN for the current content before it is
                            // replaced and destroyed. See finishPendingContentSwap().
                            mHasPendingContentSwap = true;
                            updateBackPressStateChangedSupplier();
                            return;
                        }
                        if (mBottomSheet.getCurrentSheetContent() != null
                                && !mIsSuppressingCurrentContent) {
                            recordBottomSheetClosedMetric(reason);
                            mBottomSheet.getCurrentSheetContent().destroy();
                        }
                        mIsSuppressingCurrentContent = false;
                        mIsProcessingHideRequest = false;
                        showNextContent(true);
                        updateBackPressStateChangedSupplier();
                    }

                    @Override
                    public void onSheetStateChangeCommitted(
                            @SheetState int state, @StateChangeReason int reason) {
                        finishPendingContentSwap(reason);
                    }

                    @Override
                    public void onSheetContentChanged(@Nullable BottomSheetContent newContent) {
                        updateBackPressStateChangedSupplier();

                        if (newContent != null) return;

                        // If there are no more things to be shown, the container can avoid layouts.
                        mBottomSheetContainer.setVisibility(View.GONE);
                    }
                });

        // Add any of the pending observers that were added prior to the sheet being created.
        for (int i = 0; i < mPendingSheetObservers.size(); i++) {
            mBottomSheet.addObserver(mPendingSheetObservers.get(i));
        }
        mPendingSheetObservers.clear();
        mSheetInitializer = null;
    }

    /**
     * Returns whether {@code hiddenContent} was dismissed rather than kept in the priority queue or
     * suppressed for later restoration.
     */
    private boolean wasHiddenContentDismissed(@Nullable BottomSheetContent hiddenContent) {
        assert mContentQueue != null;
        return hiddenContent != null && !mContentQueue.contains(hiddenContent);
    }

    /**
     * Once every observer has been notified that the sheet was hidden, shows the next content (or
     * drops the hidden content if the sheet is suppressed), then destroys the hidden content unless
     * it was only pushed aside by higher priority content.
     *
     * @param reason The reason the sheet was hidden.
     */
    private void finishPendingContentSwap(@StateChangeReason int reason) {
        if (!mHasPendingContentSwap || mBottomSheet == null) return;
        mHasPendingContentSwap = false;
        BottomSheetContent hiddenContent = mBottomSheet.getCurrentSheetContent();
        boolean wasDismissed = wasHiddenContentDismissed(hiddenContent);
        mIsProcessingHideRequest = false;
        // Do nothing if the sheet was opened again while observers were notified.
        if (mBottomSheet.getSheetState() != SheetState.HIDDEN) {
            updateBackPressStateChangedSupplier();
            return;
        }

        if (mSuppressionManager.isSuppressed()) {
            // The sheet was suppressed while observers were notified. Drop the hidden content;
            // |undoSuppression| will show the next content.
            mSuppressionManager.onContentPermanentlyHidden(hiddenContent);
            if (hiddenContent != null) {
                hiddenContent
                        .getBackPressStateChangedSupplier()
                        .removeObserver(mContentBackPressStateChangedObserver);
                mBottomSheet.showContent(null);
                adjustBottomSheetZAxis();
            }
        } else {
            showNextContent(true);
        }
        // Destroy the hidden content after the swap, like hideContent() does, so that calls made
        // by destroy() don't act on it as the current content.
        if (hiddenContent != null && wasDismissed) {
            recordBottomSheetClosedMetric(reason);
            hiddenContent.destroy();
        }
        updateBackPressStateChangedSupplier();
    }

    @Override
    public void setBrowserControlsHiddenRatio(float ratio) {
        if (mBottomSheet != null) mBottomSheet.setBrowserControlsHiddenRatio(ratio);
    }

    @Override
    public void setBottomControlsOffset(int bottomControlsOffset) {
        if (mBottomControlsOffset == bottomControlsOffset) return;
        mBottomControlsOffset = bottomControlsOffset;
        adjustBottomSheetZAxis();
    }

    @Override
    public @Nullable ScrimManager getScrimManager() {
        return mScrimManagerSupplier.get();
    }

    @Override
    public PropertyModel createScrimParams() {
        return new PropertyModel.Builder(ScrimProperties.ALL_KEYS)
                .with(ScrimProperties.AFFECTS_STATUS_BAR, true)
                .with(ScrimProperties.ANCHOR_VIEW, assumeNonNull(mBottomSheet).getView())
                .with(ScrimProperties.CLICK_DELEGATE, this::onScrimClicked)
                .with(ScrimProperties.VISIBILITY_CALLBACK, this::onScrimVisibilityChanged)
                .build();
    }

    // Destroyable implementation.
    @Override
    public void destroy() {
        if (mHasPendingContentSwap) {
            // Torn down while observers are notified of HIDDEN. Still destroy the hidden content.
            mHasPendingContentSwap = false;
            BottomSheetContent hiddenContent = assumeNonNull(mBottomSheet).getCurrentSheetContent();
            if (hiddenContent != null && wasHiddenContentDismissed(hiddenContent)) {
                hiddenContent.destroy();
            }
        }
        if (mBottomSheet != null) mBottomSheet.destroy();
        if (mDesktopWindowStateManager != null) {
            mDesktopWindowStateManager.removeObserver(this);
        }
    }

    @Override
    public boolean handleBackPress() {
        // If suppressed (therefore invisible), users are likely to expect for Chrome
        // browser, not the bottom sheet, to react. Do not consume the event.
        if (mBottomSheet == null || mSuppressionManager.isSuppressed()) return false;

        // Give the sheet the opportunity to handle the back press itself before falling to the
        // default "close" behavior.
        if (getCurrentSheetContent() != null && getCurrentSheetContent().handleBackPress()) {
            return true;
        }

        if (!mBottomSheet.isSheetOpen()) return false;
        int sheetState = mBottomSheet.getMinSwipableSheetState();
        mBottomSheet.setSheetState(sheetState, true, StateChangeReason.BACK_PRESS);
        return true;
    }

    @Override
    public @Nullable BottomSheetContent getCurrentSheetContent() {
        return mBottomSheet == null ? null : mBottomSheet.getCurrentSheetContent();
    }

    @Override
    @SheetState
    public int getSheetState() {
        return mBottomSheet == null ? SheetState.HIDDEN : mBottomSheet.getSheetState();
    }

    @Override
    @SheetState
    public int getTargetSheetState() {
        return mBottomSheet == null ? SheetState.NONE : mBottomSheet.getTargetSheetState();
    }

    @Override
    public boolean isSheetOpen() {
        return mBottomSheet != null && mBottomSheet.isSheetOpen();
    }

    @Override
    public boolean isSheetHiding() {
        return mBottomSheet == null ? false : mBottomSheet.isHiding();
    }

    @Override
    public @Px int getCurrentOffset() {
        return mBottomSheet == null ? 0 : (int) mBottomSheet.getCurrentOffsetPx();
    }

    @Override
    public @Px int getMaxOffset() {
        return mBottomSheet != null ? (int) mBottomSheet.getMaxOffsetPx() : 0;
    }

    @Override
    public int getContainerHeight() {
        return mBottomSheet != null ? (int) mBottomSheet.getSheetContainerHeight() : 0;
    }

    @Override
    public int getCurrentPeekHeightPx() {
        return mBottomSheet != null ? mBottomSheet.getPeekHeightPx() : 0;
    }

    @Override
    public int getContainerWidth() {
        return mBottomSheet != null ? (int) mBottomSheet.getSheetContainerWidth() : 0;
    }

    @Override
    public int getMaxSheetWidth() {
        return mBottomSheet != null ? mBottomSheet.getMaxSheetWidth() : 0;
    }

    @Override
    public @Px int getMaxSheetHeight() {
        return mBottomSheet != null ? mBottomSheet.getMaxSheetHeight() : 0;
    }

    @Override
    public void addObserver(BottomSheetObserver observer) {
        if (mBottomSheet == null) {
            mPendingSheetObservers.add(observer);
            return;
        }
        mBottomSheet.addObserver(observer);
    }

    @Override
    public void removeObserver(BottomSheetObserver observer) {
        if (mBottomSheet != null) {
            mBottomSheet.removeObserver(observer);
        } else {
            mPendingSheetObservers.remove(observer);
        }
    }

    /** Handle a change in the state of the token holder responsible for the suppression tokens. */
    private void onSuppressionTokensChanged() {
        if (!mSuppressionManager.isSuppressed()) mSuppressionManager.undoSuppression();
        updateBackPressStateChangedSupplier();
    }

    @Override
    public int suppressSheet(@StateChangeReason int reason) {
        return mSuppressionManager.suppress(reason);
    }

    @Override
    public void unsuppressSheet(int token) {
        mSuppressionManager.unsuppress(token);
    }

    void setSheetStateForTesting(@SheetState int state, boolean animate) {
        assumeNonNull(mBottomSheet).setSheetState(state, animate);
    }

    void setBottomSheetForTesting(BottomSheetCoordinator bottomSheet) {
        mBottomSheetForTesting = bottomSheet;
    }

    BottomSheetCoordinator getBottomSheetForTesting() {
        return assumeNonNull(mBottomSheet);
    }

    ViewGroup getBottomSheetContainerForTesting() {
        return assumeNonNull(mBottomSheetContainer);
    }

    public void endAnimationsForTesting() {
        assumeNonNull(mBottomSheet).endAnimationsForTesting();
    }

    @VisibleForTesting
    public void forceDismissAllContent() {
        clearRequestsAndHide();

        // Handle content that has a custom lifecycle.
        hideContent(assumeNonNull(mBottomSheet).getCurrentSheetContent(), /* animate= */ true);
    }

    @Override
    public @ShowContentResult int requestShowContentWithResult(
            BottomSheetContent content, boolean animate) {
        if (content == null) {
            throw new RuntimeException("Attempting to show null content in the sheet!");
        }
        if (mBottomSheet == null) assumeNonNull(mSheetInitializer).run();
        if (mBottomSheet == null) {
            return ShowContentResult.FAILED;
        }
        assumeNonNull(mContentQueue);

        if (mHasPendingContentSwap) {
            // The sheet is between hiding one content and showing the next one. Only queue the
            // content; the pending swap shows the content with the highest precedence. The hidden
            // content isn't queued here: it is either destroyed after the swap or already queued.
            boolean isQueued = mContentQueue.contains(content);
            if (!isQueued && content != mBottomSheet.getCurrentSheetContent()) {
                mContentQueue.add(content);
                isQueued = true;
            }
            if (!isQueued) return ShowContentResult.FAILED;
            return mContentQueue.peek() == content && !mSuppressionManager.isSuppressed()
                    ? ShowContentResult.SHOWN
                    : ShowContentResult.QUEUED;
        }

        // If already showing (or queued to show) the requested content, do nothing.
        if (content == mBottomSheet.getCurrentSheetContent()) {
            return ShowContentResult.SHOWN;
        }
        if (mContentQueue.contains(content)) {
            return ShowContentResult.QUEUED;
        }

        boolean shouldSwapContent =
                mBottomSheet.getCurrentSheetContent() != null
                        && canBottomSheetSwitchContent(content);

        // Always add the content to the queue, it will be handled after the sheet closes if
        // necessary. If already hidden, |showNextContent| will handle the request.
        mContentQueue.add(content);

        // TODO(crbug.com/505050661): Remove COBROWSE condition once modes is implemented.
        if (mBottomSheet.getCurrentSheetContent() == null && !mSuppressionManager.isSuppressed()) {
            showNextContent(animate);
            return ShowContentResult.SHOWN;
        } else if (shouldSwapContent) {
            // If bottomSheet is CoBrowse we should close the previous sheet (instead of adding it
            // back to the queue). There should never be 2 bottomSheets with coBrowse as
            // TabBottomSheetManager ensures that we always close the previous coBrowse
            // bottomSheet before ever showing a new one.
            if (!shouldBlockRequeueOnSwap(content)) {
                // Prevent sheets that are already animating to a HIDDEN state from being captured
                // and resurrected.
                if (!mBottomSheet.isHiding()) {
                    mIsSuppressingCurrentContent = true;
                    mContentQueue.add(mBottomSheet.getCurrentSheetContent());
                }
            }
            if (!mSuppressionManager.isSuppressed()) {
                mBottomSheet.setSheetState(SheetState.HIDDEN, animate);
                return ShowContentResult.SHOWN;
            } else {
                // Since the sheet is already suppressed and hidden, clear the sheet's content if
                // the requested content is higher priority. The undo suppression logic will figure
                // out which content to show next.
                mBottomSheet.showContent(null);
            }
        }
        return ShowContentResult.QUEUED;
    }

    @Override
    public boolean requestShowContent(BottomSheetContent content, boolean animate) {
        return requestShowContentWithResult(content, animate) == ShowContentResult.SHOWN;
    }

    @Override
    public void hideContent(
            @Nullable BottomSheetContent content,
            boolean animate,
            @StateChangeReason int hideReason) {
        if (mBottomSheet == null) return;

        if (content != null) {
            assumeNonNull(mContentQueue).remove(content);
            // Ensure permanently hidden sheets are completely purged from the suppression cache.
            mSuppressionManager.onContentPermanentlyHidden(content);
        }

        // The hidden content is already being replaced by the pending swap.
        if (mHasPendingContentSwap && content == mBottomSheet.getCurrentSheetContent()) return;

        if (content != mBottomSheet.getCurrentSheetContent()) {
            return;
        }

        if (mIsProcessingHideRequest) return;

        // Handle showing the next content if it exists.
        if (mBottomSheet.getSheetState() == SheetState.HIDDEN) {
            BottomSheetContent contentToDestroy = mBottomSheet.getCurrentSheetContent();
            showNextContent(animate);
            if (contentToDestroy != null) {
                contentToDestroy.destroy();
            }
        } else {
            mIsProcessingHideRequest = true;
            mBottomSheet.setSheetState(SheetState.HIDDEN, animate, hideReason);
        }
    }

    @Override
    public void hideContent(@Nullable BottomSheetContent content, boolean animate) {
        hideContent(content, animate, StateChangeReason.NONE);
    }

    @Override
    public void expandSheet() {
        expandSheet(true);
    }

    @Override
    public void expandSheet(boolean animate) {
        if (mBottomSheet == null
                || mSuppressionManager.isSuppressed()
                || mBottomSheet.isHiding()
                || mHasPendingContentSwap) {
            return;
        }

        if (mBottomSheet.getCurrentSheetContent() == null) return;
        mBottomSheet.setSheetState(SheetState.HALF, animate);
    }

    @Override
    public boolean collapseSheet(boolean animate) {
        if (mBottomSheet == null
                || mSuppressionManager.isSuppressed()
                || mBottomSheet.isHiding()
                || mHasPendingContentSwap) {
            return false;
        }
        if (mBottomSheet.isSheetOpen() && mBottomSheet.isPeekStateEnabled()) {
            mBottomSheet.setSheetState(SheetState.PEEK, animate);
            return true;
        }
        return false;
    }

    /**
     * Show the next {@link BottomSheetContent} if it is available and peek the sheet. If no content
     * is available the sheet's content is set to null.
     *
     * @param animate Whether the sheet should animate opened.
     */
    private void showNextContent(boolean animate) {
        if (assumeNonNull(mBottomSheet).getSheetState() != SheetState.HIDDEN) {
            throw new RuntimeException("Showing next content before sheet is hidden!");
        }

        // Make sure the container is visible as it is set to "gone" when there is no content.
        assumeNonNull(mBottomSheetContainer).setVisibility(View.VISIBLE);

        if (assumeNonNull(mContentQueue).isEmpty()) {
            mBottomSheet.showContent(null);
            adjustBottomSheetZAxis();
            return;
        }

        BottomSheetContent nextContent = mContentQueue.poll();
        if (mBottomSheet.getCurrentSheetContent() != null) {
            mBottomSheet
                    .getCurrentSheetContent()
                    .getBackPressStateChangedSupplier()
                    .removeObserver(mContentBackPressStateChangedObserver);
        }
        if (nextContent != null) {
            mKeyboardVisibilityDelegate.hideKeyboard(mBottomSheetContainer);
            nextContent
                    .getBackPressStateChangedSupplier()
                    .addSyncObserverAndPostIfNonNull(mContentBackPressStateChangedObserver);
        }
        mBottomSheet.showContent(nextContent);
        if (nextContent != null) {
            recordBottomSheetShownMetric();
        }
        adjustBottomSheetZAxis();
        mBottomSheet.setSheetState(mBottomSheet.getOpeningState(), animate);
    }

    @Override
    public void clearRequestsAndHide() {
        if (mBottomSheet == null) return;

        List<BottomSheetContent> queuedContentsToDestroy = clearQueuedRequests();

        boolean deferContentSwap =
                BottomSheetFeatureMap.sBottomSheetDeferContentSwapOnHidden.isEnabled();
        BottomSheetContent currentContent = getCurrentSheetContent();
        if (currentContent == null || !currentContent.hasCustomLifecycle()) {
            hideContent(currentContent, /* animate= */ true);
        }
        mSuppressionManager.clearSnapshot();

        if (!deferContentSwap) return;

        for (BottomSheetContent content : queuedContentsToDestroy) {
            content.destroy();
        }
    }

    @Override
    public boolean isFullWidth() {
        return assumeNonNull(mBottomSheet).isFullWidth();
    }

    @Override
    @VisibleForTesting
    public boolean isSmallScreen() {
        return assumeNonNull(mBottomSheet).isSmallScreen();
    }

    @Override
    public boolean isAnchoredToBottomControls() {
        return mIsAnchoredToBottomControls;
    }

    @Override
    public @Px int getContainerBottomMargin() {
        return mBottomSheet != null ? mBottomSheet.getContainerBottomMargin() : 0;
    }

    @Override
    public boolean hasBottomInset() {
        Integer inset = mEdgeToEdgeBottomInsetSupplier.get();
        return inset != null && inset != 0;
    }

    @Override
    public @Px int getEdgeToEdgeBottomInset() {
        return mBottomSheet != null ? mBottomSheet.getEdgeToEdgeBottomInset() : 0;
    }

    /**
     * Projects the target sheet content container height for an incoming or dismissing IME
     * transition without mutating live sheet dimensions.
     *
     * @return Projected content container height in pixels, or 0 if unprojectable or no sheet is
     *     showing.
     */
    @Override
    public @Px int getProjectedContentHeightForIme() {
        return mBottomSheet != null ? mBottomSheet.getProjectedContentHeightForIme() : 0;
    }

    @Override
    public @Nullable Integer getSheetBackgroundColor() {
        if (mBottomSheet == null) {
            return null;
        }

        BottomSheetContent content = getCurrentSheetContent();
        if (content == null || !content.hasSolidBackgroundColor()) {
            return null;
        }

        @ColorInt int overrideColor = content.getSheetBackgroundColorOverride();
        if (overrideColor != Color.TRANSPARENT) {
            return overrideColor;
        }
        return mBottomSheet.getSheetBackgroundColor();
    }

    @Override
    public void onSheetBackgroundColorOverrideChanged() {
        if (mBottomSheet == null) {
            return;
        }

        mBottomSheet.onSheetBackgroundColorOverrideChanged();
    }

    @Override
    public boolean isLargeFormFactorUiEnabled(@Nullable BottomSheetContent content) {
        return isLargeFormFactor() && content != null && content.supportsLargeFormFactor();
    }

    private void onScrimVisibilityChanged(boolean visible) {
        if (mScrimVisible == visible) return;
        mScrimVisible = visible;
        adjustBottomSheetZAxis();
    }

    private void adjustBottomSheetZAxis() {
        if (mBottomSheet == null) return;
        assumeNonNull(mBottomSheetContainer);
        boolean shouldCover = shouldCoverBottomControls();
        mIsAnchoredToBottomControls = !shouldCover;
        mBottomSheetContainer.setZ(shouldCover ? 1.0f : 0.0f);
        mBottomSheet.setBottomMargin(shouldCover ? 0 : mBottomControlsOffset);
    }

    private boolean shouldCoverBottomControls() {
        if (mBottomSheet == null) return false;
        if (mScrimVisible && mBottomSheet.isSheetOpen()) return true;
        // Apply coverage on presentation without waiting for `isSheetOpen()`. When opening from
        // closed, `isSheetOpen()` is false during measurement and animation; covering immediately
        // prevents layout jumps on open. Dismissal clears `content`, restoring margins.
        BottomSheetContent content = mBottomSheet.getCurrentSheetContent();
        return content != null && content.coversBottomControls();
    }

    /**
     * Removes all contents from {@link #mContentQueue} that don't have a custom lifecycle.
     *
     * @return The queued contents that were removed and need to be destroyed immediately, excluding
     *     {@link #getCurrentSheetContent()} which is destroyed once it finishes hiding.
     */
    private List<BottomSheetContent> clearQueuedRequests() {
        BottomSheetContent currentContent = getCurrentSheetContent();
        List<BottomSheetContent> contentsToDestroy = new ArrayList<>();
        Iterator<BottomSheetContent> it = assumeNonNull(mContentQueue).iterator();
        while (it.hasNext()) {
            BottomSheetContent content = it.next();
            if (content.hasCustomLifecycle()) continue;
            it.remove();
            if (content != currentContent) {
                contentsToDestroy.add(content);
            }
        }
        return contentsToDestroy;
    }

    /**
     * The bottom sheet cannot change content while it is open, unless the current content returns
     * true from canSuppressInAnyState(). If the user has the bottom sheet open with content that is
     * not suppressable, they are currently engaged in a task and shouldn't be interrupted.
     *
     * @return Whether the sheet currently supports switching its content.
     */
    private boolean canBottomSheetSwitchContent(BottomSheetContent nextContent) {
        BottomSheetContent currentContent = assumeNonNull(mBottomSheet).getCurrentSheetContent();
        if (BottomSheetFeatureMap.sBottomSheetTypes.isEnabled()) {
            BottomSheetType currentType = assumeNonNull(currentContent).getSheetType();
            BottomSheetType nextType = nextContent.getSheetType();
            return nextType.canSupersede(currentType);
        }

        // Legacy fallback:
        if (nextContent.getPriority() == BottomSheetContent.ContentPriority.COBROWSE) {
            return true;
        }
        if (assumeNonNull(currentContent).canBeSuppressed(nextContent)) {
            return true;
        }
        if (nextContent.getPriority() < currentContent.getPriority()
                && !mBottomSheet.isSheetOpen()) {
            return true;
        }
        return false;
    }

    boolean hasSuppressionTokensForTesting() {
        return mSuppressionManager.isSuppressed();
    }

    /**
     * Update the supplier to hold true when the sheet is in a valid state and holds sheet content,
     * and when there are no suppression tokens, false otherwise. Content that was hidden and is
     * waiting to be replaced doesn't count.
     */
    private void updateBackPressStateChangedSupplier() {
        mBackPressStateChangedSupplier.set(
                mBottomSheet != null
                        && !mSuppressionManager.isSuppressed()
                        && !mHasPendingContentSwap
                        && mBottomSheet.getCurrentSheetContent() != null
                        && (mBottomSheet
                                        .getCurrentSheetContent()
                                        .getBackPressStateChangedSupplier()
                                        .get()
                                || mBottomSheet.isSheetOpen()));
    }

    private void recordBottomSheetShownMetric() {
        RecordHistogram.recordBooleanHistogram("Android.BottomSheet.Shown", true);
    }

    private void recordBottomSheetClosedMetric(@StateChangeReason int reason) {
        RecordHistogram.recordEnumeratedHistogram(
                "Android.BottomSheet.Closed", reason, StateChangeReason.MAX_VALUE + 1);
    }

    private void onScrimClicked() {
        if (!assumeNonNull(mBottomSheet).isSheetOpen()) return;
        mBottomSheet.setSheetState(
                mBottomSheet.getMinSwipableSheetState(), true, StateChangeReason.TAP_SCRIM);
    }

    void runSheetInitializerForTesting() {
        assumeNonNull(mSheetInitializer).run();
    }

    private int comparePrecedence(BottomSheetContent a, BottomSheetContent b) {
        if (BottomSheetFeatureMap.sBottomSheetTypes.isEnabled()) {
            BottomSheetType typeA = a.getSheetType();
            BottomSheetType typeB = b.getSheetType();
            return BottomSheetType.compare(typeA, typeB);
        }
        return Integer.compare(a.getPriority(), b.getPriority());
    }

    private boolean canIncomingSupersede(
            @Nullable BottomSheetContent current, BottomSheetContent incoming) {
        if (current == null) return true;
        if (BottomSheetFeatureMap.sBottomSheetTypes.isEnabled()) {
            BottomSheetType currentType = current.getSheetType();
            BottomSheetType incomingType = incoming.getSheetType();
            return incomingType.canSupersede(currentType);
        }
        return incoming.getPriority() < current.getPriority();
    }

    private boolean shouldBlockRequeueOnSwap(BottomSheetContent nextContent) {
        if (BottomSheetFeatureMap.sBottomSheetTypes.isEnabled()) {
            BottomSheetType type = nextContent.getSheetType();
            return type.isPersistent();
        }
        return nextContent.getPriority() == BottomSheetContent.ContentPriority.COBROWSE;
    }

    private boolean shouldShowScrim(@Nullable BottomSheetContent content) {
        return !BottomSheetUtils.isSheetNonModal(content);
    }

    private class SuppressionManager {
        private final TokenHolder mTokens =
                new TokenHolder(BottomSheetControllerImpl.this::onSuppressionTokensChanged);
        private @SheetState int mSheetStateBeforeSuppress;
        private @Nullable BottomSheetContent mContentWhenSuppressed;

        int suppress(@StateChangeReason int reason) {
            boolean hadTokens = mTokens.hasTokens();
            int token = mTokens.acquireToken();
            if (!hadTokens && mBottomSheet != null) {
                // Make sure we don't save an invalid final state (particularly "scrolling").
                mSheetStateBeforeSuppress = getTargetSheetState();
                if (mSheetStateBeforeSuppress == SheetState.NONE) {
                    mSheetStateBeforeSuppress = getSheetState();
                }

                // Prevent sheets that are already animating to a HIDDEN state from being captured
                // and resurrected.
                if (!mBottomSheet.isHiding()) {
                    mContentWhenSuppressed = getCurrentSheetContent();
                }
                mBottomSheet.setSheetState(SheetState.HIDDEN, false, reason);
            }

            return token;
        }

        void unsuppress(int token) {
            mTokens.releaseToken(token);
        }

        boolean isSuppressed() {
            return mTokens.hasTokens();
        }

        private void undoSuppression() {
            if (mBottomSheet == null) return;

            if (mHasPendingContentSwap) {
                // The hidden content must not be restored; the pending swap shows the next content.
                clearSnapshot();
                return;
            }

            if (mBottomSheet.getCurrentSheetContent() != null) {
                boolean shouldRestoreState =
                        mBottomSheet.getCurrentSheetContent().shouldRestoreStateOnUnsuppress();
                @SheetState
                int openState =
                        mContentWhenSuppressed == getCurrentSheetContent() && shouldRestoreState
                                ? mSheetStateBeforeSuppress
                                : mBottomSheet.getOpeningState();
                mBottomSheet.setSheetState(openState, true);
            } else {
                // In the event the previous content was hidden, try to show the next one.
                showNextContent(true);
            }
            clearSnapshot();
        }

        void onContentPermanentlyHidden(@Nullable BottomSheetContent content) {
            if (mContentWhenSuppressed == content) mContentWhenSuppressed = null;
        }

        void clearSnapshot() {
            mContentWhenSuppressed = null;
            mSheetStateBeforeSuppress = SheetState.NONE;
        }
    }
}
