// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.suggestions;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;
import android.os.Handler;
import android.os.Looper;
import android.os.Parcelable;
import android.util.AttributeSet;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.accessibility.AccessibilityEvent;

import androidx.annotation.Px;
import androidx.annotation.StringRes;
import androidx.annotation.VisibleForTesting;
import androidx.core.view.accessibility.AccessibilityNodeInfoCompat;
import androidx.recyclerview.widget.LinearLayoutManager;
import androidx.recyclerview.widget.RecyclerView;

import org.chromium.base.Callback;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TimeUtils;
import org.chromium.base.TraceEvent;
import org.chromium.base.metrics.TimingMetric;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.omnibox.OmniboxMetrics;
import org.chromium.chrome.browser.omnibox.R;
import org.chromium.chrome.browser.omnibox.styles.OmniboxResourceProvider;
import org.chromium.chrome.browser.omnibox.suggestions.SelectionController.TraversalMode;
import org.chromium.chrome.browser.omnibox.suggestions.omt_prefetch.SuggestionsOmtOverlayView;
import org.chromium.components.omnibox.OmniboxFeaturesClass;
import org.chromium.ui.base.KeyNavigationUtil;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.util.MotionEventUtils;

/** A widget for showing a list of omnibox suggestions. */
@NullMarked
public class OmniboxSuggestionsDropdown extends RecyclerView {
    /** Used to tag and cancel the Accessibility focus events. */
    private static final Object TOKEN_ACCESSIBILITY_FOCUS = new Object();

    /**
     * Used to defer the accessibility announcement for list content. This makes core difference
     * when the list is first shown up, when the interaction with the Omnibox and presence of
     * virtual keyboard may actually cause throttling of the Accessibility events.
     *
     * <p>Note that this delay aims to strike a compromise between multiple directly competing
     * components for a11y time:
     *
     * <ul>
     *   <li>UrlBar: "facebook.com",
     *   <li>Soft Keyboard: "f. foxtrot. showing us english q w e r t y", and
     *   <li>Omnibox Suggestions: "15 suggested items in list below".
     * </ul>
     *
     * The Suggestions list can be announced after a slight pause, as it's best that it's announced
     * last.
     */
    private static final long LIST_COMPOSITION_ACCESSIBILITY_ANNOUNCEMENT_DELAY_MS = 1500;

    private final SuggestionLayoutScrollListener mLayoutScrollListener;
    private final RecyclerViewSelectionController mSelectionController;
    private final Handler mHandler;
    private final OmniboxViewHolderFactory mViewHolderFactory;
    private final PreWarmingRecycledViewPool mRecycledViewPool;
    private final HeaderDecoration mHeaderDecoration;

    private @Nullable SuggestionsOmtOverlayView mOmtOverlayView;
    private @Nullable OmniboxSuggestionsDropdownAdapter mAdapter;
    private @Nullable GestureObserver mGestureObserver;
    private @Nullable NavigationListener mNavigationListener;
    private @Nullable OmniboxResourceProvider mResourceProvider;
    private float mChildVerticalTranslation;
    private float mChildAlpha = 1.0f;

    private @Px int mBaseBottomPadding;
    private @Px int mBaseTopPadding;
    private @TraversalMode int mSelectionMode;

    /**
     * Interface that will receive notifications when the user is interacting with an item on the
     * Suggestions list.
     */
    public interface GestureObserver {
        /**
         * Notify that the user is interacting with an item on the Suggestions list.
         *
         * @param isGestureUp Whether user pressed (false) or depressed (true) the element on the
         *     list.
         * @param timestamp The timestamp associated with the event.
         */
        void onGesture(boolean isGestureUp, long timestamp);
    }

    /**
     * Interface that will receive notifications when the user navigates the Suggestions list using
     * tab or arrow keys.
     */
    public interface NavigationListener {
        /**
         * Called when the suggestion list navigation state changes.
         *
         * @param isParkedAtSentinel Whether the keyboard selection is parked at the sentinel.
         */
        void onNavigationStateChange(boolean isParkedAtSentinel);
    }

