// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management.vertical_tabs;

import android.content.SharedPreferences.OnSharedPreferenceChangeListener;
import android.view.DragEvent;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.View;

import androidx.annotation.IntDef;

import org.chromium.base.ContextUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.tasks.tab_management.vertical_tabs.VerticalTabListProperties.RailCollapseState;
import org.chromium.chrome.browser.ui.vertical_tabs.VerticalTabUtils;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.dragdrop.DragDropGlobalState;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.function.BooleanSupplier;

/**
 * Tracks the mouse pointer relative to the vertical tab rail and drives its expand-on-hover state.
 *
 * <p>Each pointer event either applies the pointer state to the rail, when the position is known,
 * or only records it, when hover events stop reaching the rail (mouse press, drag, or a window such
 * as a context menu covering the pointer). Note that collapses are held back while a context menu
 * shows and while the activity is not the top resumed one.
 */
@NullMarked
class VerticalTabRailHoverController
        implements VerticalTabRailLayout.RailEventListener, WindowAndroid.ActivityStateObserver {
    /** Where the mouse pointer is relative to the rail, as last observed from pointer events. */
    @IntDef({PointerState.OUTSIDE, PointerState.INSIDE, PointerState.INSIDE_UNCONFIRMED})
    @Retention(RetentionPolicy.SOURCE)
    @interface PointerState {
        /** The pointer is outside the rail bounds. */
        int OUTSIDE = 0;

        /** The pointer is inside the rail bounds. */
        int INSIDE = 1;

        /**
         * The pointer was last seen inside the rail, but pointer events stopped reaching the rail
         * (e.g. a mouse button is pressed, a drag is in progress, or another window covers the
         * pointer). The next pointer event confirms where it is.
         */
        int INSIDE_UNCONFIRMED = 2;
    }

    /**
     * How long to wait, after a context menu is dismissed, for a hover event confirming that the
     * pointer is still over the rail. This gives the user a chance to keep the rail expanded, e.g.
     * by dismissing the menu with a click on the rail, without a collapse then re-expand.
     */
    static final long MENU_DISMISS_TIMEOUT_MS = 500;

    /**
     * How long to wait before applying an unclear hover change:
     *
     * <ul>
     *   <li>After a HOVER_EXIT inside the rail, for a mouse press. Android sends the same
     *       HOVER_EXIT when the pointer leaves the window straight from the rail and when a mouse
     *       button is pressed, with the touch ACTION_DOWN following a few milliseconds later.
     *   <li>After a cancelled mouse touch stream (ACTION_CANCEL), for a follow-up hover event or
     *       drag start confirming the pointer is still over the rail.
     *   <li>Before expanding the collapsed rail, so that moving the pointer quickly across it, e.g.
     *       from outside the window to the web contents, does not expand then collapse it.
     * </ul>
     *
     * Matches the mouse exit debounce of the desktop vertical tab strip.
     */
    static final long HOVER_DEBOUNCE_MS = 100;

    private final VerticalTabRailLayout mRailView;
    private final VerticalTabRailCollapseController mCollapseController;
    private final WindowAndroid mWindowAndroid;
    private final BooleanSupplier mIsContextMenuShowingSupplier;

    // Confirms the recorded pointer state once nothing contradicted it in time: INSIDE expands the
    // rail, and INSIDE_UNCONFIRMED means the pointer left it. Scheduled by
    // scheduleConfirmPointerState(), and cancelled by any newly recorded pointer state.
    private final Runnable mConfirmPointerState =
            () ->
                    applyPointerState(
                            this.mPointerState == PointerState.INSIDE
                                    ? PointerState.INSIDE
                                    : PointerState.OUTSIDE);

    // Held as a field because SharedPreferences only keeps weak references to its listeners.
    private final OnSharedPreferenceChangeListener mPrefsListener =
            (sharedPreferences, key) -> {
                if (ChromePreferenceKeys.VERTICAL_TABS_EXPAND_ON_HOVER.equals(key)) {
                    onExpandOnHoverSettingChanged();
                }
            };

    // Reused by containsRawPoint() to avoid allocating on every hover event.
    private final int[] mTempLocation = new int[2];

    // Where the pointer is relative to the rail, as last observed from pointer events.
    private @PointerState int mPointerState = PointerState.OUTSIDE;

    // Whether an animated rail collapse/expand transition is in progress.
    private boolean mInTransition;

    /**
     * Starts observing the pointer events dispatched to {@code railView}.
     *
     * @param railView The rail to observe.
     * @param collapseController Receives whether the rail is hovered.
     * @param windowAndroid The window hosting the rail, used to observe whether its activity is the
     *     top resumed activity.
     * @param isContextMenuShowingSupplier Returns whether any rail context menu is showing.
     */
    @SuppressWarnings("UseSharedPreferencesManagerFromChromeCheck")
    VerticalTabRailHoverController(
            VerticalTabRailLayout railView,
            VerticalTabRailCollapseController collapseController,
            WindowAndroid windowAndroid,
            BooleanSupplier isContextMenuShowingSupplier) {
        mRailView = railView;
        mCollapseController = collapseController;
        mWindowAndroid = windowAndroid;
        mIsContextMenuShowingSupplier = isContextMenuShowingSupplier;
        mRailView.setRailEventListener(this);
        mWindowAndroid.addActivityStateObserver(this);
        ContextUtils.getAppSharedPreferences()
                .registerOnSharedPreferenceChangeListener(mPrefsListener);
    }

    /** Stops observing the rail. */
    @SuppressWarnings("UseSharedPreferencesManagerFromChromeCheck")
    void destroy() {
        cancelConfirmPointerState();
        mRailView.setRailEventListener(null);
        mWindowAndroid.removeActivityStateObserver(this);
        ContextUtils.getAppSharedPreferences()
                .unregisterOnSharedPreferenceChangeListener(mPrefsListener);
    }

    /** Called when the last showing context menu is dismissed. */
    void onContextMenuDismissed() {
        // When expand-on-hover was turned off, the rail was already collapsed.
        if (!isTrackingPointer()) return;
        switch (mPointerState) {
            case PointerState.OUTSIDE:
                // A collapse arrived while the menu was showing, e.g. a HOVER_EXIT outside the rail
                // when the pointer moved straight to the web contents without entering the menu.
                // The pointer is known to be outside, so apply the held collapse right away.
                applyPointerState(PointerState.OUTSIDE);
                break;
            case PointerState.INSIDE_UNCONFIRMED:
                // The pointer moved into the menu, so the rail lost track of it. Stay expanded if a
                // hover event confirms the pointer over the rail in time, e.g. after a click on the
                // rail that dismissed the menu. Collapse otherwise, e.g. after a click on a menu
                // item, or when the pointer left the rail through the menu.
                scheduleConfirmPointerState(MENU_DISMISS_TIMEOUT_MS);
                break;
            default:
                // INSIDE: the pointer is confirmed over the rail, so the rail stays expanded.
                break;
        }
    }

    /**
     * Sets whether an animated rail collapse/expand transition is in progress.
     *
     * @param inTransition True if the rail is actively transitioning.
     */
    void setInTransition(boolean inTransition) {
        mInTransition = inTransition;
    }

    // VerticalTabRailLayout.RailEventListener implementation.

    @Override
    public void onGenericMotionEventDispatched(MotionEvent event) {
        if (!isTrackingPointer() || !event.isFromSource(InputDevice.SOURCE_MOUSE)) return;

        int action = event.getActionMasked();
        float rawX = event.getRawX();
        float rawY = event.getRawY();
        if (action == MotionEvent.ACTION_HOVER_ENTER || action == MotionEvent.ACTION_HOVER_MOVE) {
            // Hover moves past the rail edge are followed by a HOVER_EXIT, which handles them.
            if (!containsRawPoint(mRailView, rawX, rawY)) return;
            // Only record the position, without expanding the rail:
            // - Over the collapse button, so clicking it triggers a full collapsed-to-expanded
            //   animation instead of cutting an in-flight hover animation short.
            // - While the rail animates to collapsed. Otherwise, after a click on the collapse
            //   button, moving the pointer off it towards the web contents expands the rail again,
            //   then collapses it once the pointer leaves it.
            // - When the activity is not in front, as hover events also reach a window that is
            //   not in front.
            if (containsRawPoint(mRailView.getCollapseButton(), rawX, rawY)
                    || isCollapseAnimationRunning()
                    || !mWindowAndroid.isTopResumedActivity()) {
                recordPointerState(PointerState.INSIDE);
                return;
            }
            // The pointer is confirmed over the rail. Expand a collapsed rail only once the pointer
            // stays over it for a while, measured from the first hover event over it, so a quick
            // pass across it does not expand it. Otherwise apply right away, which also cancels a
            // pending collapse.
            if (mCollapseController.getEffectiveRailCollapseState()
                    == RailCollapseState.COLLAPSED) {
                if (mPointerState != PointerState.INSIDE
                        || !ThreadUtils.getUiThreadHandler().hasCallbacks(mConfirmPointerState)) {
                    recordPointerState(PointerState.INSIDE);
                    scheduleConfirmPointerState(HOVER_DEBOUNCE_MS);
                }
            } else {
                applyPointerState(PointerState.INSIDE);
            }
        } else if (action == MotionEvent.ACTION_HOVER_EXIT) {
            if (containsRawPoint(mRailView, rawX, rawY)) {
                // Hover stopped while the pointer is still within the rail bounds: a mouse button
                // was pressed, another window now covers the pointer, or the pointer left the
                // window straight from the rail. Keep the current state until a later pointer
                // event reveals where the pointer is. If no mouse press follows shortly, the
                // pointer left the window, as no other event would reach the rail then.
                recordPointerState(PointerState.INSIDE_UNCONFIRMED);
                if (!mIsContextMenuShowingSupplier.getAsBoolean()) {
                    scheduleConfirmPointerState(HOVER_DEBOUNCE_MS);
                }
            } else {
                applyPointerState(PointerState.OUTSIDE);
            }
        }
    }

    @Override
    public void onTouchEventDispatched(MotionEvent event) {
        if (!isTrackingPointer() || !event.isFromSource(InputDevice.SOURCE_MOUSE)) return;
        // While a mouse button is pressed, Android sends touch events from SOURCE_MOUSE instead of
        // hover events, and keeps sending them to the rail even outside its bounds, e.g. when a
        // press on the rail is dragged over the web contents. Finger touches are ignored.
        int action = event.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN) {
            // A press reaching the rail means the pointer is over it, so the HOVER_EXIT before it
            // did not mean that the pointer left the window.
            cancelConfirmPointerState();
            return;
        }
        if (action == MotionEvent.ACTION_CANCEL) {
            // The mouse touch stream was cancelled (e.g. a touchscreen tap, a system gesture, or a
            // drag starting), so no ACTION_UP will follow. Unless a context menu or a tab drag
            // already owns the rail's state, collapse after the debounce if no follow-up event
            // confirms the pointer is still over the rail. The tab drag state is stored before
            // startDragAndDrop(), so it is set whether ACTION_CANCEL or ACTION_DRAG_STARTED
            // arrives first.
            if (mPointerState != PointerState.OUTSIDE
                    && !DragDropGlobalState.hasValue()
                    && !mIsContextMenuShowingSupplier.getAsBoolean()) {
                recordPointerState(PointerState.INSIDE_UNCONFIRMED);
                scheduleConfirmPointerState(HOVER_DEBOUNCE_MS);
            }
            return;
        }
        if (action != MotionEvent.ACTION_UP) return;
        // A release inside the rail is left to the hover events that follow it.
        if (!containsRawPoint(mRailView, event.getRawX(), event.getRawY())) {
            applyPointerState(PointerState.OUTSIDE);
        }
    }

    /**
     * Called for every drag event delivered to the rail container's drag listener, before the drag
     * handler sees it.
     *
     * <p>Fed from the listener rather than from {@code dispatchDragEvent()}: ACTION_DRAG_EXITED is
     * delivered straight to the listener by {@code ViewRootImpl#setDragFocus} and never dispatched,
     * so only the listener observes every action. The container is the rail's only drag listener,
     * so crossing between the rail's margin and one of its lists is not an exit.
     *
     * @param event The drag event.
     * @param isExternalDrag Whether the drag started in another window. Such a drag over the rail
     *     expands it like a hover, so the user can see where the tab lands.
     */
    void onDragEvent(DragEvent event, boolean isExternalDrag) {
        if (!isTrackingPointer()) return;
        // Hover events are not sent during a system drag and drop. Drag events only record where
        // the pointer is, so the rail never collapses mid-drag: ACTION_DRAG_ENDED collapses it
        // unless the drag is released over the rail.
        switch (event.getAction()) {
            case DragEvent.ACTION_DRAG_STARTED:
                cancelConfirmPointerState();
                if (mPointerState == PointerState.INSIDE) {
                    recordPointerState(PointerState.INSIDE_UNCONFIRMED);
                }
                break;
            case DragEvent.ACTION_DRAG_LOCATION:
                // Only delivered while the pointer is over the rail and the rail accepts the drag.
                // Leaves a pending expansion alone, as recording a state cancels it.
                if (mPointerState == PointerState.INSIDE) break;
                recordPointerState(PointerState.INSIDE);
                // A drag from another window moves over the rail: expand it like a hover. This
                // skips the top resumed check, as drag events only reach the window under the
                // pointer, which is not in front while the drag runs. Reuses the hover debounce,
                // so dragging across the rail does not expand it.
                if (isExternalDrag) scheduleConfirmPointerState(HOVER_DEBOUNCE_MS);
                break;
            case DragEvent.ACTION_DROP:
                // Released over the rail, so ACTION_DRAG_ENDED leaves it expanded.
                if (mPointerState == PointerState.INSIDE_UNCONFIRMED) {
                    recordPointerState(PointerState.INSIDE);
                }
                break;
            case DragEvent.ACTION_DRAG_EXITED:
                // The pointer left the rail or the window. Only recorded, as the tab may come
                // back. Also cancels a pending expansion.
                if (mPointerState == PointerState.INSIDE) {
                    recordPointerState(PointerState.INSIDE_UNCONFIRMED);
                }
                break;
            case DragEvent.ACTION_DRAG_ENDED:
                // Drop any expansion still waiting: the drag is over, and hover events take over.
                cancelConfirmPointerState();
                // Released away from the rail: collapse it. Released over it (a drop, or ESC):
                // leave it.
                if (mPointerState == PointerState.INSIDE_UNCONFIRMED) {
                    applyPointerState(PointerState.OUTSIDE);
                }
                break;
            default:
                break;
        }
    }

    // WindowAndroid.ActivityStateObserver implementation.

    @Override
    public void onActivityTopResumedChanged(boolean isTopResumedActivity) {
        if (!isTrackingPointer() || isTopResumedActivity) return;
        // Another activity came to the front. Expand on hover only works in the front activity.
        applyPointerState(PointerState.OUTSIDE);
    }

    /**
     * Confirms the recorded pointer state after {@code delayMs}, unless a newer pointer state is
     * recorded before then. Replaces any pending one.
     */
    private void scheduleConfirmPointerState(long delayMs) {
        cancelConfirmPointerState();
        ThreadUtils.getUiThreadHandler().postDelayed(mConfirmPointerState, delayMs);
    }

    /** Cancels the confirmation scheduled by {@link #scheduleConfirmPointerState}, if any. */
    private void cancelConfirmPointerState() {
        ThreadUtils.getUiThreadHandler().removeCallbacks(mConfirmPointerState);
    }

    /** Records the pointer state without changing the rail. */
    private void recordPointerState(@PointerState int state) {
        // A newer pointer state supersedes the pending confirmation. mConfirmPointerState relies on
        // this, as it confirms whatever state is recorded when it runs.
        cancelConfirmPointerState();
        mPointerState = state;
    }

    /**
     * Records the pointer state and applies it to the rail: {@link PointerState#INSIDE} expands it,
     * {@link PointerState#OUTSIDE} collapses it.
     */
    private void applyPointerState(@PointerState int state) {
        assert state != PointerState.INSIDE_UNCONFIRMED;
        recordPointerState(state);
        boolean isHovering = state == PointerState.INSIDE;
        // Hold back a collapse while a context menu is showing, so the rail does not collapse
        // under the menu. onContextMenuDismissed() applies it based on the pointer state.
        if (!isHovering && mIsContextMenuShowingSupplier.getAsBoolean()) return;
        mCollapseController.setHovering(isHovering);
    }

    /** Returns whether the given screen coordinates fall inside {@code view}'s bounds. */
    private boolean containsRawPoint(View view, float rawX, float rawY) {
        view.getLocationOnScreen(mTempLocation);
        return rawX >= mTempLocation[0]
                && rawX < mTempLocation[0] + view.getWidth()
                && rawY >= mTempLocation[1]
                && rawY < mTempLocation[1] + view.getHeight();
    }

    /** Returns whether the rail is animating to collapsed. */
    private boolean isCollapseAnimationRunning() {
        return mInTransition
                && mCollapseController.getEffectiveRailCollapseState()
                        == RailCollapseState.COLLAPSED;
    }

    /** Returns whether pointer events should drive the rail's expand-on-hover state. */
    private static boolean isTrackingPointer() {
        return VerticalTabUtils.isExpandOnHoverEnabled();
    }

    /**
     * Called when the user turns expand-on-hover on or off. When turned off, pointer events are no
     * longer tracked, so the rail is collapsed right away if it is expanded for hovering. This does
     * not wait for a context menu to be dismissed, as the setting is usually changed from one that
     * is being dismissed. When turned on, the next hover event over the rail expands it. Either
     * way, Side UI is updated, as the setting changes whether the rail can be manually resized.
     */
    private void onExpandOnHoverSettingChanged() {
        recordPointerState(PointerState.OUTSIDE);
        mCollapseController.onExpandOnHoverSettingChanged();
    }

    @PointerState
    int getPointerStateForTesting() {
        return mPointerState;
    }
}
