// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_RENDERER_HOST_UNBOUNDED_SURFACE_WINDOW_ANDROID_H_
#define CONTENT_BROWSER_RENDERER_HOST_UNBOUNDED_SURFACE_WINDOW_ANDROID_H_

#include <jni.h>

#include <memory>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "cc/slim/layer_tree.h"
#include "cc/slim/layer_tree_client.h"
#include "cc/slim/surface_layer.h"
#include "components/viz/common/surfaces/parent_local_surface_id_allocator.h"
#include "components/viz/host/host_frame_sink_client.h"
#include "content/browser/android/android_surface_control_compositor.h"
#include "content/browser/renderer_host/unbounded_surface_window.h"
#include "content/common/content_export.h"
#include "content/public/android/content_jni_headers/UnboundedSurfacePopupWindow_shared_jni.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "third_party/blink/public/mojom/unbounded_element/unbounded_element.mojom.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/window_android.h"
#include "ui/gfx/geometry/rect.h"

namespace ui {
class ViewAndroid;
}  // namespace ui

namespace content {

class RenderWidgetHostViewAndroid;
class RenderWidgetHostViewBase;

class CONTENT_EXPORT UnboundedSurfaceWindowAndroid
    : public UnboundedSurfaceWindow,
      public viz::HostFrameSinkClient,
      public cc::slim::LayerTreeClient {
 public:
  static std::unique_ptr<UnboundedSurfaceWindowAndroid> Create(
      RenderWidgetHostViewAndroid* parent_view,
      const gfx::Rect& bounds_in_dips,
      base::WeakPtr<RenderWidgetHostViewBase> subframe_view);

  // Converts a WebContents-relative DIP origin into physical pixel coordinates
  // relative to `parent_native_view`'s container View, adding any browser
  // controls / content offsets.
  static gfx::Point ComputeOriginInParentViewPixels(
      ui::ViewAndroid* parent_native_view,
      const gfx::Point& origin_in_dips,
      float dsf);

  ~UnboundedSurfaceWindowAndroid() override;

  // UnboundedSurfaceWindow overrides:
  base::WeakPtr<UnboundedSurfaceWindow> GetWeakPtr() override;
  bool IsValid() const override;
  gfx::NativeWindow GetNativeWindow() const override;
  void SetBounds(const gfx::Rect& bounds_in_dips) override;
  void UpdateContentOffsets() override;
  viz::FrameSinkId GetFrameSinkId() const override;
  viz::LocalSurfaceId GetLocalSurfaceId() const override;
  void GetCompositorFrameSink(
      mojo::PendingReceiver<viz::mojom::CompositorFrameSink> sink,
      mojo::PendingRemote<viz::mojom::CompositorFrameSinkClient> client)
      override;

  gfx::Rect GetBounds() const override;
  void CopyFromSurface(
      const gfx::Rect& src_subrect,
      const gfx::Size& dst_size,
      base::TimeDelta timeout,
      base::OnceCallback<void(const content::CopyFromSurfaceResult&)> callback)
      override;
  void EnsureSurfaceSynchronizedForWebTest() override;
  // viz::HostFrameSinkClient overrides:
  void OnFirstSurfaceActivation(const viz::SurfaceInfo& surface_info) override;
  void OnFrameTokenChanged(uint32_t frame_token,
                           base::TimeTicks activation_time) override {}

  // cc::slim::LayerTreeClient overrides:
  void BeginFrame(const viz::BeginFrameArgs& args) override {}
  void DidReceiveCompositorFrameAck() override {}
  void RequestNewFrameSink() override {}
  void DidInitializeLayerTreeFrameSink() override {}
  void DidFailToInitializeLayerTreeFrameSink() override;
  void DidSubmitCompositorFrame() override {}
  void DidLoseLayerTreeFrameSink() override;

 protected:
  void TeardownAndDestroy() override;

 private:
  UnboundedSurfaceWindowAndroid(
      RenderWidgetHostViewAndroid* parent_view,
      base::WeakPtr<RenderWidgetHostViewBase> subframe_view);

  bool InitWindow(const gfx::Rect& bounds_in_dips);
  void UpdatePosition();

  viz::FrameSinkId root_frame_sink_id_;
  viz::FrameSinkId client_frame_sink_id_;
  viz::ParentLocalSurfaceIdAllocator root_local_surface_id_allocator_;
  viz::ParentLocalSurfaceIdAllocator client_local_surface_id_allocator_;

  raw_ptr<ui::WindowAndroid> window_android_ = nullptr;
  std::unique_ptr<AndroidSurfaceControlCompositor> compositor_;
  scoped_refptr<cc::slim::SurfaceLayer> surface_layer_;

  jni_zero::ScopedJavaGlobalRef<JUnboundedSurfacePopupWindow> j_popup_window_;
  gfx::Rect bounds_in_dips_;
  float last_device_scale_factor_ = 0.0f;

  base::WeakPtrFactory<UnboundedSurfaceWindowAndroid> weak_ptr_factory_{this};
};

}  // namespace content

#endif  // CONTENT_BROWSER_RENDERER_HOST_UNBOUNDED_SURFACE_WINDOW_ANDROID_H_