    /** Scroll manager that propagates scroll event notification to registered observers. */
    @VisibleForTesting
    /* package */ static class SuggestionLayoutScrollListener extends LinearLayoutManager {
        private final Runnable mScrollToTopRunnable = this::scrollToTopIfNeeded;
        private boolean mIsScrolledToTop;
        private boolean mCurrentGestureAffectedKeyboardState;
        private boolean mHasPendingNonZeroScroll;
        private @Nullable RecyclerView mAttachedRecyclerView;
        private @Nullable Runnable mSuggestionDropdownScrollListener;
        private @Nullable Runnable mSuggestionDropdownOverscrolledToTopListener;
        private @Nullable Callback<Integer> mScrollOffsetListener;

        // TODO(https://crbug.com/568621837): Extract SuggestionLayoutScrollListener out of
        // OmniboxSuggestionsDropdown into its own top-level file.
        public SuggestionLayoutScrollListener(Context context) {
            super(context);
            mIsScrolledToTop = true;
        }

        @Override
        public void onInitializeAccessibilityNodeInfoForItem(
                RecyclerView.Recycler recycler,
                RecyclerView.State state,
                View host,
                AccessibilityNodeInfoCompat info) {
            super.onInitializeAccessibilityNodeInfoForItem(recycler, state, host, info);
            // Suppress the default "X of Y" announcement for the entire list for TalkBack to
            // avoid verbosity. Announcement of position within its group is already provided.
            info.setCollectionItemInfo(null);
        }

        @Override
        @VisibleForTesting
        public void onLayoutChildren(RecyclerView.Recycler recycler, RecyclerView.State state) {
            if (OmniboxFeaturesClass.ResetSuggestionsScroll.isEnabled()) {
                scrollToPositionWithOffset(0, 0);
            }
            super.onLayoutChildren(recycler, state);
        }

        @Override
        public void onLayoutCompleted(RecyclerView.State state) {
            super.onLayoutCompleted(state);
            mHasPendingNonZeroScroll = false;
        }

        @Override
        public void onRestoreInstanceState(@Nullable Parcelable state) {
            if (state != null) {
                mHasPendingNonZeroScroll = true;
            }
            super.onRestoreInstanceState(state);
        }

        void setAttachedRecyclerView(@Nullable RecyclerView recyclerView) {
            if (mAttachedRecyclerView != null && mAttachedRecyclerView != recyclerView) {
                mAttachedRecyclerView.removeCallbacks(mScrollToTopRunnable);
            }
            mAttachedRecyclerView = recyclerView;
        }

        @Override
        public void scrollToPosition(int position) {
            mHasPendingNonZeroScroll = position != 0;
            super.scrollToPosition(position);
        }

        @Override
        public void scrollToPositionWithOffset(int position, int offset) {
            mHasPendingNonZeroScroll = position != 0 || offset != 0;
            super.scrollToPositionWithOffset(position, offset);
        }

        private boolean isAlreadyAtTop() {
            if (mHasPendingNonZeroScroll
                    || isSmoothScrolling()
                    || getChildCount() == 0
                    || mAttachedRecyclerView == null
                    || mAttachedRecyclerView.hasPendingAdapterUpdates()) {
                return false;
            }
            View firstChild = getChildAt(0);
            if (firstChild == null || getPosition(firstChild) != 0) return false;
            int topMargin = ((RecyclerView.LayoutParams) firstChild.getLayoutParams()).topMargin;
            return getDecoratedTop(firstChild) - topMargin == getPaddingTop();
        }

        void scrollToTopIfNeeded() {
            if (isAlreadyAtTop()) return;
            scrollToPositionWithOffset(0, 0);
        }

        @Override
        public int scrollVerticallyBy(
                int requestedDeltaY, RecyclerView.Recycler recycler, RecyclerView.State state) {
            int resultingDeltaY = super.scrollVerticallyBy(requestedDeltaY, recycler, state);
            if (mScrollOffsetListener != null) {
                mScrollOffsetListener.onResult(computeVerticalScrollOffset(state));
            }
            return updateKeyboardVisibilityAndScroll(resultingDeltaY, requestedDeltaY);
        }

        /**
         * Respond to scroll event.
         *
         * <ul>
         *   <li>Upon scroll down from the top, if the distance scrolled is same as distance
         *       requested (= the list has enough content to respond to the request), hide the
         *       keyboard and suppress the scroll action by reporting 0 as the resulting scroll
         *       distance.
         *   <li>Upon scroll up to the top, if the distance scrolled is shorter than the distance
         *       requested (= the list has reached the top), show the keyboard.
         *   <li>In all other cases, take no action.
         * </ul>
         *
         * <p>The code reports 0 if and only if the keyboard state transitions from "shown" to
         * "hidden".
         *
         * <p>The logic remembers the last requested keyboard state, so that the keyboard is not
         * repeatedly called up or requested to be hidden.
         *
         * @param resultingDeltaY The scroll distance by which the LayoutManager intends to scroll.
         *     Negative values indicate scroll up, positive values indicate scroll down.
         * @param requestedDeltaY The scroll distance requested by the user via gesture. Negative
         *     values indicate scroll up, positive values indicate scroll down.
         * @return Value of resultingDeltaY, if scroll is permitted, or 0 when it is suppressed.
         */
        @VisibleForTesting
        /* package */ int updateKeyboardVisibilityAndScroll(
                int resultingDeltaY, int requestedDeltaY) {
            // Change keyboard visibility only once per gesture.
            // This helps in situations where the user interacts with the horizontal carousel (e.g.
            // the Most Visited Sites), where a horizontal finger swipe could result in a series of
            // keyboard show/hide events.
            if (mCurrentGestureAffectedKeyboardState) return resultingDeltaY;

            // If the effective scroll distance is:
            // - same as the desired one, we have enough content to scroll in a given direction
            //   (negative values = up, positive values = down).
            // - if resultingDeltaY is smaller than requestedDeltaY, we have reached the bottom of
            //   the list. This can occur only if both values are greater than or equal to 0:
            //   having reached the bottom of the list, the scroll request cannot be satisfied and
            //   the resultingDeltaY is clamped.
            // - if resultingDeltaY is greater than requestedDeltaY, we have reached the top of the
            //   list. This can occur only if both values are less than or equal to zero:
            //   having reached the top of the list, the scroll request cannot be satisfied and
            //   the resultingDeltaY is clamped.
            //
            // When resultingDeltaY is less than requestedDeltaY we know we have reached the bottom
            // of the list and weren't able to satisfy the requested scroll distance.
            // This could happen in one of two cases:
            // 1. the list was previously scrolled down (and we have already toggled keyboard
            //    visibility), or
            // 2. the list is too short, and almost entirely fits on the screen, leaving at most
            //    just a few pixels of content hiding under the keyboard.
            // Note that the list may extend below the keyboard and still be non-scrollable:
            // http://crbug.com/40071508

            // Otherwise decide whether keyboard should be shown or not.
            // We want to call keyboard up only when we know we reached the top of the list.
            // Note: the condition below evaluates `true` only if the scroll direction is "up",
            // meaning values are <= 0, meaning all three conditions are true:
            // - resultingDeltaY <= 0
            // - requestedDeltaY <= 0
            // - Math.abs(resultingDeltaY) < Math.abs(requestedDeltaY)
            boolean newIsScrolledToTop = resultingDeltaY > requestedDeltaY;

            if (mIsScrolledToTop == newIsScrolledToTop) return resultingDeltaY;
            mIsScrolledToTop = newIsScrolledToTop;
            mCurrentGestureAffectedKeyboardState = true;

            if (mIsScrolledToTop) {
                if (mSuggestionDropdownOverscrolledToTopListener != null) {
                    mSuggestionDropdownOverscrolledToTopListener.run();
                }
            } else {
                if (mSuggestionDropdownScrollListener != null) {
                    mSuggestionDropdownScrollListener.run();
                }
                return 0;
            }
            return resultingDeltaY;
        }

        @Override
        public LayoutParams generateDefaultLayoutParams() {
            RecyclerView.LayoutParams params = super.generateDefaultLayoutParams();
            params.width = RecyclerView.LayoutParams.MATCH_PARENT;
            return params;
        }

        /**
         * Reset the internal scroll tracker. This needs to be called either when the
         * SuggestionsDropdown is hidden or shown again to reflect either the end of the current or
         * beginning of the next interaction session.
         */
        @VisibleForTesting
        /* package */ void resetScrollState() {
            mIsScrolledToTop = true;
            mCurrentGestureAffectedKeyboardState = false;
            updateVisualScrollState();
        }

        void updateVisualScrollState() {
            if (!mIsScrolledToTop || mAttachedRecyclerView == null || isAlreadyAtTop()) return;
            postOnAnimation(mScrollToTopRunnable);
        }

        /**
         * Reset internal state, preparing to handle a new gesture. Note: currently invoked both
         * when a gesture begins and ends.
         */
        /* package */ void onNewGesture() {
            mCurrentGestureAffectedKeyboardState = false;
        }

        /**
         * @param listener A listener will be invoked whenever the User scrolls the list.
         */
        public void setSuggestionDropdownScrollListener(Runnable listener) {
            mSuggestionDropdownScrollListener = listener;
        }

        /**
         * @param listener A listener will be invoked whenever the User scrolls the list to the top.
         */
        public void setSuggestionDropdownOverscrolledToTopListener(Runnable listener) {
            mSuggestionDropdownOverscrolledToTopListener = listener;
        }

        /**
         * @param listener A listener invoked with the computed vertical scroll offset whenever the
         *     list scrolls vertically.
         */
        public void setScrollOffsetListener(Callback<Integer> listener) {
            mScrollOffsetListener = listener;
        }
    }

