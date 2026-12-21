// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_COMMON_ANDROID_SURFACE_WRAPPER_H_
#define CONTENT_COMMON_ANDROID_SURFACE_WRAPPER_H_

#include "content/public/android/content_main_dex_jni/SurfaceWrapper_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/gl/android/scoped_java_surface_control.h"

namespace content {

jni_zero::ScopedJavaLocalRef<JSurfaceWrapper> JNI_SurfaceWrapper_create(
    JNIEnv* env,
    jni_zero::JavaRef<JSurface> surface,
    bool canBeUsedWithSurfaceControl,
    jni_zero::JavaRef<JInputTransferToken> browserInputToken);

jni_zero::ScopedJavaLocalRef<JSurfaceWrapper> JNI_SurfaceWrapper_create(
    JNIEnv* env,
    jni_zero::JavaRef<JSurface> surface,
    bool canBeUsedWithSurfaceControl);

jni_zero::ScopedJavaLocalRef<JSurfaceWrapper>
JNI_SurfaceWrapper_createFromSurfaceControl(
    JNIEnv* env,
    gl::ScopedJavaSurfaceControl surface_control);

bool JNI_SurfaceWrapper_canBeUsedWithSurfaceControl(
    JNIEnv* env,
    jni_zero::JavaRef<JSurfaceWrapper> obj);

bool JNI_SurfaceWrapper_getWrapsSurface(JNIEnv* env,
                                        jni_zero::JavaRef<JSurfaceWrapper> obj);

jni_zero::ScopedJavaLocalRef<JSurface> JNI_SurfaceWrapper_takeSurface(
    JNIEnv* env,
    jni_zero::JavaRef<JSurfaceWrapper> obj);

jni_zero::ScopedJavaLocalRef<JSurfaceControl>
JNI_SurfaceWrapper_takeSurfaceControl(JNIEnv* env,
                                      jni_zero::JavaRef<JSurfaceWrapper> obj);

jni_zero::ScopedJavaLocalRef<JInputTransferToken>
JNI_SurfaceWrapper_getBrowserInputToken(JNIEnv* env,
                                        jni_zero::JavaRef<JSurfaceWrapper> obj);

}  // namespace content

#endif  // CONTENT_COMMON_ANDROID_SURFACE_WRAPPER_H_
