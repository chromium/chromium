// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/unbounded_surface_window_android.h"

#include <cmath>

#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/threading/platform_thread.h"
#include "cc/slim/layer.h"
#include "cc/slim/surface_layer.h"
#include "components/input/render_widget_host_input_event_router.h"
#include "components/viz/common/frame_sinks/copy_output_request.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "components/viz/common/surfaces/surface_info.h"
#include "components/viz/host/host_frame_sink_manager.h"
#include "content/browser/compositor/surface_utils.h"
#include "content/browser/renderer_host/render_widget_host_delegate.h"
#include "content/browser/renderer_host/render_widget_host_impl.h"
#include "content/browser/renderer_host/render_widget_host_view_android.h"
#include "content/browser/renderer_host/render_widget_host_view_base.h"
#include "content/public/browser/browser_thread.h"
#include "gpu/config/gpu_finch_features.h"
#include "services/viz/privileged/mojom/compositing/frame_sink_manager.mojom.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/view_android.h"
#include "ui/android/window_android.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/geometry/size_conversions.h"
#include "ui/gfx/native_ui_types.h"

// Must come after headers that provide symbols used by @JniType.
#include "content/public/android/content_jni_headers/UnboundedSurfacePopupWindow_jni.h"

namespace content {

// static
std::unique_ptr<UnboundedSurfaceWindowAndroid>
UnboundedSurfaceWindowAndroid::Create(
    RenderWidgetHostViewAndroid* parent_view,
    const gfx::Rect& bounds_in_dips,
    base::WeakPtr<RenderWidgetHostViewBase> subframe_view) {
  auto window = base::WrapUnique(
      new UnboundedSurfaceWindowAndroid(parent_view, std::move(subframe_view)));
  if (!window->InitWindow(bounds_in_dips)) {
    return nullptr;
  }
  return window;
}

UnboundedSurfaceWindowAndroid::UnboundedSurfaceWindowAndroid(
    RenderWidgetHostViewAndroid* parent_view,
    base::WeakPtr<RenderWidgetHostViewBase> subframe_view)
    : UnboundedSurfaceWindow(parent_view ? parent_view->GetWeakPtr() : nullptr,
                             std::move(subframe_view)) {}

UnboundedSurfaceWindowAndroid::~UnboundedSurfaceWindowAndroid() {
  parent_view_ = nullptr;
  TeardownAndDestroy();
  if (client_frame_sink_id_.is_valid()) {
    GetHostFrameSinkManager()->UnregisterFrameSinkHierarchy(
        root_frame_sink_id_, client_frame_sink_id_);
    GetHostFrameSinkManager()->InvalidateFrameSinkId(client_frame_sink_id_,
                                                     this, {});
  }
}

base::WeakPtr<UnboundedSurfaceWindow>
UnboundedSurfaceWindowAndroid::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

bool UnboundedSurfaceWindowAndroid::IsValid() const {
  return !j_popup_window_.is_null();
}

gfx::NativeWindow UnboundedSurfaceWindowAndroid::GetNativeWindow() const {
  return window_android_;
}

// static
gfx::Point UnboundedSurfaceWindowAndroid::ComputeOriginInParentViewPixels(
    ui::ViewAndroid* parent_native_view,
    const gfx::Point& origin_in_dips,
    float dsf) {
  gfx::Point origin_pixels = gfx::ScaleToRoundedPoint(origin_in_dips, dsf);
  if (parent_native_view) {
    float offset_x_px = parent_native_view->GetTotalContentOffsetX();
    // `ViewAndroid::content_offset()` is in DIPs (top browser controls offset).
    float offset_y_px = parent_native_view->content_offset() *
                        parent_native_view->GetDipScale();
    origin_pixels.Offset(base::ClampRound(offset_x_px),
                         base::ClampRound(offset_y_px));
  }
  return origin_pixels;
}

void UnboundedSurfaceWindowAndroid::UpdateContentOffsets() {
  UpdatePosition();
}

void UnboundedSurfaceWindowAndroid::UpdatePosition() {
  if (!IsValid() || !parent_view_) {
    return;
  }
  JNIEnv* env = jni_zero::AttachCurrentThread();
  float dsf = parent_view_->GetDeviceScaleFactor();
  gfx::Point origin_pixels = ComputeOriginInParentViewPixels(
      parent_view_->GetNativeView(), bounds_in_dips_.origin(), dsf);
  Java_UnboundedSurfacePopupWindow_updatePosition(
      env, j_popup_window_, origin_pixels.x(), origin_pixels.y());
}

void UnboundedSurfaceWindowAndroid::SetBounds(const gfx::Rect& bounds_in_dips) {
  if (!IsValid() || !parent_view_) {
    return;
  }
  const bool size_changed = bounds_in_dips_.size() != bounds_in_dips.size();
  bounds_in_dips_ = bounds_in_dips;

  UpdatePosition();

  const float dsf = parent_view_->GetDeviceScaleFactor();
  const bool scale_changed = dsf != last_device_scale_factor_;
  last_device_scale_factor_ = dsf;
  gfx::Size size_pixels = gfx::ScaleToRoundedSize(bounds_in_dips.size(), dsf);

  if (size_changed || scale_changed) {
    root_local_surface_id_allocator_.GenerateId();
    if (compositor_) {
      compositor_->Resize(
          size_pixels, dsf,
          root_local_surface_id_allocator_.GetCurrentLocalSurfaceId());
    }
    if (surface_layer_) {
      surface_layer_->SetBounds(size_pixels);
    }
  }

  if (scale_changed) {
    client_local_surface_id_allocator_.GenerateId();
    if (surface_layer_) {
      surface_layer_->SetSurfaceId(
          viz::SurfaceId(client_frame_sink_id_, GetLocalSurfaceId()),
          cc::DeadlinePolicy::UseDefaultDeadline());
    }
  }
}

void UnboundedSurfaceWindowAndroid::OnFirstSurfaceActivation(
    const viz::SurfaceInfo& surface_info) {
  // Only called for `client_frame_sink_id_`, with a valid activated
  // `SurfaceId`.
  if (!surface_layer_) {
    return;
  }
  const ActivatedSurfaceId result = MergeActivatedSurfaceId(
      client_local_surface_id_allocator_, surface_info.id().local_surface_id());
  if (result == ActivatedSurfaceId::kNone) {
    return;
  }
  surface_layer_->SetSurfaceId(
      viz::SurfaceId(client_frame_sink_id_, GetLocalSurfaceId()),
      cc::DeadlinePolicy::UseDefaultDeadline());
  if (result == ActivatedSurfaceId::kNewAllocationGroup) {
    NotifyLocalSurfaceIdChanged();
  }
}

viz::FrameSinkId UnboundedSurfaceWindowAndroid::GetFrameSinkId() const {
  return client_frame_sink_id_;
}

viz::LocalSurfaceId UnboundedSurfaceWindowAndroid::GetLocalSurfaceId() const {
  return client_local_surface_id_allocator_.GetCurrentLocalSurfaceId();
}

void UnboundedSurfaceWindowAndroid::GetCompositorFrameSink(
    mojo::PendingReceiver<viz::mojom::CompositorFrameSink> sink,
    mojo::PendingRemote<viz::mojom::CompositorFrameSinkClient> client) {
  GetHostFrameSinkManager()->CreateCompositorFrameSink(
      client_frame_sink_id_, std::move(sink), std::move(client),
      /*render_input_router_config=*/nullptr);
}

gfx::Rect UnboundedSurfaceWindowAndroid::GetBounds() const {
  return bounds_in_dips_;
}

void UnboundedSurfaceWindowAndroid::CopyFromSurface(
    const gfx::Rect& src_subrect,
    const gfx::Size& dst_size,
    base::TimeDelta timeout,
    base::OnceCallback<void(const content::CopyFromSurfaceResult&)> callback) {
  if (!compositor_ || !surface_layer_) {
    std::move(callback).Run(content::CopyFromSurfaceResult());
    return;
  }
  auto request = std::make_unique<viz::CopyOutputRequest>(
      viz::CopyOutputRequest::ResultFormat::RGBA,
      viz::CopyOutputRequest::ResultDestination::kSystemMemory,
      base::BindOnce(
          [](base::OnceCallback<void(const content::CopyFromSurfaceResult&)>
                 callback,
             std::unique_ptr<viz::CopyOutputResult> result) {
            std::move(callback).Run(
                ToCopyFromSurfaceResult(result->ScopedAccessSkBitmap()
                                            .GetOutScopedBitmapAndMetadata()));
          },
          std::move(callback)));
  request->set_result_task_runner(
      base::SingleThreadTaskRunner::GetCurrentDefault());

  compositor_->RequestCopyOfOutput(std::move(request));
}

void UnboundedSurfaceWindowAndroid::EnsureSurfaceSynchronizedForWebTest() {
  if (surface_layer_) {
    surface_layer_->SetSurfaceId(
        viz::SurfaceId(client_frame_sink_id_, GetLocalSurfaceId()),
        cc::DeadlinePolicy::UseInfiniteDeadline());
  }
}

void UnboundedSurfaceWindowAndroid::DidFailToInitializeLayerTreeFrameSink() {
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&UnboundedSurfaceWindowAndroid::Dismiss,
                                weak_ptr_factory_.GetWeakPtr()));
}

