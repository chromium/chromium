// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_THIN_WEBVIEW_INTERNAL_COMPOSITOR_VIEW_IMPL_H_
#define COMPONENTS_THIN_WEBVIEW_INTERNAL_COMPOSITOR_VIEW_IMPL_H_

#include <jni.h>

#include "base/functional/callback.h"
#include "components/thin_webview/compositor_view.h"
#include "content/public/browser/android/compositor_client.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/gl/surface_jni_headers/Surface_shared_jni.h"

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
  CompositorViewImpl(JNIEnv* env,
                     jni_zero::JavaRef<jobject> obj,
                     ui::WindowAndroid* window_android,
                     int64_t java_background_color);

  CompositorViewImpl(const CompositorViewImpl&) = delete;
  CompositorViewImpl& operator=(const CompositorViewImpl&) = delete;

  ~CompositorViewImpl() override;

  void SetNeedsComposite(JNIEnv* env);
  void RunOnNextFrame(JNIEnv* env, base::OnceClosure callback);
  void SurfaceCreated(JNIEnv* env);
  void SurfaceDestroyed(JNIEnv* env);
  void SurfaceChanged(JNIEnv* env,
                      int32_t format,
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
  jni_zero::ScopedJavaGlobalRef<jobject> obj_;
  std::unique_ptr<content::Compositor> compositor_;
  scoped_refptr<cc::slim::SolidColorLayer> root_layer_;

  int current_surface_format_;
};

}  // namespace android
}  // namespace thin_webview

#endif  // COMPONENTS_THIN_WEBVIEW_INTERNAL_COMPOSITOR_VIEW_IMPL_H_