    /**
     * Constructs a new list designed for containing omnibox suggestions.
     *
     * @param context Context used for contained views.
     * @param attrs Attribute set from layout inflation.
     */
    public OmniboxSuggestionsDropdown(Context context, AttributeSet attrs) {
        this(context, attrs, new SuggestionLayoutScrollListener(context));
    }

    @VisibleForTesting
    OmniboxSuggestionsDropdown(
            Context context,
            AttributeSet attrs,
            SuggestionLayoutScrollListener suggestionLayoutScrollListener) {
        super(context, attrs, android.R.attr.dropDownListViewStyle);

        try (TimingMetric metric = OmniboxMetrics.recordSuggestionsDropdownInflationThreadTime();
                TimingMetric metric2 = OmniboxMetrics.recordSuggestionsDropdownInflationWallTime();
                TraceEvent tracing = TraceEvent.scoped("OmniboxSuggestionsDropdown.Constructor")) {
            OmniboxMetrics.recordSuggestionsDropdownInflationThreadMatchesExpectedThread(
                    !ThreadUtils.runningOnUiThread());
            mHandler = new Handler(Looper.getMainLooper());

            setFocusable(/* focusable= */ true);
            setFocusableInTouchMode(/* focusable= */ true);
            setId(R.id.omnibox_suggestions_dropdown);

            // By default RecyclerViews come with item animators.
            setItemAnimator(null);
            addItemDecoration(new SuggestionHorizontalDivider(context));

            addItemDecoration(new GroupSeparatorDecoration(context));
            mHeaderDecoration = new HeaderDecoration(context);
            addItemDecoration(mHeaderDecoration);

            mLayoutScrollListener = suggestionLayoutScrollListener;
            mLayoutScrollListener.setAttachedRecyclerView(this);
            setLayoutManager(mLayoutScrollListener);

            mSelectionMode = TraversalMode.WRAPPING_WITH_SENTINEL;
            mSelectionController =
                    new RecyclerViewSelectionController(mLayoutScrollListener, mSelectionMode);
            addOnChildAttachStateChangeListener(mSelectionController);

            // Disable the scrollbar since it causes the hover events happening near the
            // scrollbar not dispatched to the underlying views.
            setVerticalScrollBarEnabled(/* verticalScrollBarEnabled= */ false);

            mViewHolderFactory = new OmniboxViewHolderFactory();
            mRecycledViewPool = new PreWarmingRecycledViewPool(mViewHolderFactory, context);
        }
    }

