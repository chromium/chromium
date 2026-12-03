// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import android.annotation.SuppressLint;
import android.content.Context;
import android.content.res.ColorStateList;
import android.content.res.Resources;
import android.graphics.Rect;
import android.graphics.drawable.GradientDrawable;
import android.text.TextWatcher;
import android.util.AttributeSet;
import android.view.MotionEvent;
import android.view.TouchDelegate;
import android.view.View;
import android.view.accessibility.AccessibilityNodeInfo;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;

import androidx.annotation.ColorInt;
import androidx.annotation.ColorRes;
import androidx.annotation.StringRes;
import androidx.core.graphics.drawable.DrawableCompat;
import androidx.core.widget.ImageViewCompat;

import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.tab_ui.R;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupColorPickerUtils;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.widget.ButtonCompat;

/** Toolbar used in the tab grid dialog see {@link TabGridDialogCoordinator}. */
@NullMarked
public class TabGridDialogToolbarView extends FrameLayout {
    // This is equal to the animation duration of toolbar menu hiding.
    private static final int SHOW_KEYBOARD_DELAY_MS = 150;

    private ImageView mNewTabButton;
    private ImageView mBackButton;
    private ImageView mMenuButton;
    private EditText mTitleTextView;
    private LinearLayout mMainContent;
    private FrameLayout mColorIconContainer;
    private ImageView mColorIcon;
    private @MonotonicNonNull FrameLayout mShareButtonContainer;
    private @MonotonicNonNull ButtonCompat mShareButton;
    private @Nullable FrameLayout mImageTilesContainer;
    private boolean mNeedsKeyboardShow;
    private boolean mNeedsFocus;
    private @Nullable KeyboardVisibilityDelegate mKeyboardVisibilityDelegate;
    private @Nullable KeyboardVisibilityDelegate mListeningKeyboardVisibilityDelegate;

    private final KeyboardVisibilityDelegate.KeyboardVisibilityListener
            mKeyboardVisibilityListener =
                    new KeyboardVisibilityDelegate.KeyboardVisibilityListener() {
                        @Override
                        public void keyboardObscuringChanged(boolean isObscuring) {
                            if (isObscuring) {
                                cancelPendingKeyboardShow();
                            }
                        }
                    };

    private final Runnable mShowKeyboardRunnable =
            () -> {
                if (!mTitleTextView.isFocused() && !mNeedsFocus) {
                    cancelPendingKeyboardShow();
                    return;
                }
                if (hasWindowFocus()) {
                    cancelPendingKeyboardShow();
                    KeyboardVisibilityDelegate delegate = getKeyboardVisibilityDelegate();
                    if (!delegate.isKeyboardObscuring(mTitleTextView)) {
                        delegate.showKeyboard(mTitleTextView);
                    }
                } else {
                    mNeedsKeyboardShow = true;
                }
            };

    public TabGridDialogToolbarView(Context context, AttributeSet attrs) {
        super(context, attrs);
    }

    @Override
    protected void onFinishInflate() {
        super.onFinishInflate();

        mBackButton = findViewById(R.id.toolbar_back_button);
        mNewTabButton = findViewById(R.id.toolbar_new_tab_button);
        mMenuButton = findViewById(R.id.toolbar_menu_button);
        mTitleTextView = (EditText) findViewById(R.id.title);
        mTitleTextView.setAccessibilityDelegate(
                new View.AccessibilityDelegate() {
                    @Override
                    public void onInitializeAccessibilityNodeInfo(
                            View host, AccessibilityNodeInfo info) {
                        super.onInitializeAccessibilityNodeInfo(host, info);
                        String originalText =
                                info.getText() == null ? "" : info.getText().toString();
                        info.setText(
                                getContext()
                                        .getString(
                                                R.string.accessibility_tab_group_title_field,
                                                originalText));
                    }
                });
        mMainContent = findViewById(R.id.main_content);
        mColorIconContainer = findViewById(R.id.tab_group_color_icon_container);
        mColorIcon = findViewById(R.id.tab_group_color_icon);
        mShareButtonContainer = findViewById(R.id.share_button_container);
        mShareButton = findViewById(R.id.share_button);
        mImageTilesContainer = findViewById(R.id.image_tiles_container);
    }

