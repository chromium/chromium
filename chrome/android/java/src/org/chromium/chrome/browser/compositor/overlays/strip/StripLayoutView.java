// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.overlays.strip;

import android.content.Context;
import android.graphics.Rect;
import android.graphics.RectF;
import android.util.FloatProperty;
import android.view.MotionEvent;

import androidx.annotation.IntDef;

import org.chromium.base.MathUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.layouts.components.VirtualView;
import org.chromium.ui.base.LocalizationUtils;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.List;

/**
 * {@link StripLayoutView} is used to keep track of the strip position and rendering information for
 * a particular item on the tab strip (e.g. tab, group indicator, etc.) so it can draw itself onto
 * the GL canvas.
 */
@NullMarked
public abstract class StripLayoutView implements VirtualView {

    /** Closing lifecycle states for a {@link StripLayoutView}. */
    @IntDef({ClosingState.NONE, ClosingState.WILL_CLOSE, ClosingState.DYING})
    @Retention(RetentionPolicy.SOURCE)
    public @interface ClosingState {
        /** View is open and not closing. */
        int NONE = 0;

        /** The backing tab or group will close due to an incoming TabModel update. */
        int WILL_CLOSE = 1;

        /** The backing tab or group has left TabModel and the view is queued for removal. */
        int DYING = 2;
    }

    /** Handler for click actions on VirtualViews. */
    public interface StripLayoutViewOnClickHandler {
        /**
         * Handles the click action.
         *
         * @param time The time of the click action.
         * @param view View that received the click.
         * @param motionEventButtonState {@link MotionEvent#getButtonState()} at the moment of the
         *     click if the click is detected via motion events; otherwise, this parameter is {@link
         *     org.chromium.ui.util.MotionEventUtils#MOTION_EVENT_BUTTON_NONE}.
         * @param modifiers State of all Meta/Modifier keys that are pressed.
         */
        void onClick(long time, StripLayoutView view, int motionEventButtonState, int modifiers);
    }

    /** Handler for long click actions on VirtualViews. */
    public interface StripLayoutViewOnLongClickHandler {
        /**
         * Handles the long click action on {@code view}.
         *
         * @param view The {@link StripLayoutView} receiving the long click.
         */
        void onLongClick(StripLayoutView view);
    }

    /** Handler for keyboard focus on VirtualViews. */
    public interface StripLayoutViewOnKeyboardFocusHandler {
        /**
         * Handles keyboard focus change on this {@code view}.
         *
         * @param isFocused Whether {@code view} is now focused.
         * @param view The {@link StripLayoutView} in question.
         */
        void onKeyboardFocus(boolean isFocused, StripLayoutView view);
    }

    /** Handler for accessibility focus on VirtualViews. */
    public interface StripLayoutViewOnAccessibilityFocusHandler {
        /**
         * Handles accessibility focus on this {@code view}.
         *
         * @param view The {@link StripLayoutView} in question.
         */
        void onAccessibilityFocus(StripLayoutView view);
    }

    /** A property for animations to use for changing the X offset of the view. */
    public static final FloatProperty<StripLayoutView> X_OFFSET =
            new FloatProperty<>("offsetX") {
                @Override
                public void setValue(StripLayoutView object, float value) {
                    object.setOffsetX(value);
                }

                @Override
                public Float get(StripLayoutView object) {
                    return object.getOffsetX();
                }
            };

    /** A property for animations to use for changing the width of the view. */
    public static final FloatProperty<StripLayoutView> WIDTH =
            new FloatProperty<>("width") {
                @Override
                public void setValue(StripLayoutView object, float value) {
                    object.setWidth(value);
                }

                @Override
                public Float get(StripLayoutView object) {
                    return object.getWidth();
                }
            };

    /** A property for animations to use for changing the trailingMargin of the view. */
    public static final FloatProperty<StripLayoutView> TRAILING_MARGIN =
            new FloatProperty<>("trailingMargin") {
                @Override
                public void setValue(StripLayoutView object, float value) {
                    object.setTrailingMargin(value);
                }

                @Override
                public Float get(StripLayoutView object) {
                    return object.getTrailingMargin();
                }
            };

    // The view's context.
    protected Context mContext;

    // Position variables.
    protected final RectF mDrawBounds = new RectF();
    private float mIdealX;
    private float mOffsetX;
    private float mOffsetY;

    // Touch target bound variables.
    private float mTouchTargetInsetLeft;
    private float mTouchTargetInsetRight;
    private float mTouchTargetInsetTop;
    private float mTouchTargetInsetBottom;
    private final RectF mTouchTargetBounds = new RectF();

