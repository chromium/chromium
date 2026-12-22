// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_THIN_WEBVIEW_INTERNAL_COMPOSITOR_VIEW_IMPL_H_
#define COMPONENTS_THIN_WEBVIEW_INTERNAL_COMPOSITOR_VIEW_IMPL_H_

#include <stdint.h>

#include "base/functional/callback.h"
#include "components/thin_webview/compositor_view.h"
#include "components/thin_webview/internal/jni_headers/CompositorViewImpl_shared_jni.h"
#include "content/public/browser/android/compositor_client.h"
#include "third_party/jni_zero/jni_zero.h"

namespace cc::slim {
class Layer;
class SolidColorLayer;
}  // namespace cc::slim

namespace content {
class Compositor;
}  // namespace content

namespace ui {
class WindowAndroid;
}  // namespace ui

namespace thin_webview {
namespace android {

// Native counterpart of CompositorViewImpl.java.
class CompositorViewImpl : public CompositorView,
                           public content::CompositorClient {
 public:
  CompositorViewImpl(jni_zero::JavaRef<JCompositorViewImpl> obj,
                     ui::WindowAndroid* window_android,
                     int64_t java_background_color);

  CompositorViewImpl(const CompositorViewImpl&) = delete;
  CompositorViewImpl& operator=(const CompositorViewImpl&) = delete;

  ~CompositorViewImpl() override;

  void SetNeedsComposite();
  void RunOnNextFrame(base::OnceClosure callback);
  void SurfaceCreated();
  void SurfaceDestroyed();
  void SurfaceChanged(int32_t format,
                      int32_t width,
                      int32_t height,
                      bool can_be_used_with_surface_control,
                      jni_zero::JavaRef<JSurface> surface);

  // CompositorView implementation.
  void SetRootLayer(scoped_refptr<cc::slim::Layer> layer) override;

  // CompositorClient implementation.
  void RecreateSurface() override;
  void UpdateLayerTreeHost() override;

 private:
  jni_zero::ScopedJavaGlobalRef<JCompositorViewImpl> obj_;
  std::unique_ptr<content::Compositor> compositor_;
  scoped_refptr<cc::slim::SolidColorLayer> root_layer_;

  int current_surface_format_;
};

}  // namespace android
}  // namespace thin_webview

#endif  // COMPONENTS_THIN_WEBVIEW_INTERNAL_COMPOSITOR_VIEW_IMPL_H_