void UnboundedSurfaceWindowAndroid::DidLoseLayerTreeFrameSink() {
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&UnboundedSurfaceWindowAndroid::Dismiss,
                                weak_ptr_factory_.GetWeakPtr()));
}

void UnboundedSurfaceWindowAndroid::TeardownAndDestroy() {
  compositor_.reset();
  surface_layer_ = nullptr;
  window_android_ = nullptr;
  if (!j_popup_window_.is_null()) {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    Java_UnboundedSurfacePopupWindow_dismissPopup(env, j_popup_window_);
    j_popup_window_.Reset();
  }
  if (parent_view_) {
    parent_view_->unbounded_surface_controller().Destroy(GetWeakPtr());
  }
}

bool UnboundedSurfaceWindowAndroid::InitWindow(
    const gfx::Rect& bounds_in_dips) {
  if (!features::IsAndroidSurfaceControlEnabled()) {
    return false;
  }
  if (!parent_view_ || !parent_view_->GetNativeView()) {
    return false;
  }
  ui::WindowAndroid* parent_window_android =
      parent_view_->GetNativeView()->GetWindowAndroid();
  if (!parent_window_android) {
    return false;
  }

  JNIEnv* env = jni_zero::AttachCurrentThread();

  bounds_in_dips_ = bounds_in_dips;
  float dsf = parent_view_->GetDeviceScaleFactor();
  last_device_scale_factor_ = dsf;
  gfx::Point origin_pixels = ComputeOriginInParentViewPixels(
      parent_view_->GetNativeView(), bounds_in_dips.origin(), dsf);
  gfx::Size size_pixels = gfx::ScaleToRoundedSize(bounds_in_dips.size(), dsf);

  jni_zero::ScopedJavaLocalRef<jobject> java_window =
      Java_UnboundedSurfacePopupWindow_create(
          env, parent_window_android->GetJavaObject(),
          parent_view_->GetNativeView()->GetContainerView(), origin_pixels.x(),
          origin_pixels.y());

  if (java_window.is_null()) {
    return false;
  }
  j_popup_window_ = jni_zero::ScopedJavaGlobalRef<jobject>(java_window);

  jni_zero::ScopedJavaLocalRef<JWindowAndroid> j_window_android =
      Java_UnboundedSurfacePopupWindow_getWindowAndroid(env, j_popup_window_);
  window_android_ = ui::WindowAndroid::FromJavaWindowAndroid(j_window_android);
  if (!window_android_) {
    return false;
  }

  jni_zero::ScopedJavaLocalRef<JSurfaceControl> j_surface_control =
      Java_UnboundedSurfacePopupWindow_getSurfaceControl(env, j_popup_window_);
  if (j_surface_control.is_null()) {
    return false;
  }

  surface_layer_ = cc::slim::SurfaceLayer::Create();
  surface_layer_->SetIsDrawable(true);
  surface_layer_->SetBackgroundColor(SkColors::kTransparent);
  surface_layer_->SetBounds(size_pixels);

  root_frame_sink_id_ = AllocateFrameSinkId();
  compositor_ =
      std::make_unique<AndroidSurfaceControlCompositor>(root_frame_sink_id_);
  if (!compositor_->Initialize(*window_android_, j_surface_control, this,
                               surface_layer_, size_pixels, dsf)) {
    return false;
  }

  // Register `client_frame_sink_id_` and the frame sink hierarchy only after
  // all fallible setup succeeds, so `client_frame_sink_id_.is_valid()` in the
  // destructor guarantees both need to be cleaned up.
  client_frame_sink_id_ = AllocateFrameSinkId();
  GetHostFrameSinkManager()->RegisterFrameSinkId(
      client_frame_sink_id_, this, viz::ReportFirstSurfaceActivation::kYes,
      GetTargetViewFrameSinkId());
  GetHostFrameSinkManager()->SetFrameSinkDebugLabel(
      client_frame_sink_id_, "UnboundedSurfaceWindowClient");
  GetHostFrameSinkManager()->SetFrameSinkDebugLabel(
      root_frame_sink_id_, "UnboundedSurfaceWindowRoot");
  GetHostFrameSinkManager()->RegisterFrameSinkHierarchy(root_frame_sink_id_,
                                                        client_frame_sink_id_);

  root_local_surface_id_allocator_.GenerateId();
  client_local_surface_id_allocator_.GenerateId();
  surface_layer_->SetSurfaceId(
      viz::SurfaceId(client_frame_sink_id_, GetLocalSurfaceId()),
      cc::DeadlinePolicy::UseDefaultDeadline());
  compositor_->Resize(
      size_pixels, dsf,
      root_local_surface_id_allocator_.GetCurrentLocalSurfaceId());

  return true;
}

}  // namespace content

DEFINE_JNI(UnboundedSurfacePopupWindow)
