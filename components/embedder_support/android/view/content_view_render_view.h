// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_EMBEDDER_SUPPORT_ANDROID_VIEW_CONTENT_VIEW_RENDER_VIEW_H_
#define COMPONENTS_EMBEDDER_SUPPORT_ANDROID_VIEW_CONTENT_VIEW_RENDER_VIEW_H_

#include <memory>

#include "components/embedder_support/android/view_jni/ContentViewRenderView_shared_jni.h"
#include "content/public/browser/android/compositor_client.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/gfx/native_ui_types.h"

namespace content {
class Compositor;
}  // namespace content
   //

namespace embedder_support {

class ContentViewRenderView : public content::CompositorClient {
 public:
  ContentViewRenderView(jni_zero::JavaRef<JContentViewRenderView> obj,
                        gfx::NativeWindow root_window);

  ContentViewRenderView(const ContentViewRenderView&) = delete;
  ContentViewRenderView& operator=(const ContentViewRenderView&) = delete;

  ~ContentViewRenderView() override;

  // Methods called from Java via JNI -----------------------------------------
  void SetCurrentWebContents(jni_zero::JavaRef<JWebContents> jweb_contents);
  void OnPhysicalBackingSizeChanged(
      jni_zero::JavaRef<JWebContents> jweb_contents,
      int32_t width,
      int32_t height);
  void SurfaceCreated();
  void SurfaceDestroyed();
  std::optional<int> SurfaceChanged(
      int32_t format,
      int32_t width,
      int32_t height,
      jni_zero::JavaRef<JSurface> surface,
      jni_zero::JavaRef<JInputTransferToken> browser_input_token);
  void SetOverlayVideoMode(bool enabled);

  // CompositorClient implementation
  void UpdateLayerTreeHost() override;
  void DidSwapFrame(int pending_frames) override;

 private:
  void InitCompositor();

  jni_zero::ScopedJavaGlobalRef<JContentViewRenderView> java_obj_;

  std::unique_ptr<content::Compositor> compositor_;

  gfx::NativeWindow root_window_;
  int current_surface_format_;
};

}  // namespace embedder_support

#endif  // COMPONENTS_EMBEDDER_SUPPORT_ANDROID_VIEW_CONTENT_VIEW_RENDER_VIEW_H_
