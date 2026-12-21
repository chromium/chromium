// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/popup_touch_handle_drawable.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "android_webview/browser_jni_headers/PopupTouchHandleDrawable_jni.h"

using jni_zero::ScopedJavaLocalRef;

namespace android_webview {

PopupTouchHandleDrawable::PopupTouchHandleDrawable(
    JNIEnv* env,
    jni_zero::JavaRef<JPopupTouchHandleDrawable> obj)
    : java_ref_(env, obj),
      drawable_horizontal_padding_ratio_(
          Java_PopupTouchHandleDrawable_getHorizontalPaddingRatio(env)) {
  DCHECK(obj);
}

PopupTouchHandleDrawable::~PopupTouchHandleDrawable() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  ScopedJavaLocalRef<JPopupTouchHandleDrawable> obj = java_ref_.get(env);
  if (obj)
    Java_PopupTouchHandleDrawable_destroy(env, obj);
}

void PopupTouchHandleDrawable::SetEnabled(bool enabled) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  ScopedJavaLocalRef<JPopupTouchHandleDrawable> obj = java_ref_.get(env);
  if (!obj)
    return;
  if (enabled)
    Java_PopupTouchHandleDrawable_show(env, obj);
  else
    Java_PopupTouchHandleDrawable_hide(env, obj);
}

void PopupTouchHandleDrawable::SetOrientation(
    ui::TouchHandleOrientation orientation,
    bool mirror_vertical,
    bool mirror_horizontal) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  ScopedJavaLocalRef<JPopupTouchHandleDrawable> obj = java_ref_.get(env);
  if (obj) {
    Java_PopupTouchHandleDrawable_setOrientation(
        env, obj, static_cast<int>(orientation), mirror_vertical,
        mirror_horizontal);
  }
}

void PopupTouchHandleDrawable::SetOrigin(const gfx::PointF& origin) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  ScopedJavaLocalRef<JPopupTouchHandleDrawable> obj = java_ref_.get(env);
  if (obj) {
    Java_PopupTouchHandleDrawable_setOrigin(env, obj, origin.x(), origin.y());
  }
}

void PopupTouchHandleDrawable::SetAlpha(float alpha) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  ScopedJavaLocalRef<JPopupTouchHandleDrawable> obj = java_ref_.get(env);
  bool visible = alpha > 0;
  if (obj)
    Java_PopupTouchHandleDrawable_setVisible(env, obj, visible);
}

gfx::RectF PopupTouchHandleDrawable::GetVisibleBounds() const {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  ScopedJavaLocalRef<JPopupTouchHandleDrawable> obj = java_ref_.get(env);
  if (!obj)
    return gfx::RectF();
  return gfx::RectF(
      Java_PopupTouchHandleDrawable_getOriginXDip(env, obj),
      Java_PopupTouchHandleDrawable_getOriginYDip(env, obj),
      Java_PopupTouchHandleDrawable_getVisibleWidthDip(env, obj),
      Java_PopupTouchHandleDrawable_getVisibleHeightDip(env, obj));
}

float PopupTouchHandleDrawable::GetDrawableHorizontalPaddingRatio() const {
  return drawable_horizontal_padding_ratio_;
}

}  // namespace android_webview

DEFINE_JNI(PopupTouchHandleDrawable)
