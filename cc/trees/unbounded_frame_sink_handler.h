// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CC_TREES_UNBOUNDED_FRAME_SINK_HANDLER_H_
#define CC_TREES_UNBOUNDED_FRAME_SINK_HANDLER_H_

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "cc/cc_export.h"
#include "cc/trees/layer_tree_frame_sink.h"
#include "cc/trees/layer_tree_frame_sink_client.h"
#include "components/viz/common/hit_test/hit_test_region_list.h"
#include "components/viz/common/resources/resource_id.h"
#include "components/viz/common/resources/returned_resource.h"
#include "components/viz/common/surfaces/child_local_surface_id_allocator.h"
#include "components/viz/common/surfaces/local_surface_id.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "ui/gfx/geometry/size.h"

namespace viz {
class CompositorFrame;
}  // namespace viz

namespace cc {

class LayerTreeHostImpl;

class CC_EXPORT UnboundedFrameSinkHandler : public LayerTreeFrameSinkClient {
 public:
  explicit UnboundedFrameSinkHandler(LayerTreeHostImpl* host_impl);
  ~UnboundedFrameSinkHandler() override;

  // Binds `frame_sink` and starts allocating child `LocalSurfaceId`s from
  // `local_surface_id`, forgetting the ones allocated for a previous frame
  // sink. A `frame_sink` that fails to bind is destroyed, which leaves the
  // handler without a frame sink.
  // Under TreesInViz this handler runs in Viz and is re-created along with the
  // renderer's `LayerContext`, from the last parent id that the renderer was
  // given, which doesn't have the child ids allocated here since. If Viz
  // outlived the previous handler, `LayerContextImpl` starts the new one past
  // the surfaces that it left in the allocation group. Otherwise (e.g. after a
  // GPU process crash), the browser starts a new allocation group once a
  // surface under the older id activates.
  void SetFrameSink(std::unique_ptr<LayerTreeFrameSink> frame_sink,
                    const viz::LocalSurfaceId& local_surface_id);
  void DismissFrameSink();

  // Merges a newer parent `local_surface_id` into the current id. Does nothing
  // without a frame sink, or if `local_surface_id` is invalid.
  void SetLocalSurfaceId(const viz::LocalSurfaceId& local_surface_id);
  bool HasUnsubmittedLocalSurfaceId() const;

  void SubmitFrame(viz::CompositorFrame frame);

  // LayerTreeFrameSinkClient overrides:
  void SetBeginFrameSource(viz::BeginFrameSource* source) override {}
  std::optional<viz::HitTestRegionList> BuildHitTestData() override;
  void ReclaimResources(std::vector<viz::ReturnedResource> resources) override;
  void SetTreeActivationCallback(base::RepeatingClosure callback) override {}
  void DidReceiveCompositorFrameAck() override {}
  void DidPresentCompositorFrame(
      uint32_t frame_token,
      const viz::FrameTimingDetails& details) override {}
  void DidLoseLayerTreeFrameSink() override;
  void OnDraw(const gfx::Transform& transform,
              const gfx::Rect& viewport,
              bool resourceless_software_draw,
              bool skip_draw) override {}
  void SetMemoryPolicy(const ManagedMemoryPolicy& policy) override {}
  void SetExternalTilePriorityConstraints(
      const gfx::Rect& viewport_rect,
      const gfx::Transform& transform) override {}

 private:
  const raw_ptr<LayerTreeHostImpl> host_impl_;
  std::unique_ptr<LayerTreeFrameSink> frame_sink_;
  // Unreturned export counts for resources submitted through `frame_sink_`,
  // tracked so dismissing or replacing it releases only this sink's references.
  absl::flat_hash_map<viz::ResourceId, int> exported_resources_;
  // Starts out without a valid id, and starts over for each frame sink.
  std::optional<viz::ChildLocalSurfaceIdAllocator> local_surface_id_allocator_{
      std::in_place};
  viz::LocalSurfaceId last_submitted_local_surface_id_;
  gfx::Size last_submitted_size_in_pixels_;
  float last_submitted_device_scale_factor_ = 0.0f;
  // Whether the last submitted frame had no size of its own, and was shown as
  // an empty frame of `last_submitted_size_in_pixels_`.
  bool last_submitted_frame_was_empty_ = false;
  // Whether a frame was dropped since the last one that was submitted.
  bool needs_full_damage_ = false;
};

}  // namespace cc

#endif  // CC_TREES_UNBOUNDED_FRAME_SINK_HANDLER_H_
