// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "cc/trees/unbounded_frame_sink_handler.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/unguessable_token.h"
#include "cc/test/fake_impl_task_runner_provider.h"
#include "cc/test/fake_layer_tree_frame_sink.h"
#include "cc/test/fake_layer_tree_host_impl.h"
#include "cc/test/layer_test_common.h"
#include "cc/test/test_task_graph_runner.h"
#include "components/viz/client/client_resource_provider.h"
#include "components/viz/common/quads/compositor_frame.h"
#include "components/viz/common/quads/compositor_render_pass.h"
#include "components/viz/common/resources/returned_resource.h"
#include "components/viz/common/resources/transferable_resource.h"
#include "components/viz/common/surfaces/local_surface_id.h"
#include "components/viz/common/surfaces/parent_local_surface_id_allocator.h"
#include "components/viz/test/compositor_frame_helpers.h"
#include "gpu/command_buffer/client/client_shared_image.h"
#include "gpu/command_buffer/common/sync_token.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/gpu_fence_handle.h"

namespace cc {
namespace {

viz::LocalSurfaceId MakeId(uint32_t parent_sequence_number,
                           uint32_t child_sequence_number = 1,
                           base::UnguessableToken token =
                               base::UnguessableToken::CreateForTesting(1u,
                                                                        2u)) {
  return viz::LocalSurfaceId(parent_sequence_number, child_sequence_number,
                             token);
}

LayerTreeSettings UnboundedSettings() {
  LayerTreeSettings settings = CommitToPendingTreeLayerTreeSettings();
  settings.enable_unbounded_element = true;
  return settings;
}

// A frame sink that fails to bind, like one whose context is already lost. As
// with AsyncLayerTreeFrameSink, it must not be used or detached after that.
class FailsToBindLayerTreeFrameSink : public FakeLayerTreeFrameSink {
 public:
  FailsToBindLayerTreeFrameSink()
      : FakeLayerTreeFrameSink(/*context_provider=*/nullptr,
                               /*worker_context_provider=*/nullptr) {}

  bool BindToClient(LayerTreeFrameSinkClient* client) override { return false; }
  void DetachFromClient() override { ADD_FAILURE(); }
  void SetLocalSurfaceId(const viz::LocalSurfaceId& local_surface_id) override {
    ADD_FAILURE();
  }
  void SubmitCompositorFrame(viz::CompositorFrame frame,
                             bool hit_test_data_changed) override {
    ADD_FAILURE();
  }
};

class UnboundedFrameSinkHandlerTest : public testing::Test {
 protected:
  void SetFrameSink(const viz::LocalSurfaceId& id) {
    sink_ = nullptr;
    auto sink = FakeLayerTreeFrameSink::CreateSoftware();
    // Like AsyncLayerTreeFrameSink, resources aren't returned on submit or
    // detach.
    sink->set_auto_return_resources(false);
    sink_ = sink.get();
    handler_.SetFrameSink(std::move(sink), id);
  }

  void DismissFrameSink() {
    sink_ = nullptr;
    handler_.DismissFrameSink();
  }

  // Submits a frame whose root pass has `output_rect` and `damage_rect` and
  // reports no damage from contributing content, which the frame sink must
  // receive, and returns the root pass as received. The returned reference is
  // valid until the next frame is submitted.
  const viz::CompositorRenderPass& Submit(const gfx::Rect& output_rect,
                                          const gfx::Rect& damage_rect,
                                          float device_scale_factor = 1.0f) {
    viz::CompositorFrame frame = viz::CompositorFrameBuilder()
                                     .AddRenderPass(output_rect, damage_rect)
                                     .SetDeviceScaleFactor(device_scale_factor)
                                     .Build();
    // Render passes report damage from contributing content by default.
    frame.render_pass_list.back()->has_damage_from_contributing_content = false;
    const size_t num_sent_frames = sink_->num_sent_frames();
    handler_.SubmitFrame(std::move(frame));
    CHECK_EQ(num_sent_frames + 1, sink_->num_sent_frames());
    return *sink_->last_sent_frame()->render_pass_list.back();
  }

  viz::ClientResourceProvider& provider() {
    return *host_impl_.resource_provider();
  }

  // Imports a resource whose release is recorded in `release`: unset while
  // the resource is held, and whether it was lost once released.
  viz::ResourceId ImportResource(std::optional<bool>* release) {
    return provider().ImportResource(
        viz::TransferableResource::Make(
            gpu::ClientSharedImage::CreateSoftwareForTesting(),
            viz::TransferableResource::ResourceSource::kTest, gpu::SyncToken()),
        base::BindOnce([](std::optional<bool>* release, const gpu::SyncToken&,
                          bool lost) { *release = lost; },
                       release));
  }

  // Exports `ids` from the resource provider, as LayerTreeHostImpl does for
  // each frame.
  std::vector<viz::TransferableResource> Export(
      const std::vector<viz::ResourceId>& ids) {
    std::vector<viz::TransferableResource> resources;
    provider().PrepareSendToParent(ids, &resources,
                                   /*shared_image_interface=*/nullptr);
    return resources;
  }

