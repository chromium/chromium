// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/webxr/android/xr_session_coordinator.h"

#include <jni.h>

#include <memory>
#include <utility>

#include "base/android/jni_string.h"
#include "base/check.h"
#include "base/logging.h"
#include "components/webxr/android/webxr_utils.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/common/child_process_id_util.h"
#include "device/vr/android/compositor_delegate_provider.h"
#include "device/vr/buildflags/buildflags.h"
#include "gpu/ipc/common/gpu_surface_tracker.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/window_android.h"
#include "ui/gl/android/scoped_a_native_window.h"
#include "ui/gl/android/scoped_java_surface.h"

#if BUILDFLAG(ENABLE_ARCORE)
#include "base/android/bundle_utils.h"
#include "device/vr/android/arcore/arcore_shim.h"
#endif

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/webxr/android/xr_jni_headers/XrSessionCoordinator_jni.h"

using jni_zero::AttachCurrentThread;
using jni_zero::ScopedJavaLocalRef;

namespace webxr {

XrSessionCoordinator::XrSessionCoordinator() {
  JNIEnv* env = AttachCurrentThread();
  if (!env) {
    return;
  }
  ScopedJavaLocalRef<JXrSessionCoordinator> j_xr_session_coordinator =
      XrSessionCoordinatorJni::create(env, jni_zero::MakeRaw(this));
  if (j_xr_session_coordinator.is_null()) {
    return;
  }
  j_xr_session_coordinator_.Reset(j_xr_session_coordinator);
}

XrSessionCoordinator::~XrSessionCoordinator() {
  JNIEnv* env = AttachCurrentThread();
  j_xr_session_coordinator_->onNativeDestroy(env);
}

void XrSessionCoordinator::RequestArSession(
    network::RendererProcessId render_process_id,
    int render_frame_id,
    bool use_overlay,
    bool can_render_dom_content,
    const device::CompositorDelegateProvider& compositor_delegate_provider,
    device::SurfaceReadyCallback ready_callback,
    device::SurfaceTouchCallback touch_callback,
    device::JavaShutdownCallback destroyed_callback) {
  DVLOG(1) << __func__;
  JNIEnv* env = AttachCurrentThread();

  surface_ready_callback_ = std::move(ready_callback);
  surface_touch_callback_ = std::move(touch_callback);
  java_shutdown_callback_ = std::move(destroyed_callback);

  // `device::CompositorDelegateProvider` is type-erased because //device cannot
  // depend on //components.
  j_xr_session_coordinator_->startArSession(
      env,
      compositor_delegate_provider.GetJavaObject()
          .As<JArCompositorDelegateProvider>(),
      webxr::GetJavaWebContents(content::GlobalRenderFrameHostId(
          content::ToChildProcessId(render_process_id), render_frame_id)),
      use_overlay, can_render_dom_content);
}

void XrSessionCoordinator::RequestVrSession(
    network::RendererProcessId render_process_id,
    int render_frame_id,
    const device::CompositorDelegateProvider& compositor_delegate_provider,
    device::SurfaceReadyCallback ready_callback,
    device::SurfaceTouchCallback touch_callback,
    device::JavaShutdownCallback destroyed_callback,
    device::XrSessionButtonTouchedCallback button_touched_callback) {
  DVLOG(1) << __func__;
  JNIEnv* env = AttachCurrentThread();

  surface_ready_callback_ = std::move(ready_callback);
  surface_touch_callback_ = std::move(touch_callback);
  java_shutdown_callback_ = std::move(destroyed_callback);
  xr_button_touched_callback_ = std::move(button_touched_callback);

  // `device::CompositorDelegateProvider` is type-erased because //device cannot
  // depend on //components.
  j_xr_session_coordinator_->startVrSession(
      env,
      compositor_delegate_provider.GetJavaObject()
          .As<JVrCompositorDelegateProvider>(),
      webxr::GetJavaWebContents(content::GlobalRenderFrameHostId(
          content::ToChildProcessId(render_process_id), render_frame_id)));
}

void XrSessionCoordinator::RequestXrSession(
    network::RendererProcessId render_process_id,
    int render_frame_id,
    bool needs_separate_activity,
    ActivityReadyCallback ready_callback,
    device::JavaShutdownCallback shutdown_callback) {
  DVLOG(1) << __func__
           << ": needs_separate_activity=" << needs_separate_activity;
  JNIEnv* env = AttachCurrentThread();

  activity_ready_callback_ = std::move(ready_callback);
  java_shutdown_callback_ = std::move(shutdown_callback);

  j_xr_session_coordinator_->startXrSession(
      env,
      webxr::GetJavaWebContents(content::GlobalRenderFrameHostId(
          content::ToChildProcessId(render_process_id), render_frame_id)),
      needs_separate_activity);
}

void XrSessionCoordinator::EndSession() {
  // A default constructed callback is null.
  EndSession(device::JavaShutdownCallback());
}

void XrSessionCoordinator::EndSession(
    device::JavaShutdownCallback shutdown_callback) {
  DVLOG(1) << __func__;
  JNIEnv* env = AttachCurrentThread();

  if (shutdown_callback) {
    java_shutdown_callback_ = std::move(shutdown_callback);
  }

  j_xr_session_coordinator_->endSession(env);
}

void XrSessionCoordinator::OnDrawingSurfaceReady(
    jni_zero::JavaRef<JSurface> surface,
    jni_zero::JavaRef<JWindowAndroid> java_root_window,
    int rotation,
    int width,
    int height) {
  DVLOG(1) << __func__ << ": width=" << width << " height=" << height
           << " rotation=" << rotation;
  gl::ScopedJavaSurface scoped_surface(surface, /*auto_release=*/false);
  gl::ScopedANativeWindow window(scoped_surface);
  gpu::SurfaceHandle surface_handle =
      gpu::GpuSurfaceTracker::Get()->AddSurfaceForNativeWidget(
          gpu::SurfaceRecord(std::move(scoped_surface),
                             /*can_be_used_with_surface_control=*/false));
  ui::WindowAndroid* root_window =
      ui::WindowAndroid::FromJavaWindowAndroid(java_root_window);
  display::Display::Rotation display_rotation =
      static_cast<display::Display::Rotation>(rotation);
  surface_ready_callback_.Run(window.a_native_window(), surface_handle,
                              root_window, display_rotation, {width, height});
}

void XrSessionCoordinator::OnDrawingSurfaceTouch(bool primary,
                                                 bool touching,
                                                 int32_t pointer_id,
                                                 float x,
                                                 float y) {
  DVLOG(3) << __func__ << ": pointer_id=" << pointer_id
           << " primary=" << primary << " touching=" << touching;
  surface_touch_callback_.Run(primary, touching, pointer_id, {x, y});
}

void XrSessionCoordinator::OnJavaShutdown() {
  DVLOG(1) << __func__ << ":::";
  if (java_shutdown_callback_) {
    std::move(java_shutdown_callback_).Run();
  }
}

void XrSessionCoordinator::OnXrSessionButtonTouched() {
  DVLOG(1) << __func__ << ":::";
  if (xr_button_touched_callback_) {
    std::move(xr_button_touched_callback_).Run();
  }
}

void XrSessionCoordinator::OnXrHostActivityReady(
    jni_zero::JavaRef<JActivity> activity) {
  DVLOG(1) << __func__;
  if (activity_ready_callback_) {
    std::move(activity_ready_callback_).Run(activity);
  }
}

bool XrSessionCoordinator::EnsureARCoreLoaded() {
#if BUILDFLAG(ENABLE_ARCORE)
  DCHECK(device::IsArCoreSupported());

  // TODO(crbug.com/41414239): Allow loading the ARCore shim by name instead of
  // by absolute path.
  std::string path = base::android::BundleUtils::ResolveLibraryPath(
      /*library_name=*/"arcore_sdk_c", /*split_name=*/"");

  // Crash in debug builds if `path` is empty but handle this situation in
  // release builds. This is done by design - the `path` will be empty only if
  // there was a regression introduced to our gn/gni files w/o causing a build
  // break. In release builds, this approach will result in the site not being
  // able to request an AR session. We need to ensure that both loadable_modules
  // and secondary_abi_loadable_modules are set correctly when building and that
  // we're in the split we expect them to be (currently not passing a split
  // name).
  if (path.empty()) {
    LOG(DFATAL) << "Unable to find path to ARCore SDK library";
    return false;
  }

  return device::LoadArCoreSdk(path);
#else  // BUILDFLAG(ENABLE_ARCORE)
  return false;
#endif
}

ScopedJavaLocalRef<JContext> XrSessionCoordinator::GetCurrentActivityContext() {
  JNIEnv* env = AttachCurrentThread();
  return XrSessionCoordinatorJni::getCurrentActivityContext(env);
}

ScopedJavaLocalRef<JContext> XrSessionCoordinator::GetActivityFrom(
    network::RendererProcessId render_process_id,
    int render_frame_id) {
  // `Activity` extends `Context`.
  return GetActivity(webxr::GetJavaWebContents(content::GlobalRenderFrameHostId(
                         content::ToChildProcessId(render_process_id),
                         render_frame_id)))
      .As<JContext>();
}

// static
ScopedJavaLocalRef<JContext> XrSessionCoordinator::GetApplicationContext() {
  JNIEnv* env = AttachCurrentThread();
  return XrSessionCoordinatorJni::getApplicationContext(env);
}

// static
ScopedJavaLocalRef<JActivity> XrSessionCoordinator::GetActivity(
    jni_zero::JavaRef<JWebContents> web_contents) {
  JNIEnv* env = AttachCurrentThread();
  return XrSessionCoordinatorJni::getActivity(env, web_contents);
}

}  // namespace webxr

DEFINE_JNI(XrSessionCoordinator)