    @Override
    @SuppressLint("ClickableViewAccessibility")
    public boolean onTouchEvent(MotionEvent motionEvent) {
        super.onTouchEvent(motionEvent);
        // Prevent touch events from "falling through" to views below.
        return true;
    }

    void setBackButtonOnClickListener(OnClickListener listener) {
        mBackButton.setOnClickListener(listener);
    }

    void setNewTabButtonOnClickListener(OnClickListener listener) {
        mNewTabButton.setOnClickListener(listener);
    }

    void setMenuButtonOnClickListener(OnClickListener listener) {
        mMenuButton.setOnClickListener(listener);
    }

    void setTitleTextOnChangedListener(TextWatcher textWatcher) {
        mTitleTextView.addTextChangedListener(textWatcher);
    }

    void setTitleTextOnFocusChangeListener(OnFocusChangeListener listener) {
        mTitleTextView.setOnFocusChangeListener(listener);
    }

    void setTitleCursorVisibility(boolean isVisible) {
        mTitleTextView.setCursorVisible(isVisible);
    }

    void updateTitleTextFocus(boolean shouldFocus) {
        mNeedsFocus = shouldFocus && !hasWindowFocus();
        if (mTitleTextView.isFocused() == shouldFocus) return;
        if (shouldFocus) {
            mTitleTextView.requestFocus();
        } else {
            clearTitleTextFocus();
        }
    }

    @Override
    public void onWindowFocusChanged(boolean hasWindowFocus) {
        super.onWindowFocusChanged(hasWindowFocus);
        if (hasWindowFocus) {
            if (mNeedsFocus) {
                mNeedsFocus = false;
                mTitleTextView.requestFocus();
            }
            if (mNeedsKeyboardShow) {
                mNeedsKeyboardShow = false;
                removeCallbacks(mShowKeyboardRunnable);
                post(mShowKeyboardRunnable);
            }
        }
    }

    void setKeyboardVisibilityDelegate(KeyboardVisibilityDelegate keyboardVisibilityDelegate) {
        mKeyboardVisibilityDelegate = keyboardVisibilityDelegate;
    }

    private KeyboardVisibilityDelegate getKeyboardVisibilityDelegate() {
        return mKeyboardVisibilityDelegate != null
                ? mKeyboardVisibilityDelegate
                : KeyboardVisibilityDelegate.getInstance();
    }

    private void cancelPendingKeyboardShow() {
        removeCallbacks(mShowKeyboardRunnable);
        mNeedsKeyboardShow = false;
        if (mListeningKeyboardVisibilityDelegate != null) {
            mListeningKeyboardVisibilityDelegate.removeKeyboardVisibilityListener(
                    mKeyboardVisibilityListener);
            mListeningKeyboardVisibilityDelegate = null;
        }
    }

    @Override
    protected void onDetachedFromWindow() {
        super.onDetachedFromWindow();
        cancelPendingKeyboardShow();
        mNeedsFocus = false;
    }

    void updateKeyboardVisibility(boolean shouldShow) {
        cancelPendingKeyboardShow();
        if (shouldShow) {
            KeyboardVisibilityDelegate delegate = getKeyboardVisibilityDelegate();
            if (delegate.isKeyboardObscuring(mTitleTextView)) return;
            mListeningKeyboardVisibilityDelegate = delegate;
            delegate.addKeyboardVisibilityListener(mKeyboardVisibilityListener);
            postDelayed(mShowKeyboardRunnable, SHOW_KEYBOARD_DELAY_MS);
        } else {
            hideKeyboard();
        }
    }

    void clearTitleTextFocus() {
        mTitleTextView.clearFocus();
    }

    void hideKeyboard() {
        getKeyboardVisibilityDelegate().hideKeyboard(this);
    }

    void setTitle(String title) {
        mTitleTextView.setText(title);
    }

