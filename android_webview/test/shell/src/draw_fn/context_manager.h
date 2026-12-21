// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ANDROID_WEBVIEW_TEST_SHELL_SRC_DRAW_FN_CONTEXT_MANAGER_H_
#define ANDROID_WEBVIEW_TEST_SHELL_SRC_DRAW_FN_CONTEXT_MANAGER_H_

#include <jni.h>

#include "android_webview/test/draw_fn_impl_jni_headers/ContextManager_shared_jni.h"
#include "android_webview/test/shell/src/draw_fn/overlays_manager.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/gl/android/scoped_a_native_window.h"
#include "ui/gl/android/scoped_java_surface.h"

namespace draw_fn {

class ContextManager {
 public:
  ContextManager();
  virtual ~ContextManager();

  void SetSurface(JNIEnv* env,
                  jni_zero::JavaRef<JSurface> surface,
                  int width,
                  int height);
  virtual void ResizeSurface(JNIEnv* env, int width, int height) = 0;
  void SetOverlaysSurface(JNIEnv* env, jni_zero::JavaRef<JSurface> surface);
  void Sync(JNIEnv* env, int functor, bool apply_force_dark);
  virtual jni_zero::ScopedJavaLocalRef<jintArray> Draw(
      JNIEnv* env,
      int width,
      int height,
      int scroll_x,
      int scroll_y,
      bool readback_quadrants) = 0;

 protected:
  void CreateContext(JNIEnv* env,
                     jni_zero::JavaRef<JSurface> surface,
                     int width,
                     int height);
  virtual void DoCreateContext(JNIEnv* env, int width, int height) = 0;
  virtual void DestroyContext() = 0;
  virtual void CurrentFunctorChanged() = 0;

  gl::ScopedJavaSurface java_surface_;
  gl::ScopedANativeWindow native_window_;

  int current_functor_ = 0;

  OverlaysManager overlays_manager_;
};

}  // namespace draw_fn

#endif  // ANDROID_WEBVIEW_TEST_SHELL_SRC_DRAW_FN_CONTEXT_MANAGER_H_