    // State variables.
    private boolean mVisible = true;
    private boolean mKeyboardFocused;
    private boolean mCollapsed;
    private boolean mIsIncognito;
    private boolean mIsForegrounded;
    private boolean mIsDraggedOffStrip;
    private boolean mIsNonDragReordering;
    private @ClosingState int mClosingState = ClosingState.NONE;

    // A11y variables.
    private String mAccessibilityDescription = "";

    // Event handlers.
    private final StripLayoutViewOnClickHandler mOnClickHandler;
    private final StripLayoutViewOnKeyboardFocusHandler mOnKeyboardFocusHandler;
    private final @Nullable StripLayoutViewOnAccessibilityFocusHandler mOnAccessibilityFocusHandler;
    private @Nullable StripLayoutViewOnLongClickHandler mOnLongClickHandler;

    // Tab group share properties.
    private boolean mShowNotificationBubble;

    // Trailing margin applied when the view is hovered over.
    private float mTrailingMargin;

    /**
     * Creates a {@link StripLayoutView}.
     *
     * @param incognito The incognito state of the view.
     * @param clickHandler StripLayoutViewOnClickHandler for this view.
     * @param longClickHandler Handles long click actions for this view.
     * @param keyboardFocusHandler Handles keyboard focus gain/loss for this view.
     * @param accessibilityFocusHandler Handles accessibility focus for this view.
     * @param context The context for the view.
     */
    protected StripLayoutView(
            boolean incognito,
            StripLayoutViewOnClickHandler clickHandler,
            @Nullable StripLayoutViewOnLongClickHandler longClickHandler,
            StripLayoutViewOnKeyboardFocusHandler keyboardFocusHandler,
            @Nullable StripLayoutViewOnAccessibilityFocusHandler accessibilityFocusHandler,
            Context context) {
        mIsIncognito = incognito;
        mOnClickHandler = clickHandler;
        mOnLongClickHandler = longClickHandler;
        mOnKeyboardFocusHandler = keyboardFocusHandler;
        mOnAccessibilityFocusHandler = accessibilityFocusHandler;
        mContext = context;
    }

    /**
     * Sets the ideal position, in an infinitely long strip, of this view. This is used to help
     * calculate the view's position and is not used for rendering.
     */
    public void setIdealX(float x) {
        mIdealX = x;
    }

    /**
     * Returns the ideal position, in an infinitely long strip, of this view. This is used to help
     * calculate the view's position and is not used for rendering.
     */
    public float getIdealX() {
        return mIdealX;
    }

    /** Returns the horizontal position of the view. */
    public float getDrawX() {
        return mDrawBounds.left;
    }

    /** Sets the horizontal position of the view. */
    public void setDrawX(float x) {
        mDrawBounds.right = x + mDrawBounds.width();
        mDrawBounds.left = x;
        // Update touch target bounds
        updateTouchTargetBounds(mTouchTargetBounds);
    }

    /** Returns the vertical position of the view. */
    public float getDrawY() {
        return mDrawBounds.top;
    }

    /** Sets the vertical position of the view. */
    public void setDrawY(float y) {
        mDrawBounds.bottom = y + mDrawBounds.height();
        mDrawBounds.top = y;
        // Update touch target bounds
        updateTouchTargetBounds(mTouchTargetBounds);
    }

    /**
     * This is used to help calculate the view's position and is not used for rendering.
     *
     * @param trailingMargin The trailing margin of the view (used for margins when reordering,
     *     etc.).
     */
    public void setTrailingMargin(float trailingMargin) {
        mTrailingMargin = trailingMargin;
    }

    /**
     * This is used to help calculate the view's position and is not used for rendering.
     *
     * @return The trailing margin of the view.
     */
    public float getTrailingMargin() {
        return mTrailingMargin;
    }

    /**
     * Represents how much this view's width should be counted when positioning views in the stack.
     * The view has a full width weight of 1 when it is fully translated up onto the strip. This
     * linearly decreases to 0 as it is translated down off the strip. The view visually has the
     * same width, but the other views will smoothly slide out of the way to make/take room.
     *
     * @return The weight from 0 to 1 that the width of this view should have on the stack.
     */
    public float getWidthWeight() {
        return MathUtils.clamp(1.f - (getDrawY() / getHeight()), 0.f, 1.f);
    }

    /** Returns the width of the view. */
    public float getWidth() {
        return mDrawBounds.width();
    }

    /** Sets the width of the view. */
    public void setWidth(float width) {
        mDrawBounds.right = mDrawBounds.left + width;
        // Update touch target bounds
        updateTouchTargetBounds(mTouchTargetBounds);
    }

    /** Returns the height of the view. */
    public float getHeight() {
        return mDrawBounds.height();
    }