    /**
     * Sets the resource provider. This is primarily called during binding which occurs on the UI
     * thread post inflation.
     *
     * @param resourceProvider Provider for omnibox resources.
     */
    public void setResourceProvider(OmniboxResourceProvider resourceProvider) {
        if (mResourceProvider == resourceProvider || resourceProvider == null) return;
        mResourceProvider = resourceProvider;
        mHeaderDecoration.setHeaderStartPadding(mResourceProvider.getHeaderStartPadding());
    }

    /** Updates the dropdown visuals to reflect the resource provider's color scheme. */
    public void updateVisualsForState() {
        assert mResourceProvider != null;
        mHeaderDecoration.setIsIncognito(mResourceProvider.isIncognito());
    }

    /**
     * Initializes the suggestion list with the data model list.
     *
     * @param listItems The list of suggestion items to be displayed.
     */
    public void setModelList(ModelList listItems) {
        setAdapter(new OmniboxSuggestionsDropdownAdapter(listItems, mViewHolderFactory));

        // Set the recycled view pool AFTER the adapter is set. Otherwise,
        // RecyclerView.setAdapter() will clear the pre-warmed pool.
        setRecycledViewPool(mRecycledViewPool);
    }

    @Override
    protected void onSizeChanged(int w, int h, int oldW, int oldH) {
        mLayoutScrollListener.updateVisualScrollState();
    }

