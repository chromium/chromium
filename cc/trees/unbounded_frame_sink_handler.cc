// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "cc/trees/unbounded_frame_sink_handler.h"

#include <utility>
#include <vector>

#include "cc/trees/layer_tree_host_impl.h"
#include "components/viz/client/client_resource_provider.h"
#include "components/viz/common/quads/compositor_frame.h"
#include "components/viz/common/resources/returned_resource.h"
#include "components/viz/common/resources/transferable_resource.h"
#include "components/viz/common/surfaces/child_local_surface_id_allocator.h"
#include "components/viz/common/surfaces/local_surface_id.h"
#include "gpu/command_buffer/client/client_shared_image.h"
#include "ui/gfx/gpu_fence_handle.h"

namespace cc {

UnboundedFrameSinkHandler::UnboundedFrameSinkHandler(
    LayerTreeHostImpl* host_impl)
    : host_impl_(host_impl) {
  DCHECK(host_impl_->settings().enable_unbounded_element);
}

UnboundedFrameSinkHandler::~UnboundedFrameSinkHandler() {
  DismissFrameSink();
}

void UnboundedFrameSinkHandler::SetFrameSink(
    std::unique_ptr<LayerTreeFrameSink> frame_sink,
    const viz::LocalSurfaceId& local_surface_id) {
  DismissFrameSink();
  // A frame sink that fails to bind (e.g. because its context is already lost)
  // has no client, so it can't be submitted to or detached. Don't keep it.
  if (!frame_sink || !frame_sink->BindToClient(this)) {
    return;
  }
  frame_sink_ = std::move(frame_sink);
  SetLocalSurfaceId(local_surface_id);
}

void UnboundedFrameSinkHandler::DismissFrameSink() {
  if (frame_sink_) {
    frame_sink_->DetachFromClient();
    frame_sink_.reset();
  }
  local_surface_id_allocator_.emplace();
  last_submitted_local_surface_id_ = viz::LocalSurfaceId();
  last_submitted_size_in_pixels_ = gfx::Size();
  last_submitted_device_scale_factor_ = 0.0f;
  last_submitted_frame_was_empty_ = false;
  needs_full_damage_ = false;

  if (exported_resources_.empty()) {
    return;
  }
  // Viz can't return resources to a detached sink, so release this sink's
  // references as lost because Viz may still be using them.
  std::vector<viz::ReturnedResource> lost_resources;
  lost_resources.reserve(exported_resources_.size());
  for (const auto& [id, count] : exported_resources_) {
    lost_resources.emplace_back(id, gpu::SharedImageExportResult(),
                                gfx::GpuFenceHandle(), count, /*lost=*/true);
  }
  exported_resources_.clear();
  host_impl_->resource_provider()->ReceiveReturnsFromParent(
      std::move(lost_resources));
}

void UnboundedFrameSinkHandler::SetLocalSurfaceId(
    const viz::LocalSurfaceId& local_surface_id) {
  // Ids are only submitted to `frame_sink_`, and a new frame sink comes with
  // its own id. One kept without a frame sink could never be submitted, and
  // `HasUnsubmittedLocalSurfaceId()` would stay true until the next frame
  // sink.
  if (!frame_sink_ || !local_surface_id.is_valid()) {
    return;
  }
  if (local_surface_id_allocator_->UpdateFromParent(local_surface_id)) {
    frame_sink_->SetLocalSurfaceId(
        local_surface_id_allocator_->GetCurrentLocalSurfaceId());
  }
}

bool UnboundedFrameSinkHandler::HasUnsubmittedLocalSurfaceId() const {
  const viz::LocalSurfaceId& current_id =
      local_surface_id_allocator_->GetCurrentLocalSurfaceId();
  return current_id.is_valid() &&
         current_id != last_submitted_local_surface_id_;
}

void UnboundedFrameSinkHandler::SubmitFrame(viz::CompositorFrame frame) {
  auto drop_frame = [&]() {
    // Viz never sees the damage of a dropped frame, so cc's damage for the
    // next frame doesn't cover everything that changed since the last one
    // that was submitted.
    needs_full_damage_ = true;
    // Reclaim resources immediately for the dropped frame so the renderer
    // doesn't leak them.
    std::vector<viz::ReturnedResource> returned_resources =
        viz::TransferableResource::ReturnResources(frame.resource_list);
    if (!returned_resources.empty()) {
      host_impl_->resource_provider()->ReceiveReturnsFromParent(
          std::move(returned_resources));
    }
  };

  viz::LocalSurfaceId current_id =
      local_surface_id_allocator_->GetCurrentLocalSurfaceId();
  if (!frame_sink_ || !current_id.is_valid() ||
      frame.render_pass_list.empty()) {
    drop_frame();
    return;
  }

  // Viz treats a frame with an empty size as invalid, which closes the frame
  // sink's connection. An unbounded element without drawn content still gets
  // such a frame if e.g. it has a reference filter. If the surface for
  // `current_id` already has a frame, show the element as an empty frame of
  // that size. A new surface can't be created for it, so it is dropped
  // otherwise.
  const bool is_empty = frame.size_in_pixels().IsEmpty();
  if (is_empty) {
    if (current_id != last_submitted_local_surface_id_ ||
        frame.device_scale_factor() != last_submitted_device_scale_factor_) {
      drop_frame();
      return;
    }
    frame.render_pass_list.back()->output_rect.set_size(
        last_submitted_size_in_pixels_);
  }

  const gfx::Size frame_size = frame.size_in_pixels();
  const float device_scale_factor = frame.device_scale_factor();
  // Viz rejects size or scale-factor changes under an already-submitted
  // `LocalSurfaceId`. Allocate a child id so the frame submits at its own
  // dimensions without waiting on a browser round trip.
  if (current_id == last_submitted_local_surface_id_ &&
      (frame_size != last_submitted_size_in_pixels_ ||
       device_scale_factor != last_submitted_device_scale_factor_)) {
    // The parent id can come from an untrusted renderer (under TreesInViz this
    // runs in the GPU process), so its child sequence number may already be the
    // maximum. Drop the frame rather than wrap around to an invalid id.
    if (current_id.child_sequence_number() == viz::kMaxChildSequenceNumber) {
      drop_frame();
      return;
    }
    local_surface_id_allocator_->GenerateId();
    current_id = local_surface_id_allocator_->GetCurrentLocalSurfaceId();
    frame_sink_->SetLocalSurfaceId(current_id);
  }
  // Viz treats the first frame under a new `LocalSurfaceId` as a continuation
  // of the previous surface and only redraws its `damage_rect`, whereas cc's
  // damage can be empty or partial (e.g. under a browser-allocated id when
  // nothing in the tree changed). cc's damage is also not enough after a
  // dropped frame, which Viz didn't see, or when frames start or stop being
  // shown empty, since the damage of an empty frame is computed for its own
  // size. Viz reuses what it drew for a render pass that reports no damage, so
  // every pass is damaged.
  if (current_id != last_submitted_local_surface_id_ || needs_full_damage_ ||
      is_empty != last_submitted_frame_was_empty_) {
    for (const auto& render_pass : frame.render_pass_list) {
      render_pass->damage_rect = render_pass->output_rect;
      render_pass->has_damage_from_contributing_content = true;
    }
  }
  needs_full_damage_ = false;
  last_submitted_frame_was_empty_ = is_empty;
  last_submitted_size_in_pixels_ = frame_size;
  last_submitted_device_scale_factor_ = device_scale_factor;
  last_submitted_local_surface_id_ = current_id;
  for (const viz::TransferableResource& resource : frame.resource_list) {
    ++exported_resources_[resource.id];
  }
  frame_sink_->SubmitCompositorFrame(std::move(frame),
                                     /*hit_test_data_changed=*/false);
}

std::optional<viz::HitTestRegionList>
UnboundedFrameSinkHandler::BuildHitTestData() {
  return std::nullopt;
}

void UnboundedFrameSinkHandler::ReclaimResources(
    std::vector<viz::ReturnedResource> resources) {
  std::erase_if(resources, [&](const viz::ReturnedResource& resource) {
    auto it = exported_resources_.find(resource.id);
    if (it == exported_resources_.end()) {
      // Already released as lost when its sink was dismissed.
      return true;
    }
    CHECK_GE(it->second, resource.count);
    it->second -= resource.count;
    if (it->second == 0) {
      exported_resources_.erase(it);
    }
    return false;
  });
  if (!resources.empty()) {
    host_impl_->resource_provider()->ReceiveReturnsFromParent(
        std::move(resources));
  }
}

void UnboundedFrameSinkHandler::DidLoseLayerTreeFrameSink() {
  host_impl_->DismissUnboundedFrameSink();
}

}  // namespace cc
