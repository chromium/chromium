// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks.bar;

import android.annotation.SuppressLint;
import android.content.Context;
import android.content.res.ColorStateList;
import android.content.res.Resources;
import android.graphics.Point;
import android.graphics.drawable.Drawable;
import android.text.TextUtils;
import android.util.AttributeSet;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewConfiguration;
import android.view.ViewGroup.MarginLayoutParams;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;

import androidx.annotation.ColorRes;
import androidx.annotation.StyleRes;
import androidx.core.widget.ImageViewCompat;

import org.chromium.base.Callback;
import org.chromium.base.CallbackController;
import org.chromium.base.supplier.LazyOneshotSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.bookmarks.R;
import org.chromium.ui.util.ClickWithMetaStateCallback;

/**
 * View for a button in the bookmark bar which provides users with bookmark access from top chrome.
 */
@NullMarked
class BookmarkBarButton extends LinearLayout {

    private ImageView mIcon;
    private int mLastEventMetaState;
    private int mLastEventButtonState;
    private float mLastEventX;
    private float mLastEventY;
    private TextView mTitle;
    private final int mTouchSlop;
    private boolean mCanStartDrag;
    private float mDragStartX;

    private @Nullable ClickWithMetaStateCallback mClickCallback;
    private @Nullable CallbackController mIconCallbackController;
    private @Nullable Callback<Point> mPointCallback;
    private @Nullable Callback<View> mDragStartCallback;

    /**
     * Constructor that is called when inflating a bookmark bar button from XML.
     *
     * @param context the context the bookmark bar button is running in.
     * @param attrs the attributes of the XML tag that is inflating the bookmark bar button.
     */
    public BookmarkBarButton(Context context, @Nullable AttributeSet attrs) {
        super(context, attrs);
        mTouchSlop = ViewConfiguration.get(context).getScaledTouchSlop();
    }

    @Override
    protected void onFinishInflate() {
        super.onFinishInflate();
        mIcon = findViewById(R.id.bookmark_bar_button_icon);
        mTitle = findViewById(R.id.bookmark_bar_button_title);
    }

    @Override
    @SuppressLint("ClickableViewAccessibility")
    public boolean onTouchEvent(MotionEvent event) {
        // NOTE: Update `mLastEventMetaState` and `mLastEventButtonState` in anticipation of a
        // potential click.
        mLastEventMetaState = event.getMetaState();
        mLastEventX = event.getX();
        mLastEventY = event.getY();

        int action = event.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_BUTTON_PRESS) {
            mLastEventButtonState = event.getButtonState();
        }

        // Consume middle/right-click touch events to prevent accidental primary triggers.
        // Execution of these actions is safely deferred to onGenericMotionEvent.
        int targetButtons = MotionEvent.BUTTON_TERTIARY | MotionEvent.BUTTON_SECONDARY;
        boolean isMiddleOrRightClick = (mLastEventButtonState & targetButtons) != 0;

        if (isMiddleOrRightClick) {
            boolean isEndOfGesture =
                    action == MotionEvent.ACTION_UP
                            || action == MotionEvent.ACTION_BUTTON_RELEASE
                            || action == MotionEvent.ACTION_CANCEL;
            if (isEndOfGesture) {
                mLastEventButtonState = 0;
            }
            return true;
        }

