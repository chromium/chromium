// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_WEBXR_ANDROID_XR_SESSION_COORDINATOR_H_
#define COMPONENTS_WEBXR_ANDROID_XR_SESSION_COORDINATOR_H_

#include <jni.h>

#include "base/functional/callback.h"
#include "components/webxr/android/xr_jni_headers/XrSessionCoordinator_shared_jni.h"
#include "device/vr/android/xr_java_coordinator.h"
#include "third_party/jni_zero/jni_zero.h"

namespace webxr {

using ActivityReadyCallback =
    base::OnceCallback<void(jni_zero::JavaRef<jobject> activity)>;

class XrSessionCoordinator : public device::XrJavaCoordinator {
 public:
  // Used to return the ContextUtils.applicationContext, which may not be the
  // activity.
  static jni_zero::ScopedJavaLocalRef<jobject> GetApplicationContext();

  // Used to query the current Activity from the specified WebContents.
  static jni_zero::ScopedJavaLocalRef<jobject> GetActivity(
      jni_zero::ScopedJavaLocalRef<jobject> web_contents);

  explicit XrSessionCoordinator();
  ~XrSessionCoordinator() override;

  // XrJavaCoordinator:
  void RequestArSession(
      network::RendererProcessId render_process_id,
      int render_frame_id,
      bool use_overlay,
      bool can_render_dom_content,
      const device::CompositorDelegateProvider& compositor_delegate_provider,
      device::SurfaceReadyCallback ready_callback,
      device::SurfaceTouchCallback touch_callback,
      device::JavaShutdownCallback destroyed_callback) override;
  void RequestVrSession(
      network::RendererProcessId render_process_id,
      int render_frame_id,
      const device::CompositorDelegateProvider& compositor_delegate_provider,
      device::SurfaceReadyCallback ready_callback,
      device::SurfaceTouchCallback touch_callback,
      device::JavaShutdownCallback destroyed_callback,
      device::XrSessionButtonTouchedCallback button_touched_callback) override;
  void EndSession() override;
  void EndSession(device::JavaShutdownCallback destroyed_callback) override;
  bool EnsureARCoreLoaded() override;
  jni_zero::ScopedJavaLocalRef<JContext> GetCurrentActivityContext() override;
  jni_zero::ScopedJavaLocalRef<jobject> GetActivityFrom(
      network::RendererProcessId render_process_id,
      int render_frame_id) override;

  void RequestXrSession(network::RendererProcessId render_process_id,
                        int render_frame_id,
                        bool needs_separate_activity,
                        ActivityReadyCallback ready_callback,
                        device::JavaShutdownCallback shutdown_callback);

  // Methods called from the Java side.
  void OnDrawingSurfaceReady(JNIEnv* env,
                             jni_zero::JavaRef<JSurface> surface,
                             jni_zero::JavaRef<JWindowAndroid> root_window,
                             int rotation,
                             int width,
                             int height);
  void OnDrawingSurfaceTouch(JNIEnv* env,
                             bool primary,
                             bool touching,
                             int32_t pointer_id,
                             float x,
                             float y);
  void OnJavaShutdown(JNIEnv* env);
  void OnXrSessionButtonTouched(JNIEnv* env);
  void OnXrHostActivityReady(JNIEnv* env, jni_zero::JavaRef<jobject> activity);

 private:
  jni_zero::ScopedJavaGlobalRef<jobject> j_xr_session_coordinator_;

  device::SurfaceReadyCallback surface_ready_callback_;
  device::SurfaceTouchCallback surface_touch_callback_;
  device::JavaShutdownCallback java_shutdown_callback_;
  device::XrSessionButtonTouchedCallback xr_button_touched_callback_;
  ActivityReadyCallback activity_ready_callback_;
};

}  // namespace webxr

#endif  // COMPONENTS_WEBXR_ANDROID_XR_SESSION_COORDINATOR_H_
