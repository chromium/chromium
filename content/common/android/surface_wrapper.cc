// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/common/android/surface_wrapper.h"

#include "base/check.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "content/public/android/content_main_dex_jni/SurfaceWrapper_jni.h"

namespace content {

jni_zero::ScopedJavaLocalRef<JSurfaceWrapper> JNI_SurfaceWrapper_create(
    JNIEnv* env,
    jni_zero::JavaRef<JSurface> surface,
    bool canBeUsedWithSurfaceControl,
    jni_zero::JavaRef<JInputTransferToken> browserInputToken) {
  return Java_SurfaceWrapper_create(env, surface, canBeUsedWithSurfaceControl,
                                    browserInputToken);
}

jni_zero::ScopedJavaLocalRef<JSurfaceWrapper> JNI_SurfaceWrapper_create(
    JNIEnv* env,
    jni_zero::JavaRef<JSurface> surface,
    bool canBeUsedWithSurfaceControl) {
  return Java_SurfaceWrapper_create(env, surface, canBeUsedWithSurfaceControl);
}

jni_zero::ScopedJavaLocalRef<JSurfaceWrapper>
JNI_SurfaceWrapper_createFromSurfaceControl(
    JNIEnv* env,
    gl::ScopedJavaSurfaceControl surface_control) {
  bool release_on_destroy = false;
  auto java_surface_control =
      surface_control.TakeJavaSurfaceControl(release_on_destroy);
  CHECK(!release_on_destroy);
  return Java_SurfaceWrapper_createFromSurfaceControl(env,
                                                      java_surface_control);
}

bool JNI_SurfaceWrapper_canBeUsedWithSurfaceControl(
    JNIEnv* env,
    jni_zero::JavaRef<JSurfaceWrapper> obj) {
  return Java_SurfaceWrapper_canBeUsedWithSurfaceControl(env, obj);
}

bool JNI_SurfaceWrapper_getWrapsSurface(
    JNIEnv* env,
    jni_zero::JavaRef<JSurfaceWrapper> obj) {
  return Java_SurfaceWrapper_getWrapsSurface(env, obj);
}

jni_zero::ScopedJavaLocalRef<JSurface> JNI_SurfaceWrapper_takeSurface(
    JNIEnv* env,
    jni_zero::JavaRef<JSurfaceWrapper> obj) {
  return Java_SurfaceWrapper_takeSurface(env, obj);
}

jni_zero::ScopedJavaLocalRef<JSurfaceControl>
JNI_SurfaceWrapper_takeSurfaceControl(JNIEnv* env,
                                      jni_zero::JavaRef<JSurfaceWrapper> obj) {
  return Java_SurfaceWrapper_takeSurfaceControl(env, obj);
}

jni_zero::ScopedJavaLocalRef<JInputTransferToken>
JNI_SurfaceWrapper_getBrowserInputToken(
    JNIEnv* env,
    jni_zero::JavaRef<JSurfaceWrapper> obj) {
  return Java_SurfaceWrapper_getBrowserInputToken(env, obj);
}

}  // namespace content.

DEFINE_JNI(SurfaceWrapper)
