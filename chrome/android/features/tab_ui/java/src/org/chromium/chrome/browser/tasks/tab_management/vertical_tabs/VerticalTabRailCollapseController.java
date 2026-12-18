// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management.vertical_tabs;

import org.chromium.base.Callback;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tasks.tab_management.vertical_tabs.VerticalTabListProperties.RailCollapseState;
import org.chromium.chrome.browser.ui.vertical_tabs.VerticalTabUtils;
import org.chromium.chrome.browser.ui.vertical_tabs.VerticalTabUtils.WindowWidthBoundary;
import org.chromium.ui.base.WindowAndroid;

/**
 * Controller for managing the vertical tab rail's expanded/collapsed state.
 *
 * <p>This is the single source of truth for the rail collapse state. It keeps three independent
 * inputs:
 *
 * <ul>
 *   <li>The user preference, {@link RailCollapseState#EXPANDED} or {@link
 *       RailCollapseState#COLLAPSED}, changed by {@link #toggleCollapseState()} and by manual
 *       resizes through {@link #onResizeLive(int)} and {@link #onResizeCommitted(int)}.
 *   <li>Whether the pointer is hovering the rail, fed by {@link VerticalTabRailHoverController}
 *       through {@link #setHovering(boolean)}.
 *   <li>The window width constraint, from {@link #setWindowWidthBoundary(int)}, supplied by {@link
 *       VerticalTabsSideUiCoordinator}.
 * </ul>
 *
 * <p>Everything else (the effective {@link #getEffectiveRailCollapseState()} and whether the
 * collapse button is enabled) is derived from those inputs and pushed to the view layer by {@link
 * #applyEffectiveState()}.
 *
 * <p>The user preference belongs to this window. It is loaded from shared prefs once, at
 * construction, and is written back when the user changes it and whenever this window becomes the
 * top resumed activity. Shared prefs therefore hold the preference of the last active window, which
 * a new window (e.g. one created by dragging a tab out of this window) starts with.
 *
 * <p>Applying can be deferred with {@link #setApplyDeferred(boolean)}. Inputs are still recorded
 * while deferred, so the derived state stays accurate, but it only reaches the view layer once
 * deferral ends.
 */
@NullMarked
public class VerticalTabRailCollapseController implements WindowAndroid.ActivityStateObserver {
    /**
     * Delegate that carries out a user-requested rail state change. At most one may be registered;
     * when none is, the controller applies the change itself.
     */
    interface RailStateChangeDelegate {
        /**
         * Called when the user requested a change that moves the effective rail state, or that
         * otherwise needs Side UI to be updated (e.g. turning expand-on-hover on or off, which
         * affects whether the rail can be manually resized). The delegate is responsible for
         * driving the resulting Side UI update, which ends up calling {@link
         * #applyEffectiveState()}.
         */
        void handleUserRequestedStateChange();
    }

    /**
     * Positioning rule: where rail items sit. Returns whether rail items use collapsed margins and
     * positions in the given state. True for {@link RailCollapseState#COLLAPSED} and {@link
     * RailCollapseState#EXPANDED_FOR_HOVERING}, so items keep their collapsed positions while the
     * rail is expanded for hovering. See {@link #shouldShowIconOnly} for what each item shows.
     */
    static boolean shouldUseCollapsedPositioning(@RailCollapseState int state) {
        return state == RailCollapseState.COLLAPSED
                || state == RailCollapseState.EXPANDED_FOR_HOVERING;
    }

    /**
     * Content rule: what each rail item shows. Returns whether an item shows icon-only content (no
     * title, centered icon). True when the rail is {@link RailCollapseState#COLLAPSED}, or for
     * pinned items unless the rail is {@link RailCollapseState#EXPANDED_FOR_HOVERING}. See {@link
     * #shouldUseCollapsedPositioning} for where items sit.
     */
    static boolean shouldShowIconOnly(@RailCollapseState int state, boolean isPinned) {
        return state == RailCollapseState.COLLAPSED
                || (isPinned && state != RailCollapseState.EXPANDED_FOR_HOVERING);
    }

    private final Callback<@RailCollapseState Integer> mSetRailCollapseStateCallback;
    private final Callback<Boolean> mSetCollapseButtonEnabledCallback;
    private final WindowAndroid mWindowAndroid;
    private final Profile mProfile;
    private final SettableNonNullObservableSupplier<@RailCollapseState Integer>
            mRailCollapseStateSupplier;
    private @Nullable RailStateChangeDelegate mRailStateChangeDelegate;

