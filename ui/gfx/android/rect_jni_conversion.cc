// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/gfx/android/rect_jni_conversion.h"

#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "ui/android/ui_jar_jni/RectF_jni.h"
#include "ui/android/ui_jar_jni/Rect_jni.h"

namespace jni_zero {

// static
gfx::Rect FromJniTrait<gfx::Rect, JRect>::Convert(JNIEnv* env,
                                                  JavaRef<JRect> j_rect) {
  return gfx::Rect(j_rect->Get_left(env), j_rect->Get_top(env),
                   j_rect->width(env), j_rect->height(env));
}

// static
ScopedJavaLocalRef<JRect> ToJniTrait<JRect, gfx::Rect>::Convert(
    JNIEnv* env,
    const gfx::Rect& rect) {
  return RectJni::New(env, rect.x(), rect.y(), rect.right(), rect.bottom());
}

// static
gfx::RectF FromJniTrait<gfx::RectF, JRectF>::Convert(JNIEnv* env,
                                                     JavaRef<JRectF> j_rect) {
  return gfx::RectF(j_rect->Get_left(env), j_rect->Get_top(env),
                    j_rect->width(env), j_rect->height(env));
}

// static
ScopedJavaLocalRef<JRectF> ToJniTrait<JRectF, gfx::RectF>::Convert(
    JNIEnv* env,
    const gfx::RectF& rect) {
  return RectFJni::New(env, rect.x(), rect.y(), rect.right(), rect.bottom());
}

}  // namespace jni_zero