  // Submits a frame that uses `ids`.
  void SubmitWithResources(const std::vector<viz::ResourceId>& ids) {
    viz::CompositorFrame frame =
        viz::CompositorFrameBuilder()
            .AddRenderPass(gfx::Rect(50, 50), gfx::Rect(50, 50))
            .Build();
    frame.resource_list = Export(ids);
    handler_.SubmitFrame(std::move(frame));
  }

  // Submits a frame whose root pass has `output_rect` and which uses `ids`.
  // The frame sink must not receive it.
  void SubmitDropped(const gfx::Rect& output_rect,
                     const std::vector<viz::ResourceId>& ids = {},
                     float device_scale_factor = 1.0f) {
    viz::CompositorFrame frame = viz::CompositorFrameBuilder()
                                     .AddRenderPass(output_rect, gfx::Rect())
                                     .SetDeviceScaleFactor(device_scale_factor)
                                     .Build();
    frame.resource_list = Export(ids);
    const size_t num_sent_frames = sink_->num_sent_frames();
    handler_.SubmitFrame(std::move(frame));
    EXPECT_EQ(num_sent_frames, sink_->num_sent_frames());
  }

  static std::vector<viz::ReturnedResource> Returned(viz::ResourceId id,
                                                     int count) {
    std::vector<viz::ReturnedResource> returned;
    returned.emplace_back(id, gpu::SharedImageExportResult(),
                          gfx::GpuFenceHandle(), count, /*lost=*/false);
    return returned;
  }

