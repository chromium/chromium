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

// Qualified to avoid colliding with org.chromium.gfx.mojom.Rect/RectF.
template <>
struct COMPONENT_EXPORT(GFX)
    FromJniTrait<gfx::Rect, ::JNI::android::graphics::JRect> {
  static gfx::Rect Convert(JNIEnv* env,
                           JavaRef<::JNI::android::graphics::JRect> j_rect);
};

template <>
struct COMPONENT_EXPORT(GFX)
    ToJniTrait<::JNI::android::graphics::JRect, gfx::Rect> {
  static ScopedJavaLocalRef<::JNI::android::graphics::JRect> Convert(
      JNIEnv* env,
      const gfx::Rect& rect);
};

template <>
struct COMPONENT_EXPORT(GFX)
    FromJniTrait<gfx::RectF, ::JNI::android::graphics::JRectF> {
  static gfx::RectF Convert(JNIEnv* env,
                            JavaRef<::JNI::android::graphics::JRectF> j_rect);
};

template <>
struct COMPONENT_EXPORT(GFX)
    ToJniTrait<::JNI::android::graphics::JRectF, gfx::RectF> {
  static ScopedJavaLocalRef<::JNI::android::graphics::JRectF> Convert(
      JNIEnv* env,
      const gfx::RectF& rect);
};

}  // namespace jni_zero

#endif  // UI_GFX_ANDROID_RECT_JNI_CONVERSION_H_