        if (mDragStartCallback != null) {
            if (action == MotionEvent.ACTION_DOWN) {
                // Middle/right clicks were consumed above, so any remaining press can start a
                // drag.
                mCanStartDrag = true;
                mDragStartX = event.getX();
            } else if (action == MotionEvent.ACTION_MOVE && mCanStartDrag) {
                // Use touch slop so a slightly shaky tap or click remains a click.
                if (Math.abs(event.getX() - mDragStartX) > mTouchSlop) {
                    mCanStartDrag = false;
                    mDragStartCallback.onResult(this);
                }
            } else if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL) {
                mCanStartDrag = false;
            }
        }

        return super.onTouchEvent(event);
    }

    @Override
    public boolean onKeyDown(int keyCode, KeyEvent event) {
        if (isConfirmKey(keyCode)) {
            if (event.hasNoModifiers()) {
                return super.onKeyDown(keyCode, event);
            }
            if (isEnabled() && isClickable() && hasOnlyCtrlOrShiftModifiers(event)) {
                if (event.getRepeatCount() == 0) {
                    setPressed(/* pressed= */ true);
                }
                return true;
            }
            return false;
        }
        return super.onKeyDown(keyCode, event);
    }

    @Override
    public boolean onKeyUp(int keyCode, KeyEvent event) {
        if (isConfirmKey(keyCode)) {
            if (event.hasNoModifiers()) {
                mLastEventMetaState = event.getMetaState();
                // Keyboard events do not have a mouse button state. Reset this to 0 to
                // ensure that if this key event triggers a click, it does not use a
                // stale button state from a previous mouse event.
                mLastEventButtonState = 0;
                return super.onKeyUp(keyCode, event);
            }
            boolean wasPressed = isPressed();
            setPressed(/* pressed= */ false);
            cancelLongPress();
            if (isEnabled()
                    && isClickable()
                    && wasPressed
                    && hasOnlyCtrlOrShiftModifiers(event)
                    && !event.isCanceled()) {
                mLastEventMetaState = event.getMetaState();
                mLastEventButtonState = 0;
                return performClick();
            }
            return false;
        }
        return super.onKeyUp(keyCode, event);
    }

    private static boolean isConfirmKey(int keyCode) {
        return keyCode == KeyEvent.KEYCODE_DPAD_CENTER
                || keyCode == KeyEvent.KEYCODE_ENTER
                || keyCode == KeyEvent.KEYCODE_SPACE
                || keyCode == KeyEvent.KEYCODE_NUMPAD_ENTER;
    }

    private static boolean hasOnlyCtrlOrShiftModifiers(KeyEvent event) {
        // On Android 13+ (API 33+), View#onKeyDown and View#onKeyUp require no modifiers for
        // confirm keys; allow Ctrl and Shift here so Ctrl/Shift/Ctrl+Shift+Enter open bookmarks
        // in new tabs or windows while rejecting other modifiers (e.g. Alt+Enter) on all APIs.
        return KeyEvent.metaStateHasNoModifiers(
                event.getMetaState() & ~(KeyEvent.META_CTRL_MASK | KeyEvent.META_SHIFT_MASK));
    }

    @Override
    public boolean onGenericMotionEvent(MotionEvent event) {
        mLastEventMetaState = event.getMetaState();
        mLastEventX = event.getX();
        mLastEventY = event.getY();

        int action = event.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_BUTTON_PRESS) {
            mLastEventButtonState = event.getButtonState();
        }

        if ((event.getSource() & InputDevice.SOURCE_CLASS_POINTER) != 0) {
            // Handle middle-click and right-click on release to match standard click behavior.
            // getActionButton() identifies the button that changed state.
            if (action == MotionEvent.ACTION_BUTTON_RELEASE
                    && (event.getActionButton() == MotionEvent.BUTTON_TERTIARY
                            || event.getActionButton() == MotionEvent.BUTTON_SECONDARY)) {
                // Manually set the button state to tertiary or secondary for the click callback, as
                // ACTION_BUTTON_RELEASE excludes the button being released from getButtonState().
                mLastEventButtonState = event.getActionButton();
                onClick(this);
                return true;
            }
        }
        return super.onGenericMotionEvent(event);
    }

    /**
     * Sets the callback to notify of the last touch coordinate before a click event is fired.
     *
     * @param callback the callback to notify.
     */
    public void setPointCallback(@Nullable Callback<Point> callback) {
        mPointCallback = callback;
    }

    @Override
    protected void onDetachedFromWindow() {
        super.onDetachedFromWindow();
        mCanStartDrag = false;
    }

    /**
     * Sets the callback to notify when a drag of this button should start, i.e. when a finger or
     * primary mouse press on the button is followed by a move past touch slop.
     *
     * @param callback the callback to notify, provided this button. Null if not draggable.
     */
    public void setDragStartCallback(@Nullable Callback<View> callback) {
        mDragStartCallback = callback;
        if (callback == null) mCanStartDrag = false;
    }

    /**
     * Returns the coordinates of the most recent touch or pointer event on this button.
     *
     * @return A {@link Point} containing the X and Y coordinates of the last click or motion event.
     */
    public Point getLastClickPoint() {
        return new Point((int) mLastEventX, (int) mLastEventY);
    }

    /**
     * Sets the callback to notify of bookmark bar button click events (mouse clicks and finger
     * taps). The callback is provided the meta state and button state of the most recent key/touch
     * event.
     *
     * @param callback the callback to notify.
     */
    public void setClickCallback(@Nullable ClickWithMetaStateCallback callback) {
        mClickCallback = callback;
        if (callback == null) {
            setOnClickListener(null);
            return;
        }

        setOnClickListener(this::onClick);
    }

    @Override
    public void setOnLongClickListener(@Nullable OnLongClickListener listener) {
        if (listener == null) {
            super.setOnLongClickListener(null);
            return;
        }

        super.setOnLongClickListener(
                view -> {
                    if (mPointCallback != null) {
                        mPointCallback.onResult(new Point((int) mLastEventX, (int) mLastEventY));
                    }
                    return listener.onLongClick(view);
                });
    }

    private void onClick(View view) {
        if (mPointCallback != null) {
            mPointCallback.onResult(new Point((int) mLastEventX, (int) mLastEventY));
        }
        if (mClickCallback != null) {
            mClickCallback.onClickWithMeta(mLastEventMetaState, mLastEventButtonState);
        }
    }

    /**
     * Sets the supplier for the icon to render in the bookmark bar button.
     *
     * @param iconSupplier the supplier for the icon to render.
     */
    public void setIconSupplier(@Nullable LazyOneshotSupplier<Drawable> iconSupplier) {
        if (mIconCallbackController != null) {
            mIconCallbackController.destroy();
            mIconCallbackController = null;
        }

        if (iconSupplier == null) {
            mIcon.setImageDrawable(null);
            return;
        }

        mIconCallbackController = new CallbackController();
        iconSupplier.onAvailable(mIconCallbackController.makeCancelable(mIcon::setImageDrawable));
        mIcon.setImageDrawable(iconSupplier.get());
    }

    /**
     * Sets the tint list of the icon to render in the bookmark bar button.
     *
     * @param id the resource identifier for the tint list.
     */
    public void setIconTintList(@ColorRes int id) {
        final ColorStateList tintList =
                id != Resources.ID_NULL ? getContext().getColorStateList(id) : null;

        if (ImageViewCompat.getImageTintList(mIcon) != tintList) {
            ImageViewCompat.setImageTintList(mIcon, tintList);
        }
    }

    /**
     * Sets the title to render in the bookmark bar button.
     *
     * @param title the title to render.
     */
    public void setTitle(@Nullable String title) {
        mTitle.setText(title);

        // Untitled buttons show only their icon, so drop the gap between the icon and the title.
        int iconMarginEnd =
                TextUtils.isEmpty(title)
                        ? 0
                        : getResources()
                                .getDimensionPixelSize(R.dimen.bookmark_bar_button_icon_margin_end);
        MarginLayoutParams iconParams = (MarginLayoutParams) mIcon.getLayoutParams();
        if (iconParams.getMarginEnd() == iconMarginEnd) return;
        iconParams.setMarginEnd(iconMarginEnd);
        mIcon.setLayoutParams(iconParams);
    }

    /**
     * Sets the text appearance of the title.
     *
     * @param resId The style resource identifier.
     */
    public void setTitleTextAppearance(@StyleRes int resId) {
        mTitle.setTextAppearance(resId);
    }

    /**
     * @return the icon which is rendered in the bookmark bar button.
     */
    @Nullable Drawable getIconForTesting() {
        return mIcon.getDrawable();
    }

    /**
     * @return the tint list of the icon which is rendered in the bookmark bar button.
     */
    @Nullable ColorStateList getIconTintListForTesting() {
        return ImageViewCompat.getImageTintList(mIcon);
    }

    /**
     * @return the title which is rendered in the bookmark bar button.
     */
    @Nullable CharSequence getTitleForTesting() {
        return mTitle.getText();
    }
}
