// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/compositor/scene_layer/solid_color_scene_layer.h"

#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/chrome_jni_headers/SolidColorSceneLayer_jni.h"

namespace android {

SolidColorSceneLayer::SolidColorSceneLayer(JNIEnv* env,
                                           jni_zero::JavaRef<JSceneLayer> jobj)
    : SceneLayer(env, jobj), background_color_(SK_ColorWHITE) {}

SolidColorSceneLayer::~SolidColorSceneLayer() = default;

bool SolidColorSceneLayer::ShouldShowBackground() {
  return true;
}

SkColor SolidColorSceneLayer::GetBackgroundColor() {
  return background_color_;
}

void SolidColorSceneLayer::SetBackgroundColor(int32_t background_color) {
  background_color_ = static_cast<SkColor>(background_color);
}

static jni_zero::JniRawPtr<SolidColorSceneLayer> JNI_SolidColorSceneLayer_Init(
    JNIEnv* env,
    jni_zero::JavaRef<JSolidColorSceneLayer> jobj) {
  // This binds to the Java jobject and gives it ownership.
  // `SolidColorSceneLayer` extends `SceneLayer`; JNI mirrors are flat.
  return jni_zero::MakeRaw(
      new SolidColorSceneLayer(env, jobj.As<JSceneLayer>()));
}

}  // namespace android

DEFINE_JNI(SolidColorSceneLayer)
