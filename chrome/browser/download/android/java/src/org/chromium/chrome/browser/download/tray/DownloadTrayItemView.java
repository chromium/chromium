// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download.tray;

import android.content.Context;
import android.util.AttributeSet;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewTreeObserver.OnGlobalFocusChangeListener;
import android.widget.LinearLayout;

import org.chromium.base.Callback;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.download.R;
import org.chromium.ui.base.DeviceInput;

import java.util.function.BooleanSupplier;

/**
 * A download row in the download tray. With a precision pointer attached, its action buttons show
 * while the cursor or keyboard focus is inside the row, as on desktop ({@code
 * DownloadBubbleRowView::UpdateRowForHover}, {@code OnWillChangeFocus}), or while the tray is
 * showing actions for touch interaction (e.g. opened or interacted with via touchscreen on a hybrid
 * device). Without a precision pointer, its action buttons stay visible.
 */
@NullMarked
public class DownloadTrayItemView extends LinearLayout {
    private final OnGlobalFocusChangeListener mFocusListener = this::onGlobalFocusChanged;
    private final Runnable mUpdateActionsVisibility = this::updateActionsVisibility;
    private View mActions;
    private boolean mHasActions;
    private boolean mIsCursorInside;
    private boolean mHadFocus;
    private BooleanSupplier mShowActionsForTouchSupplier = () -> false;
    private Callback<Boolean> mOnShowActionsForTouchChanged = _ -> {};

    public DownloadTrayItemView(Context context, @Nullable AttributeSet attrs) {
        super(context, attrs);
    }

    @Override
    protected void onFinishInflate() {
        super.onFinishInflate();
        mActions = findViewById(R.id.download_tray_item_actions);
    }

    /** Sets whether the row has action buttons to show. */
    void setHasActions(boolean hasActions) {
        mHasActions = hasActions;
        updateActionsVisibility();
    }

    /**
     * Connects this row to tray-wide touch-interaction state so switching between touch and pointer
     * updates every row together, including recycled rows when reattached.
     */
    void setShowActionsForTouchController(
            BooleanSupplier showActionsForTouchSupplier,
            Callback<Boolean> onShowActionsForTouchChanged) {
        mShowActionsForTouchSupplier = showActionsForTouchSupplier;
        mOnShowActionsForTouchChanged = onShowActionsForTouchChanged;
        updateActionsVisibility();
    }

    /** Updates this row after the tray-wide touch-interaction state changed. */
    void onShowActionsForTouchChanged() {
        if (mShowActionsForTouchSupplier.getAsBoolean()) {
            mIsCursorInside = false;
        }
        updateActionsVisibility();
    }

    @Override
    protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        mHadFocus = hasFocus();
        getViewTreeObserver().addOnGlobalFocusChangeListener(mFocusListener);
        updateActionsVisibility();
    }

    @Override
    protected void onDetachedFromWindow() {
        getViewTreeObserver().removeOnGlobalFocusChangeListener(mFocusListener);
        removeCallbacks(mUpdateActionsVisibility);
        mHadFocus = false;
        // No hover exit follows for a row removed from under the cursor, e.g. to be reused.
        mIsCursorInside = false;
        updateActionsVisibility();
        super.onDetachedFromWindow();
    }

    @Override
    public boolean dispatchHoverEvent(MotionEvent event) {
        // The row sees a hover before its buttons do, so one over a button counts too. Touch
        // exploration's hovers aren't a cursor's.
        if (!event.isFromSource(InputDevice.SOURCE_TOUCHSCREEN)) {
            boolean isHovering = event.getActionMasked() != MotionEvent.ACTION_HOVER_EXIT;
            setCursorInside(isHovering);
            if (isHovering) {
                mOnShowActionsForTouchChanged.onResult(false);
            }
        }
        return super.dispatchHoverEvent(event);
    }

    @Override
    public boolean dispatchTouchEvent(MotionEvent event) {
        if (event.isFromSource(InputDevice.SOURCE_TOUCHSCREEN)) {
            boolean handled = super.dispatchTouchEvent(event);
            if (event.getActionMasked() == MotionEvent.ACTION_DOWN) {
                // Switch after dispatch so a tap on hidden buttons reveals them without clicking
                // one; a focus-revealed button stays visible across this frame's dispatch.
                mOnShowActionsForTouchChanged.onResult(true);
            }
            return handled;
        }

        // Android ends the hover just before a mouse press and sends none until its release, so
        // meanwhile the press says where the cursor is. On the row, the buttons show again in time
        // for it to land on one; dragged off it or taken away, e.g. to scroll the list, they hide.
        float x = event.getX();
        float y = event.getY();
        boolean isOnRow = x >= 0 && x < getWidth() && y >= 0 && y < getHeight();
        setCursorInside(isOnRow && event.getActionMasked() != MotionEvent.ACTION_CANCEL);
        if (event.getActionMasked() == MotionEvent.ACTION_DOWN) {
            mOnShowActionsForTouchChanged.onResult(false);
        }
        // The row claims a mouse press, to follow it even from where nothing is clickable.
        super.dispatchTouchEvent(event);
        return true;
    }

    private void onGlobalFocusChanged(@Nullable View oldFocus, @Nullable View newFocus) {
        boolean hasFocus = hasFocus();
        if (hasFocus == mHadFocus) return;
        mHadFocus = hasFocus;
        removeCallbacks(mUpdateActionsVisibility);
        // When Android enters touch mode, focus may clear or move to a focusableInTouchMode
        // ancestor such as RecyclerView right before ACTION_DOWN in the same frame; defer hiding
        // until after dispatch so a tap on a focus-revealed button still lands on it.
        if (!hasFocus && isInTouchMode()) {
            post(mUpdateActionsVisibility);
        } else {
            updateActionsVisibility();
        }
    }

    private void setCursorInside(boolean isCursorInside) {
        if (mIsCursorInside == isCursorInside) return;
        mIsCursorInside = isCursorInside;
        updateActionsVisibility();
    }

    private void updateActionsVisibility() {
        boolean isShown =
                mHasActions
                        && (!DeviceInput.supportsPrecisionPointer()
                                || mShowActionsForTouchSupplier.getAsBoolean()
                                || mIsCursorInside
                                || hasFocus());
        mActions.setVisibility(isShown ? VISIBLE : GONE);
    }
}