    @Override
    protected void onVisibilityChanged(View changedView, int visibility) {
        super.onVisibilityChanged(changedView, visibility);
        if (mOmtOverlayView != null) {
            // onVisibilityChanged is dispatched by the Android framework whenever this dropdown's
            // visibility changes (via setVisibility) or whenever any ancestor container's
            // visibility changes (e.g. parent container hidden/shown). Window-level visibility
            // changes do not require explicit dropdown handling because:
            // 1. Omnibox coordinator/mediator explicitly dismisses suggestions (setting dropdown
            //    visibility to GONE) when the window loses focus or the activity pauses.
            // 2. The overlay is a SurfaceView whose underlying platform surface is automatically
            //    destroyed via surfaceDestroyed() when the window is hidden, cleanly unregistering
            //    the native input receiver.
            mOmtOverlayView.updateOverlayVisualState();
        }
    }

    /** Clean up resources and remove observers installed by this class. */
    public void destroy() {
        if (mOmtOverlayView != null) {
            mOmtOverlayView.destroy();
            mOmtOverlayView = null;
        }
        mRecycledViewPool.clear();
        mLayoutScrollListener.setAttachedRecyclerView(null);
        mGestureObserver = null;
    }

    /**
     * Sets the observer for that the user is interacting with an item on the Suggestions list..
     *
     * @param observer an observer of this gesture.
     */
    public void setGestureObserver(OmniboxSuggestionsDropdown.GestureObserver observer) {
        mGestureObserver = observer;
    }

    /**
     * Sets the listener for when the user navigates the Suggestions list using tab or arrow keys.
     *
     * @param listener a listener of this navigation.
     */
    public void setNavigationListener(@Nullable NavigationListener listener) {
        mNavigationListener = listener;
    }