    /** Sets the height of the view. */
    public void setHeight(float height) {
        mDrawBounds.bottom = mDrawBounds.top + height;
        // Update touch target bounds
        updateTouchTargetBounds(mTouchTargetBounds);
    }

    /**
     * Sets the signed distance the drawX will be away from the view's idealX. This horizontal
     * offset is used for drag and drop, slide animating, etc.
     */
    public void setOffsetX(float offsetX) {
        mOffsetX = offsetX;
    }

    /**
     * Returns signed distance the drawX will be away from the view's idealX. This horizontal offset
     * is used for drag and drop, slide animating, etc.
     */
    public float getOffsetX() {
        return mOffsetX;
    }

    /**
     * Sets the signed distance the drawY will be away from the view's ideal position. This vertical
     * offset is used for open/close animations.
     */
    public void setOffsetY(float offsetY) {
        mOffsetY = offsetY;
    }

    /**
     * Returns the vertical offset of the view. This vertical offset is used for open/close
     * animations.
     */
    public float getOffsetY() {
        return mOffsetY;
    }

    /** Returns whether or not this {@link StripLayoutView} should be drawn. */
    public boolean isVisible() {
        return mVisible;
    }

    /** Sets whether or not this {@link StripLayoutView} should be drawn. */
    public void setVisible(boolean visible) {
        if (mVisible == visible) return;
        mVisible = visible;
        onVisibilityChanged(mVisible);
    }

    /**
     * Sets whether the notification bubble is shown on the view. When set to true, a notification
     * dot will appear on the view to indicate that this group has been updated by other members in
     * the shared group.
     *
     * @param showBubble Whether to show the bubble.
     */
    public void setNotificationBubbleShown(boolean showBubble) {
        mShowNotificationBubble = showBubble;
    }

    /**
     * Checks whether the notification bubble is shown.
     *
     * @return Whether the notification bubble is shown.
     */
    public boolean getNotificationBubbleShown() {
        return mShowNotificationBubble;
    }

    /**
     * Called if the visibility state has changed.
     *
     * @param newVisibility Whether or not this {@link StripLayoutView} should be drawn.
     */
    void onVisibilityChanged(boolean newVisibility) {}

    /** Returns whether or not this {@link StripLayoutView} is collapsed. */
    public boolean isCollapsed() {
        return mCollapsed;
    }

    /** Sets whether or not this {@link StripLayoutView} is collapsed. */
    public void setCollapsed(boolean collapsed) {
        mCollapsed = collapsed;
    }

    /** Returns the incognito state of the view. */
    public boolean isIncognito() {
        return mIsIncognito;
    }

    /** Sets the incognito state of the view. */
    public void setIncognito(boolean isIncognito) {
        mIsIncognito = isIncognito;
    }

    /** Returns {@code true} if the view is foregrounded for reorder, {@code false} otherwise. */
    public boolean isForegrounded() {
        return mIsForegrounded;
    }

    /** Sets whether or not the given view should be foregrounded for reorder. */
    public void setIsForegrounded(boolean isForegrounded) {
        mIsForegrounded = isForegrounded;
    }

    /** Sets whether or not the view is dragged off the strip and should be hidden. */
    public void setIsDraggedOffStrip(boolean isDraggedOffStrip) {
        mIsDraggedOffStrip = isDraggedOffStrip;
    }

    /** Returns whether or not the view is dragged off the strip and should be hidden. */
    public boolean isDraggedOffStrip() {
        return mIsDraggedOffStrip;
    }

    /** Sets if the view is reordering for a non-drag operation. */
    public void setIsNonDragReordering(boolean isNonDragReordering) {
        mIsNonDragReordering = isNonDragReordering;
    }

    /** Gets whether or not the view is reordering for a non-drag operation. */
    public boolean getIsNonDragReordering() {
        return mIsNonDragReordering;
    }

    /**
     * Sets the closing lifecycle state of this view.
     *
     * @param closingState The {@link ClosingState} to apply.
     */
    public void setClosingState(@ClosingState int closingState) {
        mClosingState = closingState;
    }

    /**
     * Returns whether this view is in any closing state ({@link ClosingState#WILL_CLOSE} or {@link
     * ClosingState#DYING}).
     */
    public boolean isClosing() {
        return mClosingState != ClosingState.NONE;
    }

    /**
     * Returns whether this view is in {@link ClosingState#DYING} (as opposed to {@link
     * #isClosing()}, which also includes {@link ClosingState#WILL_CLOSE}).
     */
    public boolean isDying() {
        return mClosingState == ClosingState.DYING;
    }

    /**
     * Populates the given list with virtual views for accessibility events.
     *
     * @param views A List to populate with virtual views.
     */
    public void getVirtualViews(List<VirtualView> views) {
        views.add(this);
    }

