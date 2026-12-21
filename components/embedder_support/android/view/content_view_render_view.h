// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_EMBEDDER_SUPPORT_ANDROID_VIEW_CONTENT_VIEW_RENDER_VIEW_H_
#define COMPONENTS_EMBEDDER_SUPPORT_ANDROID_VIEW_CONTENT_VIEW_RENDER_VIEW_H_

#include <memory>

#include "content/public/android/content_public_browser_jni/WebContents_shared_jni.h"
#include "content/public/browser/android/compositor_client.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/gl/surface_jni_headers/InputTransferToken_shared_jni.h"
#include "ui/gl/surface_jni_headers/Surface_shared_jni.h"

namespace content {
class Compositor;
}  // namespace content
   //

namespace embedder_support {

class ContentViewRenderView : public content::CompositorClient {
 public:
  ContentViewRenderView(JNIEnv* env,
                        jni_zero::JavaRef<jobject> obj,
                        gfx::NativeWindow root_window);

  ContentViewRenderView(const ContentViewRenderView&) = delete;
  ContentViewRenderView& operator=(const ContentViewRenderView&) = delete;

  ~ContentViewRenderView() override;

  // Methods called from Java via JNI -----------------------------------------
  void SetCurrentWebContents(JNIEnv* env,
                             jni_zero::JavaRef<JWebContents> jweb_contents);
  void OnPhysicalBackingSizeChanged(
      JNIEnv* env,
      jni_zero::JavaRef<JWebContents> jweb_contents,
      int32_t width,
      int32_t height);
  void SurfaceCreated(JNIEnv* env);
  void SurfaceDestroyed(JNIEnv* env);
  std::optional<int> SurfaceChanged(
      JNIEnv* env,
      int32_t format,
      int32_t width,
      int32_t height,
      jni_zero::JavaRef<JSurface> surface,
      jni_zero::JavaRef<JInputTransferToken> browser_input_token);
  void SetOverlayVideoMode(JNIEnv* env,
                           bool enabled);

  // CompositorClient implementation
  void UpdateLayerTreeHost() override;
  void DidSwapFrame(int pending_frames) override;

 private:
  void InitCompositor();

  jni_zero::ScopedJavaGlobalRef<jobject> java_obj_;

  std::unique_ptr<content::Compositor> compositor_;

  gfx::NativeWindow root_window_;
  int current_surface_format_;
};

}  // namespace embedder_support

#endif  // COMPONENTS_EMBEDDER_SUPPORT_ANDROID_VIEW_CONTENT_VIEW_RENDER_VIEW_H_