    // The user preference. Hovering and window width constraints never change it.
    private boolean mIsCollapsedByUser;

    // Whether the pointer is currently hovering the rail. Only expands the rail while the user
    // preference is COLLAPSED and the window is wide enough.
    private boolean mIsHoverExpanded;

    // Whether the rail is forced to collapse due to narrow window constraints or insufficient
    // available width. When true, the rail collapses and the collapse button is disabled,
    // regardless of the other inputs.
    private boolean mIsForcedCollapsed;

    // Whether applying the effective state is deferred. See setApplyDeferred().
    private boolean mIsApplyDeferred;

    // Whether applyEffectiveState() was called while deferred.
    private boolean mHasPendingApply;

    /**
     * @param setRailCollapseStateCallback Applies the effective {@link RailCollapseState} to the
     *     view layer.
     * @param setCollapseButtonEnabledCallback Applies the derived collapse button enabled state to
     *     the view layer.
     * @param windowAndroid The window hosting the rail, used to observe whether its activity is the
     *     top resumed activity.
     * @param profile The profile whose collapse state preference is used.
     */
    VerticalTabRailCollapseController(
            Callback<@RailCollapseState Integer> setRailCollapseStateCallback,
            Callback<Boolean> setCollapseButtonEnabledCallback,
            WindowAndroid windowAndroid,
            Profile profile) {
        mSetRailCollapseStateCallback = setRailCollapseStateCallback;
        mSetCollapseButtonEnabledCallback = setCollapseButtonEnabledCallback;
        mWindowAndroid = windowAndroid;
        mProfile = profile;
        mIsCollapsedByUser = VerticalTabUtils.isRailCollapsed(mProfile);
        mRailCollapseStateSupplier =
                ObservableSuppliers.createNonNull(getEffectiveRailCollapseState());
        mWindowAndroid.addActivityStateObserver(this);
    }

    /** Cleans up the registered delegate and stops observing the window. */
    void destroy() {
        mRailStateChangeDelegate = null;
        mWindowAndroid.removeActivityStateObserver(this);
    }

    /** Sets the delegate that carries out user-requested rail state changes. */
    void setRailStateChangeDelegate(@Nullable RailStateChangeDelegate delegate) {
        mRailStateChangeDelegate = delegate;
    }

    ///////////////////////////////////////////////////////////////////////////////////////////////
    // WindowAndroid.ActivityStateObserver implementation.
    ///////////////////////////////////////////////////////////////////////////////////////////////

    @Override
    public void onActivityTopResumedChanged(boolean isTopResumedActivity) {
        if (!isTopResumedActivity) return;
        // Make this window's preference the one a new window starts with.
        VerticalTabUtils.setRailCollapsed(mProfile, mIsCollapsedByUser);
    }

    ///////////////////////////////////////////////////////////////////////////////////////////////
    // Inputs.
    ///////////////////////////////////////////////////////////////////////////////////////////////

    /** Toggles the user preference between expanded and collapsed. */
    void toggleCollapseState() {
        if (isForcedCollapsed()) return;

        mIsCollapsedByUser = !mIsCollapsedByUser;
        VerticalTabUtils.setRailCollapsed(mProfile, mIsCollapsedByUser);
        RecordHistogram.recordBooleanHistogram(
                "Android.VerticalTabs.RailCollapsed", mIsCollapsedByUser);

        // An explicit toggle overrides the current hover; the rail expands on hover again only
        // after the pointer leaves and re-enters.
        mIsHoverExpanded = false;
        // When not forced collapsed, a toggle always moves the effective state.
        requestEffectiveStateChangeByUser();
    }

    /**
     * Feeds whether the pointer is hovering the rail, as tracked by {@link
     * VerticalTabRailHoverController}. Hover is recorded even while the rail cannot expand (narrow
     * window), so that a hover exit is never missed. Side UI is only updated if the effective state
     * changed.
     *
     * @param isHovering Whether the pointer is hovering the rail.
     */
    void setHovering(boolean isHovering) {
        @RailCollapseState int previousState = getEffectiveRailCollapseState();
        mIsHoverExpanded = isHovering;
        if (previousState == getEffectiveRailCollapseState()) return;
        requestEffectiveStateChangeByUser();
    }

