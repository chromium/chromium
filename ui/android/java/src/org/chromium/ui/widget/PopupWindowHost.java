// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.widget;

import android.graphics.drawable.Drawable;
import android.view.View;
import android.view.View.OnTouchListener;
import android.widget.PopupWindow;
import android.widget.PopupWindow.OnDismissListener;

import androidx.annotation.StyleRes;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

/**
 * The window an {@link AnchoredPopupWindow} shows its content in, e.g. {@link ChromePopupWindow}.
 */
@NullMarked
interface PopupWindowHost {
    /** See {@link PopupWindow#setContentView(View)}. */
    void setContentView(@Nullable View contentView);

    /** See {@link PopupWindow#getContentView()}. */
    @Nullable View getContentView();

    /** See {@link PopupWindow#setBackgroundDrawable(Drawable)}. */
    void setBackgroundDrawable(@Nullable Drawable background);

    /** See {@link PopupWindow#getBackground()}. */
    @Nullable Drawable getBackground();

    /** See {@link PopupWindow#setWidth(int)}. */
    void setWidth(int width);

    /** See {@link PopupWindow#setHeight(int)}. */
    void setHeight(int height);

    /** See {@link PopupWindow#setElevation(float)}. */
    void setElevation(float elevation);

    /** See {@link PopupWindow#setAnimationStyle(int)}. */
    void setAnimationStyle(@StyleRes int animationStyle);

    /** See {@link PopupWindow#setFocusable(boolean)}. */
    void setFocusable(boolean focusable);

    /** See {@link PopupWindow#setTouchable(boolean)}. */
    void setTouchable(boolean touchable);

    /** See {@link PopupWindow#setOutsideTouchable(boolean)}. */
    void setOutsideTouchable(boolean touchable);

    /** See {@link PopupWindow#setTouchModal(boolean)}. */
    void setTouchModal(boolean touchModal);

    /** See {@link PopupWindow#isTouchModal()}. */
    boolean isTouchModal();

    /** See {@link PopupWindow#setInputMethodMode(int)}. */
    void setInputMethodMode(int mode);

    /** See {@link PopupWindow#setSoftInputMode(int)}. */
    void setSoftInputMode(int mode);

    /** See {@link PopupWindow#getSoftInputMode()}. */
    int getSoftInputMode();

    /** See {@link PopupWindow#setClippingEnabled(boolean)}. */
    void setClippingEnabled(boolean enabled);

    /** See {@link PopupWindow#setWindowLayoutType(int)}. */
    void setWindowLayoutType(int layoutType);

    /** See {@link ChromePopupWindow#setAllowOverlapCaptionBar(boolean)}. */
    void setAllowOverlapCaptionBar(boolean allow);

    /** See {@link PopupWindow#setTouchInterceptor(OnTouchListener)}. */
    void setTouchInterceptor(@Nullable OnTouchListener l);

    /** See {@link PopupWindow#setOnDismissListener(OnDismissListener)}. */
    void setOnDismissListener(@Nullable OnDismissListener onDismissListener);

    /** See {@link PopupWindow#showAtLocation(View, int, int, int)}. */
    void showAtLocation(View parent, int gravity, int x, int y);

    /** See {@link PopupWindow#update()}. */
    void update();

    /** See {@link PopupWindow#update(int, int, int, int)}. */
    void update(int x, int y, int width, int height);

    /** See {@link PopupWindow#dismiss()}. */
    void dismiss();

    /** See {@link PopupWindow#isShowing()}. */
    boolean isShowing();
}