    /**
     * Whether the first item of the suggestions list is currently keyboard selected. False if
     * parked at the sentinel.
     */
    public boolean isFirstItemSelected() {
        return mSelectionController.getPosition() != null
                && mSelectionController.getPosition() == 0;
    }

    /**
     * Whether the last item of the suggestions list is currently keyboard selected. False if parked
     * at the sentinel.
     */
    public boolean isLastItemSelected() {
        return mSelectionController.getPosition() != null
                && mSelectionController.getPosition() == mSelectionController.getItemCount() - 1;
    }

    /** Resets selection typically in response to changes to the list. */
    public void resetSelection() {
        mLayoutScrollListener.scrollToTopIfNeeded();
        mSelectionController.reset();
    }

    /**
     * Keyboard select the first item in the suggestions list. Returns true if this selected an
     * item, false if no item was selected.
     */
    public boolean selectFirstItem() {
        if (mSelectionController.getItemCount() == 0) return false;
        return mSelectionController.setPosition(0);
    }

    /**
     * Keyboard select the last item in the suggestions list. Returns true if this selected an item,
     * false if no item was selected.
     */
    public boolean selectLastItem() {
        if (mSelectionController.getItemCount() == 0) return false;
        return mSelectionController.setPosition(mSelectionController.getItemCount() - 1);
    }

    /**
     * Get the index of the currently keyboard-selected view, if any. Null if the sentinel is
     * currently selected.
     */
    public @Nullable Integer getSelectedIndex() {
        return mSelectionController.getPosition();
    }

    /**
     * Sets the selection mode for the dropdown selection controller.
     *
     * @param mode The selection mode to use.
     */
    public void setSelectionMode(@TraversalMode int mode) {
        mSelectionMode = mode;
        mSelectionController.setSelectionMode(mSelectionMode);
        mSelectionController.reset();
    }

    /**
     * Translates all children by {@code translation}. This translation is applied to newly-added
     * added children as well.
     */
    public void translateChildrenVertical(float translation) {
        mChildVerticalTranslation = translation;
        final int childCount = getChildCount();
        for (int i = 0; i < childCount; i++) {
            getChildAt(i).setTranslationY(translation);
        }
        invalidateItemDecorations();
    }

    /**
     * Sets the alpha of all child views. This alpha is applied to newly-added added children as
     * well.
     */
    public void setChildAlpha(float alpha) {
        mChildAlpha = alpha;
        final int childCount = getChildCount();
        for (int i = 0; i < childCount; i++) {
            getChildAt(i).setAlpha(alpha);
        }
        invalidateItemDecorations();
    }

    @Override
    public void dispatchWindowFocusChanged(boolean hasWindowFocus) {
        // When transferring a touch gesture from the background thread overlay SurfaceControl
        // to the main Chrome window via transferTouchGesture, a transient window focus loss is
        // reported on the main window.
        // Standard View.onWindowFocusChanged(false) reacts to this by clearing the pressed state
        // and cancelling pending tap runnables (prepress check), causing the first tap to be
        // dropped.
        // To prevent this cancellation, we ignore focus loss events on the dropdown subtree
        // while a touch transfer is active.
        if (!hasWindowFocus && mOmtOverlayView != null && mOmtOverlayView.isTouchTransferActive()) {
            return;
        }
        super.dispatchWindowFocusChanged(hasWindowFocus);
        if (mOmtOverlayView != null) {
            mOmtOverlayView.updateOverlayVisualState();
        }
    }

    @Override
    public void onChildAttachedToWindow(View child) {
        child.setAlpha(mChildAlpha);
        if (mChildVerticalTranslation != 0.0f) {
            child.setTranslationY(mChildVerticalTranslation);
        }
    }

    @Override
    public void onChildDetachedFromWindow(View child) {
        child.setTranslationY(0.0f);
        child.setAlpha(1.0f);
    }

