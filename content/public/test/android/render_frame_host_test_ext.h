// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_PUBLIC_TEST_ANDROID_RENDER_FRAME_HOST_TEST_EXT_H_
#define CONTENT_PUBLIC_TEST_ANDROID_RENDER_FRAME_HOST_TEST_EXT_H_

#include <jni.h>

#include "base/callback_jni/Callback_shared_jni.h"
#include "base/memory/raw_ptr.h"
#include "base/supports_user_data.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {

class RenderFrameHostImpl;

class RenderFrameHostTestExt : public base::SupportsUserData::Data {
 public:
  explicit RenderFrameHostTestExt(RenderFrameHostImpl* rfhi);

  void ExecuteJavaScript(JNIEnv* env,
                         jni_zero::JavaRef<jstring> jscript,
                         jni_zero::JavaRef<JCallback<jstring>> jcallback,
                         bool with_user_gesture);
  // This calls InsertVisualStateCallback(). See it for details on the return
  // value.
  void UpdateVisualState(JNIEnv* env,
                         jni_zero::JavaRef<JCallback<JBoolean>> jcallback);

  void NotifyVirtualKeyboardOverlayRect(JNIEnv* env,
                                        int32_t x,
                                        int32_t y,
                                        int32_t width,
                                        int32_t height);

 private:
  const raw_ptr<RenderFrameHostImpl> render_frame_host_;
};

}  // namespace content

#endif  // CONTENT_PUBLIC_TEST_ANDROID_RENDER_FRAME_HOST_TEST_EXT_H_