    /**
     * Called when the user turns expand-on-hover on or off. Clears the hover, as the pointer is no
     * longer tracked when turned off, and the next hover event re-expands the rail when turned on.
     * Always requests a Side UI update, even if the effective state is unchanged, since the setting
     * changes whether the rail can be manually resized.
     */
    void onExpandOnHoverSettingChanged() {
        mIsHoverExpanded = false;
        requestEffectiveStateChangeByUser();
    }

    /**
     * Feeds the width proposed by an in-progress manual resize drag. Collapses or expands the rail
     * as soon as the drag crosses the collapse threshold, rather than holding the rail expanded
     * until the drag is released. The preference is only persisted once the drag is committed. Does
     * not apply the new state, as the resize flow drives its own Side UI update.
     *
     * @param proposedWidthDp The unclamped rail width proposed by the drag, in dp.
     */
    void onResizeLive(int proposedWidthDp) {
        setCollapsedByUserFromResize(shouldCollapseForResizeWidth(proposedWidthDp));
    }

    /**
     * Ends a manual resize, collapsing the rail if the final width is below the collapse threshold,
     * and persists the resulting preference. Does not apply the new state, as the resize flow
     * drives its own Side UI update.
     *
     * @param finalWidthDp The unclamped rail width at the end of the resize, in dp.
     * @return Whether the rail is collapsed by the resize.
     */
    boolean onResizeCommitted(int finalWidthDp) {
        boolean isCollapsed = shouldCollapseForResizeWidth(finalWidthDp);
        setCollapsedByUserFromResize(isCollapsed);
        VerticalTabUtils.setRailCollapsed(mProfile, isCollapsed);
        return isCollapsed;
    }

    private void setCollapsedByUserFromResize(boolean isCollapsed) {
        if (mIsCollapsedByUser == isCollapsed) return;
        mIsCollapsedByUser = isCollapsed;
        // A resize is an explicit request, so like a toggle it overrides the current hover.
        mIsHoverExpanded = false;
    }

    /**
     * Feeds the window width constraint. This is the only rail state input owned by {@link
     * VerticalTabsSideUiCoordinator}; the narrow-window policy, the resulting effective state and
     * the collapse button state are all derived here. Applies the new effective state if the
     * constraint changed.
     *
     * @param boundary The {@link WindowWidthBoundary} for the current window/available width.
     */
    void setWindowWidthBoundary(@WindowWidthBoundary int boundary) {
        boolean isForcedCollapsed = isForcedCollapsedForBoundary(boundary);
        if (mIsForcedCollapsed == isForcedCollapsed) return;
        mIsForcedCollapsed = isForcedCollapsed;
        applyEffectiveState();
    }

    ///////////////////////////////////////////////////////////////////////////////////////////////
    // Derived state.
    ///////////////////////////////////////////////////////////////////////////////////////////////

    /** Returns the final effective rail collapse state derived from all inputs. */
    @RailCollapseState
    int getEffectiveRailCollapseState() {
        return getEffectiveRailCollapseState(mIsForcedCollapsed);
    }

    /**
     * Returns the effective rail collapse state for a candidate {@link WindowWidthBoundary} without
     * mutating controller state.
     */
    @RailCollapseState
    int getEffectiveRailCollapseState(@WindowWidthBoundary int boundary) {
        return getEffectiveRailCollapseState(isForcedCollapsedForBoundary(boundary));
    }

    private @RailCollapseState int getEffectiveRailCollapseState(boolean isForcedCollapsed) {
        if (isForcedCollapsed) return RailCollapseState.COLLAPSED;
        if (!mIsCollapsedByUser) return RailCollapseState.EXPANDED;
        return mIsHoverExpanded
                ? RailCollapseState.EXPANDED_FOR_HOVERING
                : RailCollapseState.COLLAPSED;
    }

    private static boolean isForcedCollapsedForBoundary(@WindowWidthBoundary int boundary) {
        return boundary <= WindowWidthBoundary.FORCED_COLLAPSED;
    }

    /**
     * Returns whether the window is too narrow to host an expanded rail. While this is true the
     * rail stays collapsed regardless of the other inputs, so the collapse button is disabled and
     * the rail cannot be resized.
     */
    boolean isForcedCollapsed() {
        return mIsForcedCollapsed;
    }