    /** Resets the tracked keyboard shown state to properly respond to scroll events. */
    void resetScrollState() {
        mLayoutScrollListener.resetScrollState();
    }

    /**
     * @return The number of items in the list.
     */
    public int getDropdownItemViewCountForTest() {
        if (mAdapter == null) return 0;
        return mAdapter.getItemCount();
    }

    /**
     * @param index Position index of the rendered zero-suggest item.
     * @return The Suggestion view at specific index.
     */
    public @Nullable View getDropdownItemViewForTest(int index) {
        final LayoutManager manager = assumeNonNull(getLayoutManager());
        manager.scrollToPosition(index);
        return manager.findViewByPosition(index);
    }

    @Override
    public void setAdapter(@Nullable Adapter adapter) {
        mAdapter = (OmniboxSuggestionsDropdownAdapter) adapter;
        super.setAdapter(mAdapter);
    }

    @Override
    protected void onLayout(boolean changed, int l, int t, int r, int b) {
        try (TraceEvent tracing = TraceEvent.scoped("OmniboxSuggestionsList.Layout");
                TimingMetric metric = OmniboxMetrics.recordSuggestionListLayoutTime();
                TimingMetric metric2 = OmniboxMetrics.recordSuggestionListLayoutWallTime()) {
            super.onLayout(changed, l, t, r, b);
        }
    }

    @Override
    public boolean onKeyDown(int keyCode, KeyEvent event) {
        if (!isShown()) return false;

        View selectedView = mSelectionController.getSelectedView();
        boolean hasAdditionalModifiers = event.isAltPressed() || event.isShiftPressed();
        if (selectedView != null) {
            boolean isModifiedEnter = KeyNavigationUtil.isEnter(event) && hasAdditionalModifiers;
            if (isModifiedEnter) {
                // Fall through for modified Enter keys so that AutocompleteCoordinator can handle
                // them!
            } else if (selectedView.onKeyDown(keyCode, event)) {
                return true;
            }
        }

        if (KeyNavigationUtil.isTabNavigation(event)) {
            boolean maybeProcessed = super.onKeyDown(keyCode, event);
            if (maybeProcessed) return true;
            // Tab navigation traverses the broader LocationBar cycle rather than wrapping
            // internally within the suggestions list. Return false at list boundaries so
            // LocationBarMediator can advance focus to the next/previous LocationBar element.
            boolean ret =
                    event.isShiftPressed()
                            ? mSelectionController.selectPreviousItemWithoutWrapping()
                            : mSelectionController.selectNextItemWithoutWrapping();
            handleSelectionChange();
            return ret;
        }

        boolean isGoDownKey = KeyNavigationUtil.isGoDown(event);
        boolean isGoUpKey = KeyNavigationUtil.isGoUp(event);

        if (isGoDownKey) {
            mSelectionController.selectNextItem();
            handleSelectionChange();
            return true;
        } else if (isGoUpKey) {
            mSelectionController.selectPreviousItem();
            handleSelectionChange();
            return true;
        } else if (KeyNavigationUtil.isEnter(event)) {
            if (selectedView != null) {
                if (selectedView instanceof ActivatableSuggestionView activatableView) {
                    return activatableView.activate(event.getMetaState());
                }
                return selectedView.performClick();
            }
        }
        return super.onKeyDown(keyCode, event);
    }

    private void handleSelectionChange() {
        boolean isParked = mSelectionController.isParkedAtSentinel();
        if (isParked) {
            mLayoutScrollListener.scrollToTopIfNeeded();
        }
        if (mNavigationListener != null) {
            mNavigationListener.onNavigationStateChange(isParked);
        }
    }