    void setIsIncognito(boolean isIncognito) {
        @ColorRes
        int tintListRes =
                isIncognito
                        ? R.color.default_icon_color_light_tint_list
                        : R.color.default_icon_color_tint_list;
        ColorStateList tintList = getContext().getColorStateList(tintListRes);
        setTint(tintList);
    }

    void setContentBackgroundColor(int color) {
        mMainContent.setBackgroundColor(color);
    }

    void setTint(@Nullable ColorStateList tint) {
        ImageViewCompat.setImageTintList(mBackButton, tint);
        ImageViewCompat.setImageTintList(mNewTabButton, tint);
        if (mTitleTextView != null) mTitleTextView.setTextColor(tint);
        if (mMenuButton != null) {
            ImageViewCompat.setImageTintList(mMenuButton, tint);
        }
    }

    void setBackgroundColorTint(int color) {
        DrawableCompat.setTint(getBackground(), color);
    }

    /** Setup the drawable in the left button. */
    void setBackButtonDrawableId(int drawableId) {
        mBackButton.setImageResource(drawableId);
    }

    /** Set the content description of the left button. */
    void setBackButtonContentDescription(String string) {
        mBackButton.setContentDescription(string);
    }

    /** Set the content description of the right button. */
    void setNewTabButtonContentDescription(String string) {
        mNewTabButton.setContentDescription(string);
    }

    void setImageTilesVisibility(boolean isVisible) {
        if (mImageTilesContainer == null) return;

        mImageTilesContainer.setVisibility(isVisible ? View.VISIBLE : View.GONE);
    }

    void setShareButtonVisibility(boolean isVisible) {
        if (mShareButtonContainer == null || mShareButton == null) return;
        mShareButtonContainer.setVisibility(isVisible ? View.VISIBLE : View.GONE);
        if (isVisible) {
            // Post this so that getHitRect() returns the correct size as by
            // default the view is GONE.
            mShareButtonContainer.post(
                    () -> {
                        Rect rect = new Rect();
                        mShareButton.getHitRect(rect);
                        Resources res = mShareButton.getContext().getResources();
                        int delta =
                                res.getDimensionPixelSize(R.dimen.min_touch_target_size)
                                        - rect.height();
                        if (delta > 0) {
                            int halfDelta = Math.round(delta / 2.0f);
                            rect.top -= halfDelta;
                            rect.bottom += halfDelta;
                        }
                        mShareButtonContainer.setTouchDelegate(
                                new TouchDelegate(rect, mShareButton));
                    });
        }
    }

    void setShareButtonStringRes(@StringRes int stringRes) {
        if (mShareButtonContainer == null || mShareButton == null) return;

        stringRes =
                stringRes != Resources.ID_NULL ? stringRes : R.string.tab_grid_share_button_text;
        mShareButton.setText(stringRes);
    }

    void setShareButtonClickListener(OnClickListener listener) {
        if (mShareButton == null) return;
        mShareButton.setOnClickListener(listener);
    }

    void setImageTilesClickListener(OnClickListener listener) {
        if (mImageTilesContainer == null) return;
        mImageTilesContainer.setOnClickListener(listener);
    }

    /** Set the color icon of type {@link TabGroupColorId} on the tab group card view. */
    void setColorIconColor(@TabGroupColorId int colorId, boolean isIncognito) {
        mColorIconContainer.setVisibility(View.VISIBLE);
        final @ColorInt int color =
                TabGroupColorPickerUtils.getTabGroupColorPickerItemColor(
                        getContext(), colorId, isIncognito);

        GradientDrawable gradientDrawable = (GradientDrawable) mColorIcon.getBackground();
        gradientDrawable.setColor(color);

        // Set accessibility content for the color icon.
        Resources res = getContext().getResources();
        final @StringRes int colorDescRes =
                TabGroupColorPickerUtils.getTabGroupColorPickerItemColorAccessibilityString(
                        colorId);
        String colorDesc = res.getString(colorDescRes);
        String contentDescription =
                res.getString(R.string.accessibility_tab_group_color_icon_description, colorDesc);
        mColorIconContainer.setContentDescription(contentDescription);
    }

    void setColorIconOnClickListener(OnClickListener listener) {
        mColorIconContainer.setOnClickListener(listener);
    }
}
