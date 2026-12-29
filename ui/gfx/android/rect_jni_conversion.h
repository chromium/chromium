// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_GFX_ANDROID_RECT_JNI_CONVERSION_H_
#define UI_GFX_ANDROID_RECT_JNI_CONVERSION_H_

#include <jni.h>

#include "base/component_export.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/ui_jar_jni/RectF_shared_jni.h"
#include "ui/android/ui_jar_jni/Rect_shared_jni.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"

namespace jni_zero {

template <>
struct COMPONENT_EXPORT(GFX) FromJniTrait<gfx::Rect, JRect> {
  static gfx::Rect Convert(JNIEnv* env, JavaRef<JRect> j_rect);
};

template <>
struct COMPONENT_EXPORT(GFX) ToJniTrait<JRect, gfx::Rect> {
  static ScopedJavaLocalRef<JRect> Convert(JNIEnv* env, const gfx::Rect& rect);
};

template <>
struct COMPONENT_EXPORT(GFX) FromJniTrait<gfx::RectF, JRectF> {
  static gfx::RectF Convert(JNIEnv* env, JavaRef<JRectF> j_rect);
};

template <>
struct COMPONENT_EXPORT(GFX) ToJniTrait<JRectF, gfx::RectF> {
  static ScopedJavaLocalRef<JRectF> Convert(JNIEnv* env,
                                            const gfx::RectF& rect);
};

}  // namespace jni_zero

#endif  // UI_GFX_ANDROID_RECT_JNI_CONVERSION_H_