    @Override
    public boolean onGenericMotionEvent(MotionEvent event) {
        // For some reason, RecyclerView.onGenericMotionEvent() always returns false even after
        // handling events. Consume mouse/trackpad events to ensure clicks and scroll do not
        // bleed through to sibling views that are obscured by the list.  crbug.com/40629803
        int action = event.getActionMasked();
        boolean shouldConsumeGenericMotionEvent =
                (MotionEventUtils.isPointerEvent(event)
                        && (action == MotionEvent.ACTION_BUTTON_PRESS
                                || action == MotionEvent.ACTION_BUTTON_RELEASE
                                || action == MotionEvent.ACTION_SCROLL));
        return super.onGenericMotionEvent(event) || shouldConsumeGenericMotionEvent;
    }

    @Override
    public boolean dispatchTouchEvent(MotionEvent ev) {
        final int eventType = ev.getActionMasked();
        if (eventType == MotionEvent.ACTION_UP || eventType == MotionEvent.ACTION_DOWN) {
            mLayoutScrollListener.onNewGesture();
            if (mGestureObserver != null) {
                mGestureObserver.onGesture(eventType == MotionEvent.ACTION_UP, ev.getEventTime());
            }
        }
        if (mOmtOverlayView != null
                && (eventType == MotionEvent.ACTION_UP || eventType == MotionEvent.ACTION_CANCEL)) {
            mOmtOverlayView.onGestureEnded();
        }
        return super.dispatchTouchEvent(ev);
    }

    public void emitWindowContentChangedAnnouncement() {
        cancelWindowContentChangedAnnouncement();

        @StringRes int announcedStringRes = R.string.accessibility_omnibox_suggested_items;

        // Note: can't use postDelayed until minSdk is 28.
        mHandler.postAtTime(
                () -> {
                    setAccessibilityLiveRegion(ACCESSIBILITY_LIVE_REGION_POLITE);
                    setContentDescription(
                            getContext()
                                    .getString(
                                            announcedStringRes,
                                            mAdapter == null ? 0 : mAdapter.getItemCount()));
                    sendAccessibilityEvent(AccessibilityEvent.TYPE_VIEW_ACCESSIBILITY_FOCUSED);
                    setAccessibilityLiveRegion(ACCESSIBILITY_LIVE_REGION_NONE);
                },
                TOKEN_ACCESSIBILITY_FOCUS,
                TimeUtils.uptimeMillis() + LIST_COMPOSITION_ACCESSIBILITY_ANNOUNCEMENT_DELAY_MS);
    }

    /* package */ void cancelWindowContentChangedAnnouncement() {
        mHandler.removeCallbacksAndMessages(TOKEN_ACCESSIBILITY_FOCUS);
    }

    @VisibleForTesting
    SuggestionLayoutScrollListener getLayoutScrollListener() {
        return mLayoutScrollListener;
    }

    @VisibleForTesting
    int getBaseBottomPadding() {
        return mBaseBottomPadding;
    }

    @VisibleForTesting
    int getBaseTopPadding() {
        return mBaseTopPadding;
    }

    /**
     * Sets the top and bottom padding for the dropdown list.
     *
     * @param topPadding Top padding in pixels.
     * @param bottomPadding Bottom padding in pixels.
     */
    public void setVerticalPadding(@Px int topPadding, @Px int bottomPadding) {
        mBaseTopPadding = topPadding;
        mBaseBottomPadding = bottomPadding;
        this.setPaddingRelative(0, mBaseTopPadding, 0, mBaseBottomPadding);
    }

    @VisibleForTesting
    @Override
    public @Nullable OmniboxSuggestionsDropdownAdapter getAdapter() {
        return mAdapter;
    }

    SelectionController getSelectionControllerForTesting() {
        return mSelectionController;
    }

    /** Sets the active OMT overlay SurfaceView instance. */
    public void setOmtOverlayView(@Nullable SuggestionsOmtOverlayView view) {
        mOmtOverlayView = view;
    }

    @Nullable SuggestionsOmtOverlayView getOmtOverlayViewForTesting() {
        return mOmtOverlayView;
    }
}