    ///////////////////////////////////////////////////////////////////////////////////////////////
    // Applying and publishing.
    ///////////////////////////////////////////////////////////////////////////////////////////////

    /**
     * Sets whether applying the effective state is deferred.
     *
     * <p>While deferred, {@link #applyEffectiveState()} records that it was requested instead of
     * pushing to the view layer or publishing to {@link #getRailCollapseStateSupplier()}. Inputs
     * are still recorded, so {@link #getEffectiveRailCollapseState()} and the other derived state
     * stay accurate. This covers every apply path, including those triggered directly by an input
     * such as {@link #setWindowWidthBoundary(int)}.
     *
     * <p>This is used while the rail's View is frozen at a fixed width (e.g. during a tab drag):
     * applying a new collapse state then would lay out the rail's contents for a width the View
     * does not have. When deferral ends, the latest state is applied once if it may differ from the
     * applied one, i.e. if an apply was requested meanwhile or the effective state moved away from
     * the published one.
     *
     * @param isDeferred Whether applying the effective state should be deferred.
     */
    void setApplyDeferred(boolean isDeferred) {
        if (mIsApplyDeferred == isDeferred) return;
        mIsApplyDeferred = isDeferred;
        if (isDeferred) return;

        // Also re-sync if the effective state moved without an apply request (e.g. a user input
        // whose Side UI update was dropped). The collapse button state only depends on the forced
        // collapse input, whose changes always request an apply.
        boolean hasStateChanged =
                getEffectiveRailCollapseState() != mRailCollapseStateSupplier.get();
        if (!mHasPendingApply && !hasStateChanged) return;

        mHasPendingApply = false;
        applyEffectiveState();
    }

    /**
     * Pushes the effective rail collapse state and whether the collapse button is enabled to the
     * view layer, then publishes the state to {@link #getRailCollapseStateSupplier()}.
     *
     * <p>Only updates the rail itself, not its Side UI container. Called when Side UI sizes the
     * container for the current inputs (from {@link
     * VerticalTabsSideUiCoordinator#onSideUiSpecsChangeStarted} or {@link
     * #setWindowWidthBoundary}), or by {@link #requestEffectiveStateChangeByUser()} when no {@link
     * RailStateChangeDelegate} is registered.
     *
     * <p>While applying is deferred (see {@link #setApplyDeferred(boolean)}), this only records the
     * request, and the latest state is applied once deferral ends.
     */
    void applyEffectiveState() {
        if (mIsApplyDeferred) {
            mHasPendingApply = true;
            return;
        }

        @RailCollapseState int effectiveState = getEffectiveRailCollapseState();
        mSetRailCollapseStateCallback.onResult(effectiveState);
        mSetCollapseButtonEnabledCallback.onResult(!isForcedCollapsed());
        // Published after the view layer is updated so observers see a consistent state.
        mRailCollapseStateSupplier.set(effectiveState);
    }

    /** Returns the supplier for the applied rail collapse state. */
    NonNullObservableSupplier<@RailCollapseState Integer> getRailCollapseStateSupplier() {
        return mRailCollapseStateSupplier;
    }

    /**
     * Propagates a user-driven input change. Callers decide whether one is needed. If a delegate is
     * registered, hands it over so it can trigger the Side UI transition, which ends up applying
     * the effective state. Otherwise, falls back to applying the effective state directly.
     */
    private void requestEffectiveStateChangeByUser() {
        if (mRailStateChangeDelegate != null) {
            mRailStateChangeDelegate.handleUserRequestedStateChange();
        } else {
            applyEffectiveState();
        }
    }

    /**
     * Returns whether a manual resize to {@code widthDp} should collapse the rail, i.e. whether the
     * width is below the minimum expanded width.
     */
    private static boolean shouldCollapseForResizeWidth(int widthDp) {
        return widthDp < VerticalTabUtils.MIN_EXPANDED_WIDTH_DP;
    }

    /**
     * Returns whether the user asked for the rail to be collapsed.
     *
     * <p>Note: This is the user's intent, not necessarily the final effective state, as hovering or
     * window width constraints may temporarily override it. Use {@link
     * #getEffectiveRailCollapseState()} for the state that should be rendered.
     */
    boolean isCollapsedByUserForTesting() {
        return mIsCollapsedByUser;
    }
}
