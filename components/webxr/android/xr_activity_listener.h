// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_WEBXR_ANDROID_XR_ACTIVITY_LISTENER_H_
#define COMPONENTS_WEBXR_ANDROID_XR_ACTIVITY_LISTENER_H_

#include <memory>

#include "base/functional/callback.h"
#include "components/webxr/android/xr_jni_headers/XrActivityListener_shared_jni.h"
#include "device/vr/android/xr_activity_state_handler.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {
struct GlobalRenderFrameHostId;
}  // namespace content

namespace webxr {

// This is the native equivalent of XrActivityListener.java. Creating this class
// will create the corresponding Java object which will subscribe to Activity
// lifecycle events, and then forward the calls down to this class. This class
// will then forward on the calls to any handler that it has registered. It is
// intended to be owned by and have it's registrations managed by a single
// class and not to have multiple listeners.
class XrActivityListener : public device::XrActivityStateHandler {
 public:
  explicit XrActivityListener(const content::GlobalRenderFrameHostId& frame_id);
  ~XrActivityListener() override;

  // XrActivityStateHandler
  void SetResumedHandler(base::RepeatingClosure resumed_handler) override;

  // XrActivityListener JNI interface.
  void OnActivityResumed();

 private:
  jni_zero::ScopedJavaGlobalRef<JXrActivityListener> j_xr_activity_listener_;

  base::RepeatingClosure on_activity_resumed_handler_;
};

class XrActivityListenerFactory : public device::XrActivityStateHandlerFactory {
 public:
  XrActivityListenerFactory();
  ~XrActivityListenerFactory() override;
  std::unique_ptr<device::XrActivityStateHandler> Create(
      network::RendererProcessId render_process_id,
      int render_frame_id) override;
};

}  // namespace webxr

#endif  // COMPONENTS_WEBXR_ANDROID_XR_ACTIVITY_LISTENER_H_