    /** Sets a string describing the resource. */
    public void setAccessibilityDescription(String description) {
        mAccessibilityDescription = description;
    }

    /** {@link org.chromium.chrome.browser.layouts.components.VirtualView} Implementation */
    @Override
    public String getAccessibilityDescription() {
        return mAccessibilityDescription;
    }

    @Override
    public boolean checkClickedOrHovered(float x, float y) {
        return isVisible() && mTouchTargetBounds.contains(x, y);
    }

    @Override
    public void getTouchTarget(RectF outTarget) {
        if (!isVisible()) {
            outTarget.setEmpty();
            return;
        }
        outTarget.set(mTouchTargetBounds);
    }

    @Override
    public void handleClick(long time, int motionEventButtonState, int modifiers) {
        mOnClickHandler.onClick(time, this, motionEventButtonState, modifiers);
    }

    /**
     * Sets the long click handler for this view.
     *
     * @param handler The handler for long click actions.
     */
    public void setOnLongClickHandler(@Nullable StripLayoutViewOnLongClickHandler handler) {
        mOnLongClickHandler = handler;
    }

    @Override
    public boolean hasLongClickAction() {
        return mOnLongClickHandler != null;
    }

    @Override
    public boolean handleLongClick() {
        if (mOnLongClickHandler != null) {
            mOnLongClickHandler.onLongClick(this);
            return true;
        }
        return false;
    }

    @Override
    public void onAccessibilityFocused() {
        if (mOnAccessibilityFocusHandler != null) {
            mOnAccessibilityFocusHandler.onAccessibilityFocus(this);
        }
    }

    /** Returns cached touch target bounds. */
    public RectF getTouchTargetBounds() {
        return mTouchTargetBounds;
    }

    /** Returns the left-side of the view's touch target. */
    public float getTouchTargetLeft() {
        return mTouchTargetBounds.left;
    }

    /** Returns the right-side of the view's touch target. */
    public float getTouchTargetRight() {
        return mTouchTargetBounds.right;
    }

    /**
     * Returns whether this view is visible and {@code x} is within its horizontal touch target,
     * extended on the trailing side (right in LTR, left in RTL) by {@link #getTrailingMargin()}.
     */
    public boolean inBounds(float x) {
        if (!isVisible()) return false;
        float leftEdge = getTouchTargetLeft();
        float rightEdge = getTouchTargetRight();
        if (LocalizationUtils.isLayoutRtl()) {
            leftEdge -= getTrailingMargin();
        } else {
            rightEdge += getTrailingMargin();
        }
        return leftEdge <= x && x <= rightEdge;
    }

    /**
     * Apply insets to touch target bounds.
     *
     * @param left Left inset to apply to touch target.
     * @param top Top inset to apply to touch target.
     * @param right Right inset to apply to touch target.
     * @param bottom Bottom inset to apply to touch target.
     */
    public void setTouchTargetInsets(
            @Nullable Float left,
            @Nullable Float top,
            @Nullable Float right,
            @Nullable Float bottom) {
        if (left != null) mTouchTargetInsetLeft = left;
        if (right != null) mTouchTargetInsetRight = right;
        if (top != null) mTouchTargetInsetTop = top;
        if (bottom != null) mTouchTargetInsetBottom = bottom;
        updateTouchTargetBounds(mTouchTargetBounds);
    }

    protected float getDpToPx() {
        return mContext.getResources().getDisplayMetrics().density;
    }

    /**
     * Populates {@code out} with a {@link Rect} where a context menu should be located.
     *
     * @param out The output {@link Rect}.
     */
    public void getAnchorRect(Rect out) {
        float dpToPx = getDpToPx();
        out.set(
                Math.round(getDrawX() * dpToPx),
                Math.round(getDrawY() * dpToPx),
                Math.round((getDrawX() + getWidth()) * dpToPx),
                Math.round((getDrawY() + getHeight()) * dpToPx));
    }

    private void updateTouchTargetBounds(RectF outTarget) {
        outTarget.set(mDrawBounds);
        // Get the whole touchable region.
        outTarget.left += mTouchTargetInsetLeft;
        outTarget.right -= mTouchTargetInsetRight;
        outTarget.top += mTouchTargetInsetTop;
        outTarget.bottom -= mTouchTargetInsetBottom;
    }

    @Override
    public void setKeyboardFocused(boolean keyboardFocused) {
        mKeyboardFocused = keyboardFocused;
        mOnKeyboardFocusHandler.onKeyboardFocus(keyboardFocused, this);
    }

    @Override
    public boolean isKeyboardFocused() {
        return mKeyboardFocused;
    }
}