  TestTaskGraphRunner task_graph_runner_;
  FakeImplTaskRunnerProvider task_runner_provider_;
  FakeLayerTreeHostImpl host_impl_{UnboundedSettings(), &task_runner_provider_,
                                   &task_graph_runner_};
  UnboundedFrameSinkHandler handler_{&host_impl_};
  // The handler submits frames under its `local_surface_id()`.
  raw_ptr<FakeLayerTreeFrameSink> sink_ = nullptr;
};

TEST_F(UnboundedFrameSinkHandlerTest, NewLocalSurfaceIdForcesFullDamage) {
  SetFrameSink(MakeId(1));
  const viz::CompositorRenderPass& first =
      Submit(gfx::Rect(50, 50), gfx::Rect(10, 10, 5, 5));
  EXPECT_EQ(gfx::Rect(50, 50), first.damage_rect);
  EXPECT_TRUE(first.has_damage_from_contributing_content);

  // Viz keeps the previous surface's pixels and only redraws this frame's
  // damage, so the first frame under a new id must not trust cc's damage.
  const viz::LocalSurfaceId parent2 = MakeId(2);
  handler_.SetLocalSurfaceId(parent2);
  const viz::CompositorRenderPass& second =
      Submit(gfx::Rect(50, 50), gfx::Rect());
  EXPECT_EQ(parent2, sink_->local_surface_id());
  EXPECT_EQ(gfx::Rect(50, 50), second.output_rect);
  EXPECT_EQ(gfx::Rect(50, 50), second.damage_rect);
  EXPECT_TRUE(second.has_damage_from_contributing_content);
}

TEST_F(UnboundedFrameSinkHandlerTest, SameSizeKeepsPartialDamageAndId) {
  const viz::LocalSurfaceId id1 = MakeId(1);
  SetFrameSink(id1);
  EXPECT_TRUE(handler_.HasUnsubmittedLocalSurfaceId());

  const viz::CompositorRenderPass& first =
      Submit(gfx::Rect(50, 50), gfx::Rect(50, 50));
  EXPECT_EQ(id1, sink_->local_surface_id());
  EXPECT_EQ(gfx::Rect(50, 50), first.output_rect);
  EXPECT_FALSE(handler_.HasUnsubmittedLocalSurfaceId());

  const viz::CompositorRenderPass& second =
      Submit(gfx::Rect(50, 50), gfx::Rect(10, 10, 20, 20));
  EXPECT_EQ(id1, sink_->local_surface_id());
  EXPECT_EQ(gfx::Rect(50, 50), second.output_rect);
  EXPECT_EQ(gfx::Rect(10, 10, 20, 20), second.damage_rect);
}

TEST_F(UnboundedFrameSinkHandlerTest, SizeChangeMintsChildId) {
  const viz::LocalSurfaceId id1 = MakeId(1);
  SetFrameSink(id1);
  Submit(gfx::Rect(50, 50), gfx::Rect(50, 50));
  EXPECT_EQ(id1, sink_->local_surface_id());

  // Growing allocates a child id and submits at the new size, fully damaged.
  const viz::CompositorRenderPass& grown =
      Submit(gfx::Rect(50, 120), gfx::Rect(10, 10, 5, 5));
  const viz::LocalSurfaceId grown_id = sink_->local_surface_id();
  EXPECT_EQ(id1.embed_token(), grown_id.embed_token());
  EXPECT_EQ(id1.parent_sequence_number(), grown_id.parent_sequence_number());
  EXPECT_GT(grown_id.child_sequence_number(), id1.child_sequence_number());
  EXPECT_EQ(gfx::Rect(50, 120), grown.output_rect);
  EXPECT_EQ(gfx::Rect(50, 120), grown.damage_rect);
  EXPECT_TRUE(grown.has_damage_from_contributing_content);
  EXPECT_FALSE(handler_.HasUnsubmittedLocalSurfaceId());

  // Later frames at the same size keep the id and cc's damage.
  const viz::CompositorRenderPass& same_size =
      Submit(gfx::Rect(50, 120), gfx::Rect(10, 10, 20, 20));
  EXPECT_EQ(grown_id, sink_->local_surface_id());
  EXPECT_EQ(gfx::Rect(10, 10, 20, 20), same_size.damage_rect);

  // Shrinking allocates another child id, and is fully damaged again.
  const viz::CompositorRenderPass& shrunk =
      Submit(gfx::Rect(50, 40), gfx::Rect(10, 10, 20, 20));
  const viz::LocalSurfaceId shrunk_id = sink_->local_surface_id();
  EXPECT_EQ(id1.parent_sequence_number(), shrunk_id.parent_sequence_number());
  EXPECT_TRUE(shrunk_id.IsNewerThan(grown_id));
  EXPECT_EQ(gfx::Rect(50, 40), shrunk.output_rect);
  EXPECT_EQ(gfx::Rect(50, 40), shrunk.damage_rect);
  EXPECT_TRUE(shrunk.has_damage_from_contributing_content);
}

TEST_F(UnboundedFrameSinkHandlerTest, ScaleFactorChangeMintsChildId) {
  const viz::LocalSurfaceId id1 = MakeId(1);
  SetFrameSink(id1);
  Submit(gfx::Rect(50, 50), gfx::Rect(50, 50), /*device_scale_factor=*/1.0f);
  EXPECT_EQ(id1, sink_->local_surface_id());

  const viz::CompositorRenderPass& scaled = Submit(
      gfx::Rect(50, 50), gfx::Rect(10, 10, 5, 5), /*device_scale_factor=*/2.0f);
  const viz::LocalSurfaceId scaled_id = sink_->local_surface_id();
  EXPECT_TRUE(scaled_id.IsNewerThan(id1));
  EXPECT_EQ(id1.parent_sequence_number(), scaled_id.parent_sequence_number());
  EXPECT_GT(scaled_id.child_sequence_number(), id1.child_sequence_number());
  EXPECT_EQ(gfx::Rect(50, 50), scaled.damage_rect);
  EXPECT_TRUE(scaled.has_damage_from_contributing_content);
}

TEST_F(UnboundedFrameSinkHandlerTest,
       SizeChangeUnderNewParentIdMintsNoChildId) {
  SetFrameSink(MakeId(1));
  Submit(gfx::Rect(50, 50), gfx::Rect(50, 50));

  // The new parent id hasn't been submitted under yet, so a frame of another
  // size can use it as is.
  const viz::LocalSurfaceId parent2 = MakeId(2);
  handler_.SetLocalSurfaceId(parent2);
  const viz::CompositorRenderPass& pass =
      Submit(gfx::Rect(50, 120), gfx::Rect(10, 10, 5, 5));
  EXPECT_EQ(parent2, sink_->local_surface_id());
  EXPECT_EQ(gfx::Rect(50, 120), pass.damage_rect);
  EXPECT_FALSE(handler_.HasUnsubmittedLocalSurfaceId());
}

TEST_F(UnboundedFrameSinkHandlerTest, InvalidLocalSurfaceIdIsIgnored) {
  const viz::LocalSurfaceId id = MakeId(1);
  SetFrameSink(id);
  Submit(gfx::Rect(50, 50), gfx::Rect(50, 50));

  handler_.SetLocalSurfaceId(viz::LocalSurfaceId());
  EXPECT_EQ(id, sink_->local_surface_id());
  EXPECT_FALSE(handler_.HasUnsubmittedLocalSurfaceId());

  const viz::CompositorRenderPass& pass =
      Submit(gfx::Rect(50, 50), gfx::Rect(10, 10, 5, 5));
  EXPECT_EQ(id, sink_->local_surface_id());
  EXPECT_EQ(gfx::Rect(10, 10, 5, 5), pass.damage_rect);
}

TEST_F(UnboundedFrameSinkHandlerTest, ParentIdMergesWithChildSequenceNumber) {
  viz::ParentLocalSurfaceIdAllocator browser;
  browser.GenerateId();
  const viz::LocalSurfaceId parent1 = browser.GetCurrentLocalSurfaceId();
  SetFrameSink(parent1);
  Submit(gfx::Rect(50, 50), gfx::Rect(50, 50));

  // The handler allocates a child id for a new size: (p1, c2).
  Submit(gfx::Rect(50, 120), gfx::Rect(50, 120));
  const viz::LocalSurfaceId child_id = sink_->local_surface_id();
  EXPECT_EQ(parent1.parent_sequence_number(),
            child_id.parent_sequence_number());
  EXPECT_EQ(parent1.child_sequence_number() + 1,
            child_id.child_sequence_number());

  // Meanwhile, the browser allocates a parent id (p2, c1), then merges the
  // child id of the surface that activated into it: (p2, c2).
  browser.GenerateId();
  const viz::LocalSurfaceId parent2 = browser.GetCurrentLocalSurfaceId();
  ASSERT_TRUE(browser.UpdateFromChild(child_id));
  const viz::LocalSurfaceId browser_id = browser.GetCurrentLocalSurfaceId();

  // The handler gets (p2, c1), which predates the child id, and converges on
  // the same id as the browser.
  handler_.SetLocalSurfaceId(parent2);
  const viz::LocalSurfaceId merged_id = sink_->local_surface_id();
  EXPECT_EQ(browser_id, merged_id);
  EXPECT_EQ(parent2.parent_sequence_number(),
            merged_id.parent_sequence_number());
  EXPECT_EQ(child_id.child_sequence_number(),
            merged_id.child_sequence_number());
  EXPECT_TRUE(merged_id.IsNewerThan(child_id));
  EXPECT_TRUE(merged_id.IsNewerThan(parent2));
  EXPECT_TRUE(handler_.HasUnsubmittedLocalSurfaceId());

  // The next frame submits under it without another child id, fully damaged.
  const viz::CompositorRenderPass& pass =
      Submit(gfx::Rect(50, 120), gfx::Rect());
  EXPECT_EQ(merged_id, sink_->local_surface_id());
  EXPECT_EQ(gfx::Rect(50, 120), pass.damage_rect);
  EXPECT_TRUE(pass.has_damage_from_contributing_content);
  EXPECT_FALSE(handler_.HasUnsubmittedLocalSurfaceId());

  // A later size change allocates a child id newer than both.
  Submit(gfx::Rect(50, 160), gfx::Rect(50, 160));
  const viz::LocalSurfaceId next_child_id = sink_->local_surface_id();
  EXPECT_EQ(parent2.parent_sequence_number(),
            next_child_id.parent_sequence_number());
  EXPECT_EQ(merged_id.child_sequence_number() + 1,
            next_child_id.child_sequence_number());
  EXPECT_TRUE(next_child_id.IsNewerThan(merged_id));
}

TEST_F(UnboundedFrameSinkHandlerTest, StaleParentIdIsIgnored) {
  const viz::LocalSurfaceId parent2 = MakeId(2, 1);
  SetFrameSink(parent2);
  Submit(gfx::Rect(50, 50), gfx::Rect(50, 50));

  handler_.SetLocalSurfaceId(MakeId(1, 1));
  EXPECT_EQ(parent2, sink_->local_surface_id());
  EXPECT_FALSE(handler_.HasUnsubmittedLocalSurfaceId());
}

TEST_F(UnboundedFrameSinkHandlerTest, NewFrameSinkStartsFresh) {
  const viz::LocalSurfaceId id1 = MakeId(1);
  SetFrameSink(id1);
  Submit(gfx::Rect(50, 50), gfx::Rect(50, 50));
  Submit(gfx::Rect(50, 100), gfx::Rect(50, 100));
  EXPECT_EQ(2u, sink_->local_surface_id().child_sequence_number());

  // Replacing the frame sink resets allocator state and last-submitted size,
  // so the first frame submits directly under the new sink's initial id and
  // doesn't keep partial damage.
  SetFrameSink(id1);
  EXPECT_TRUE(handler_.HasUnsubmittedLocalSurfaceId());
  const viz::CompositorRenderPass& pass =
      Submit(gfx::Rect(50, 80), gfx::Rect(10, 10, 5, 5));
  EXPECT_EQ(id1, sink_->local_surface_id());
  EXPECT_EQ(gfx::Rect(50, 80), pass.output_rect);
  EXPECT_EQ(gfx::Rect(50, 80), pass.damage_rect);
  EXPECT_FALSE(handler_.HasUnsubmittedLocalSurfaceId());
}

TEST_F(UnboundedFrameSinkHandlerTest, NewEmbedTokenAdoptsWholeParentId) {
  SetFrameSink(MakeId(1, 1, base::UnguessableToken::CreateForTesting(1u, 2u)));
  Submit(gfx::Rect(50, 50), gfx::Rect(50, 50));
  Submit(gfx::Rect(50, 100), gfx::Rect(50, 100));
  EXPECT_EQ(2u, sink_->local_surface_id().child_sequence_number());

  // An id of another allocation group replaces the current one, including its
  // child sequence number, whether that is lower...
  const viz::LocalSurfaceId lower_id =
      MakeId(1, 1, base::UnguessableToken::CreateForTesting(3u, 4u));
  handler_.SetLocalSurfaceId(lower_id);
  EXPECT_TRUE(handler_.HasUnsubmittedLocalSurfaceId());
  const viz::CompositorRenderPass& pass =
      Submit(gfx::Rect(50, 100), gfx::Rect());
  EXPECT_EQ(lower_id, sink_->local_surface_id());
  EXPECT_EQ(gfx::Rect(50, 100), pass.damage_rect);
  EXPECT_TRUE(pass.has_damage_from_contributing_content);

  // ...or higher, as when the browser moves a frame sink that fell behind the
  // child ids it embeds to a new allocation group. The next child id is then
  // newer than what the browser embeds.
  const base::UnguessableToken new_token =
      base::UnguessableToken::CreateForTesting(5u, 6u);
  const viz::LocalSurfaceId higher_id = MakeId(2, 3, new_token);
  handler_.SetLocalSurfaceId(higher_id);
  Submit(gfx::Rect(50, 100), gfx::Rect(50, 100));
  EXPECT_EQ(higher_id, sink_->local_surface_id());
  Submit(gfx::Rect(50, 80), gfx::Rect(50, 80));
  EXPECT_EQ(MakeId(2, 4, new_token), sink_->local_surface_id());
}

TEST_F(UnboundedFrameSinkHandlerTest,
       BrowserParentBumpBeforeRendererChildMintConverges) {
  viz::ParentLocalSurfaceIdAllocator browser;
  browser.GenerateId();
  SetFrameSink(browser.GetCurrentLocalSurfaceId());
  Submit(gfx::Rect(50, 50), gfx::Rect(50, 50));

  // Browser bumps parent and delivers it before the renderer resizes.
  browser.GenerateId();
  const viz::LocalSurfaceId parent_bumped = browser.GetCurrentLocalSurfaceId();
  handler_.SetLocalSurfaceId(parent_bumped);
  Submit(gfx::Rect(50, 50), gfx::Rect(50, 50));
  EXPECT_EQ(parent_bumped, sink_->local_surface_id());

  // Renderer resizes and mints a child id on top of the new parent sequence
  // number; browser adopts it directly with no extra merged id.
  Submit(gfx::Rect(50, 120), gfx::Rect(50, 120));
  const viz::LocalSurfaceId child_id = sink_->local_surface_id();
  EXPECT_EQ(parent_bumped.parent_sequence_number(),
            child_id.parent_sequence_number());
  EXPECT_GT(child_id.child_sequence_number(),
            parent_bumped.child_sequence_number());

  EXPECT_TRUE(browser.UpdateFromChild(child_id));
  EXPECT_EQ(child_id, browser.GetCurrentLocalSurfaceId());
}

TEST_F(UnboundedFrameSinkHandlerTest, DismissReleasesExportedResources) {
  SetFrameSink(MakeId(1));
  std::optional<bool> release;
  viz::ResourceId id = ImportResource(&release);
  SubmitWithResources({id});

  // The resource stays exported after its owner removes it, until Viz returns
  // it.
  provider().RemoveImportedResource(id);
  EXPECT_FALSE(release.has_value());

  // A dismissed sink can't receive returns, so its resources are released as
  // lost.
  DismissFrameSink();
  ASSERT_TRUE(release.has_value());
  EXPECT_TRUE(*release);
  EXPECT_EQ(0u, provider().num_resources_for_testing());
}

TEST_F(UnboundedFrameSinkHandlerTest, ReplacedSinkReleasesExportedResources) {
  SetFrameSink(MakeId(1));
  std::optional<bool> release;
  viz::ResourceId id = ImportResource(&release);
  SubmitWithResources({id});
  provider().RemoveImportedResource(id);

  SetFrameSink(MakeId(2));
  ASSERT_TRUE(release.has_value());
  EXPECT_TRUE(*release);
  EXPECT_EQ(0u, provider().num_resources_for_testing());
}

TEST_F(UnboundedFrameSinkHandlerTest, FrameWithoutLocalSurfaceIdIsDropped) {
  SetFrameSink(viz::LocalSurfaceId());
  EXPECT_FALSE(handler_.HasUnsubmittedLocalSurfaceId());
  std::optional<bool> release;
  viz::ResourceId resource = ImportResource(&release);
  SubmitWithResources({resource});
  EXPECT_EQ(0u, sink_->num_sent_frames());
  provider().RemoveImportedResource(resource);
  ASSERT_TRUE(release.has_value());
  EXPECT_FALSE(*release);

  // Frames go through once an id arrives.
  const viz::LocalSurfaceId id = MakeId(1);
  handler_.SetLocalSurfaceId(id);
  EXPECT_TRUE(handler_.HasUnsubmittedLocalSurfaceId());
  Submit(gfx::Rect(50, 50), gfx::Rect(50, 50));
  EXPECT_EQ(id, sink_->local_surface_id());
}

TEST_F(UnboundedFrameSinkHandlerTest, LocalSurfaceIdWithoutFrameSinkIsIgnored) {
  // There is nothing to submit an id to before the first frame sink...
  handler_.SetLocalSurfaceId(MakeId(1));
  EXPECT_FALSE(handler_.HasUnsubmittedLocalSurfaceId());

  // ...or once the frame sink is gone (e.g. an id that the browser sent before
  // it knew that the frame sink was lost). Keeping it would report an
  // unsubmitted id for as long as there is no frame sink.
  SetFrameSink(MakeId(1));
  Submit(gfx::Rect(50, 50), gfx::Rect(50, 50));
  DismissFrameSink();
  handler_.SetLocalSurfaceId(MakeId(2));
  EXPECT_FALSE(handler_.HasUnsubmittedLocalSurfaceId());

  // The next frame sink starts from the id that it comes with.
  const viz::LocalSurfaceId id3 = MakeId(3);
  SetFrameSink(id3);
  Submit(gfx::Rect(50, 50), gfx::Rect(50, 50));
  EXPECT_EQ(id3, sink_->local_surface_id());
}

TEST_F(UnboundedFrameSinkHandlerTest, FrameSinkThatFailsToBindIsNotKept) {
  SetFrameSink(MakeId(1));
  Submit(gfx::Rect(50, 50), gfx::Rect(50, 50));

  // The frame sink that it replaces is still dismissed.
  sink_ = nullptr;
  handler_.SetFrameSink(std::make_unique<FailsToBindLayerTreeFrameSink>(),
                        MakeId(2));
  EXPECT_FALSE(handler_.HasUnsubmittedLocalSurfaceId());

  // Frames are dropped as without a frame sink, and ids are ignored.
  std::optional<bool> release;
  viz::ResourceId resource = ImportResource(&release);
  SubmitWithResources({resource});
  provider().RemoveImportedResource(resource);
  ASSERT_TRUE(release.has_value());
  EXPECT_FALSE(*release);
  handler_.SetLocalSurfaceId(MakeId(3));
  EXPECT_FALSE(handler_.HasUnsubmittedLocalSurfaceId());

  // There is no frame sink to detach.
  DismissFrameSink();

  const viz::LocalSurfaceId id4 = MakeId(4);
  SetFrameSink(id4);
  Submit(gfx::Rect(50, 50), gfx::Rect(50, 50));
  EXPECT_EQ(id4, sink_->local_surface_id());
}

TEST_F(UnboundedFrameSinkHandlerTest, EmptyRenderPassListDropsFrame) {
  const viz::LocalSurfaceId id = MakeId(1);
  SetFrameSink(id);
  std::optional<bool> release;
  viz::ResourceId resource = ImportResource(&release);

  viz::CompositorFrame frame;
  frame.resource_list = Export({resource});
  handler_.SubmitFrame(std::move(frame));

  EXPECT_EQ(0u, sink_->num_sent_frames());
  provider().RemoveImportedResource(resource);
  ASSERT_TRUE(release.has_value());
  EXPECT_FALSE(*release);
}

TEST_F(UnboundedFrameSinkHandlerTest, EmptySizedFrameWithoutSurfaceIsDropped) {
  const viz::LocalSurfaceId id1 = MakeId(1);
  SetFrameSink(id1);

  // Viz treats a frame with an empty size as invalid, and before a frame was
  // submitted under the current id there is no size to show it at. Its
  // resources are returned right away.
  std::optional<bool> release;
  viz::ResourceId resource = ImportResource(&release);
  SubmitDropped(gfx::Rect(50, 0), {resource});
  EXPECT_TRUE(handler_.HasUnsubmittedLocalSurfaceId());
  provider().RemoveImportedResource(resource);
  ASSERT_TRUE(release.has_value());
  EXPECT_FALSE(*release);

  Submit(gfx::Rect(50, 50), gfx::Rect(50, 50));
  EXPECT_EQ(id1, sink_->local_surface_id());

  // The same goes for a new parent id...
  const viz::LocalSurfaceId id2 = MakeId(2);
  handler_.SetLocalSurfaceId(id2);
  SubmitDropped(gfx::Rect(50, 0));
  EXPECT_EQ(id2, sink_->local_surface_id());
  EXPECT_TRUE(handler_.HasUnsubmittedLocalSurfaceId());
  Submit(gfx::Rect(50, 50), gfx::Rect(10, 10, 5, 5));
  EXPECT_EQ(id2, sink_->local_surface_id());
  Submit(gfx::Rect(50, 50), gfx::Rect(10, 10, 5, 5));

  // ...and for a new scale factor, which needs a new surface as well. No child
  // id is allocated for it.
  SubmitDropped(gfx::Rect(50, 0), {}, /*device_scale_factor=*/2.0f);
  EXPECT_EQ(id2, sink_->local_surface_id());
  EXPECT_FALSE(handler_.HasUnsubmittedLocalSurfaceId());

  // Viz didn't see the damage of the dropped frame, so cc's damage isn't
  // enough for the next frame.
  const viz::CompositorRenderPass& next =
      Submit(gfx::Rect(50, 50), gfx::Rect(10, 10, 5, 5));
  EXPECT_EQ(id2, sink_->local_surface_id());
  EXPECT_EQ(gfx::Rect(50, 50), next.damage_rect);
  EXPECT_TRUE(next.has_damage_from_contributing_content);

  const viz::CompositorRenderPass& later =
      Submit(gfx::Rect(50, 50), gfx::Rect(10, 10, 5, 5));
  EXPECT_EQ(gfx::Rect(10, 10, 5, 5), later.damage_rect);
}

TEST_F(UnboundedFrameSinkHandlerTest, EmptySizedFrameIsShownAtSubmittedSize) {
  const viz::LocalSurfaceId id = MakeId(1);
  SetFrameSink(id);
  Submit(gfx::Rect(50, 50), gfx::Rect(50, 50));
  Submit(gfx::Rect(50, 50), gfx::Rect(10, 10, 5, 5));

  // The frame of an unbounded element without drawn content has an empty
  // size. It replaces what the surface on screen shows, as an empty frame of
  // that surface's size. cc's damage is for the empty size, so it is fully
  // damaged.
  const viz::CompositorRenderPass& empty =
      Submit(gfx::Rect(50, 0), gfx::Rect());
  EXPECT_EQ(id, sink_->local_surface_id());
  EXPECT_EQ(gfx::Rect(50, 50), empty.output_rect);
  EXPECT_EQ(gfx::Rect(50, 50), empty.damage_rect);
  EXPECT_TRUE(empty.has_damage_from_contributing_content);
  EXPECT_FALSE(handler_.HasUnsubmittedLocalSurfaceId());

  // Further empty frames don't change what is shown.
  const viz::CompositorRenderPass& still_empty =
      Submit(gfx::Rect(50, 0), gfx::Rect());
  EXPECT_EQ(id, sink_->local_surface_id());
  EXPECT_EQ(gfx::Rect(50, 50), still_empty.output_rect);
  EXPECT_TRUE(still_empty.damage_rect.IsEmpty());
  EXPECT_FALSE(still_empty.has_damage_from_contributing_content);

  // Content of the same size comes back under the same id, fully damaged.
  const viz::CompositorRenderPass& back =
      Submit(gfx::Rect(50, 50), gfx::Rect(10, 10, 5, 5));
  EXPECT_EQ(id, sink_->local_surface_id());
  EXPECT_EQ(gfx::Rect(50, 50), back.damage_rect);
  EXPECT_TRUE(back.has_damage_from_contributing_content);
  const viz::CompositorRenderPass& same_size =
      Submit(gfx::Rect(50, 50), gfx::Rect(10, 10, 5, 5));
  EXPECT_EQ(gfx::Rect(10, 10, 5, 5), same_size.damage_rect);

  // Content of another size gets a child id, as it does after a frame that
  // isn't empty.
  Submit(gfx::Rect(50, 0), gfx::Rect());
  EXPECT_EQ(id, sink_->local_surface_id());
  const viz::CompositorRenderPass& resized =
      Submit(gfx::Rect(50, 120), gfx::Rect(10, 10, 5, 5));
  EXPECT_TRUE(sink_->local_surface_id().IsNewerThan(id));
  EXPECT_EQ(gfx::Rect(50, 120), resized.output_rect);
  EXPECT_EQ(gfx::Rect(50, 120), resized.damage_rect);
}

TEST_F(UnboundedFrameSinkHandlerTest, FullDamageCoversEveryRenderPass) {
  // Submits a frame with the pass of a surface inside the unbounded element
  // ahead of the root pass, neither with damage.
  auto submit = [&](const gfx::Rect& root_output_rect) {
    viz::CompositorFrame frame =
        viz::CompositorFrameBuilder()
            .AddRenderPass(gfx::Rect(20, 20), gfx::Rect())
            .AddRenderPass(root_output_rect, gfx::Rect())
            .Build();
    for (const auto& pass : frame.render_pass_list) {
      pass->has_damage_from_contributing_content = false;
    }
    handler_.SubmitFrame(std::move(frame));
  };
  auto expect_fully_damaged = [&](bool fully_damaged) {
    const viz::CompositorRenderPassList& passes =
        sink_->last_sent_frame()->render_pass_list;
    ASSERT_EQ(2u, passes.size());
    for (const auto& pass : passes) {
      EXPECT_EQ(fully_damaged ? pass->output_rect : gfx::Rect(),
                pass->damage_rect);
      EXPECT_EQ(fully_damaged, pass->has_damage_from_contributing_content);
    }
  };

  // Viz keeps what it drew for a render pass that reports no damage, so full
  // damage has to be reported for every pass: under a new id...
  SetFrameSink(MakeId(1, viz::kMaxChildSequenceNumber));
  submit(gfx::Rect(50, 50));
  ASSERT_EQ(1u, sink_->num_sent_frames());
  expect_fully_damaged(true);
  submit(gfx::Rect(50, 50));
  ASSERT_EQ(2u, sink_->num_sent_frames());
  expect_fully_damaged(false);

  // ...and after a dropped frame (here a resize without a child id left),
  // whose damage Viz didn't see.
  submit(gfx::Rect(50, 120));
  ASSERT_EQ(2u, sink_->num_sent_frames());
  submit(gfx::Rect(50, 50));
  ASSERT_EQ(3u, sink_->num_sent_frames());
  expect_fully_damaged(true);
  submit(gfx::Rect(50, 50));
  ASSERT_EQ(4u, sink_->num_sent_frames());
  expect_fully_damaged(false);
}

TEST_F(UnboundedFrameSinkHandlerTest, DroppedFrameKeepsSinkExports) {
  // Export `id` in a submitted frame, then trigger a dropped frame carrying
  // `id` (via an exhausted child sequence number on resize). Dropping returns
  // only the dropped frame's reference without disturbing the sink's export.
  SetFrameSink(MakeId(1, viz::kMaxChildSequenceNumber));
  std::optional<bool> release;
  viz::ResourceId id = ImportResource(&release);
  SubmitWithResources({id});

  viz::CompositorFrame dropped =
      viz::CompositorFrameBuilder()
          .AddRenderPass(gfx::Rect(50, 120), gfx::Rect(50, 120))
          .Build();
  dropped.resource_list = Export({id});
  handler_.SubmitFrame(std::move(dropped));
  EXPECT_EQ(1u, sink_->num_sent_frames());

  provider().RemoveImportedResource(id);
  EXPECT_FALSE(release.has_value());

  DismissFrameSink();
  ASSERT_TRUE(release.has_value());
  EXPECT_TRUE(*release);
  EXPECT_EQ(0u, provider().num_resources_for_testing());
}

TEST_F(UnboundedFrameSinkHandlerTest,
       ExhaustedChildSequenceNumberDropsResizedFrame) {
  // Under TreesInViz the parent id comes from the renderer, which could send
  // the maximum child sequence number.
  const viz::LocalSurfaceId id = MakeId(1, viz::kMaxChildSequenceNumber);
  SetFrameSink(id);
  Submit(gfx::Rect(50, 50), gfx::Rect(50, 50));
  EXPECT_EQ(id, sink_->local_surface_id());
  const size_t num_sent_frames = sink_->num_sent_frames();

  // A resize can't get a new child id, so the frame is dropped and its
  // resources are returned right away instead of wrapping to an invalid id.
  std::optional<bool> release;
  viz::ResourceId resource = ImportResource(&release);
  viz::CompositorFrame frame =
      viz::CompositorFrameBuilder()
          .AddRenderPass(gfx::Rect(50, 120), gfx::Rect(50, 120))
          .Build();
  frame.resource_list = Export({resource});
  handler_.SubmitFrame(std::move(frame));
  EXPECT_EQ(num_sent_frames, sink_->num_sent_frames());
  EXPECT_EQ(id, sink_->local_surface_id());
  provider().RemoveImportedResource(resource);
  ASSERT_TRUE(release.has_value());
  EXPECT_FALSE(*release);

  // Frames at the submitted size still go through. Viz didn't see the damage
  // of the dropped frame, so the first one is fully damaged.
  const viz::CompositorRenderPass& next =
      Submit(gfx::Rect(50, 50), gfx::Rect(10, 10, 5, 5));
  EXPECT_EQ(num_sent_frames + 1, sink_->num_sent_frames());
  EXPECT_EQ(id, sink_->local_surface_id());
  EXPECT_EQ(gfx::Rect(50, 50), next.damage_rect);
  EXPECT_TRUE(next.has_damage_from_contributing_content);

  const viz::CompositorRenderPass& later =
      Submit(gfx::Rect(50, 50), gfx::Rect(10, 10, 5, 5));
  EXPECT_EQ(id, sink_->local_surface_id());
  EXPECT_EQ(gfx::Rect(10, 10, 5, 5), later.damage_rect);
}

TEST_F(UnboundedFrameSinkHandlerTest, ReturnedResourcesAreNotReleasedAgain) {
  SetFrameSink(MakeId(1));
  std::optional<bool> release;
  viz::ResourceId id = ImportResource(&release);
  SubmitWithResources({id});
  SubmitWithResources({id});
  // Also export through the main frame sink so double-returning on dismiss
  // would prematurely release it or mark it lost.
  Export({id});
  provider().RemoveImportedResource(id);

  handler_.ReclaimResources(Returned(id, 1));
  EXPECT_FALSE(release.has_value());
  handler_.ReclaimResources(Returned(id, 1));
  EXPECT_FALSE(release.has_value());

  DismissFrameSink();
  EXPECT_FALSE(release.has_value());

  provider().ReceiveReturnsFromParent(Returned(id, 1));
  ASSERT_TRUE(release.has_value());
  EXPECT_FALSE(*release);
  EXPECT_EQ(0u, provider().num_resources_for_testing());
}

TEST_F(UnboundedFrameSinkHandlerTest, DismissKeepsMainFrameReferences) {
  SetFrameSink(MakeId(1));
  std::optional<bool> release;
  viz::ResourceId id = ImportResource(&release);
  SubmitWithResources({id});
  // The same resource is also exported in a main frame.
  Export({id});
  provider().RemoveImportedResource(id);

  DismissFrameSink();
  EXPECT_FALSE(release.has_value());

  // The main frame sink returns its reference.
  provider().ReceiveReturnsFromParent(Returned(id, 1));
  ASSERT_TRUE(release.has_value());
  EXPECT_TRUE(*release);
}

TEST_F(UnboundedFrameSinkHandlerTest, ReturnsForDismissedSinkAreIgnored) {
  SetFrameSink(MakeId(1));
  std::optional<bool> release;
  viz::ResourceId id = ImportResource(&release);
  SubmitWithResources({id});
  // The same resource is also exported in a main frame.
  Export({id});
  provider().RemoveImportedResource(id);

  // Dismissing the sink released its reference as lost, so a return for it
  // that arrives afterwards must not release the main frame's reference too.
  DismissFrameSink();
  handler_.ReclaimResources(Returned(id, 1));
  EXPECT_FALSE(release.has_value());

  provider().ReceiveReturnsFromParent(Returned(id, 1));
  ASSERT_TRUE(release.has_value());
  EXPECT_TRUE(*release);
}

}  // namespace
}  // namespace cc
