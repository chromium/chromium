// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/viz/service/surfaces/surface.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/run_loop.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/simple_test_tick_clock.h"
#include "base/test/test_future.h"
#include "base/unguessable_token.h"
#include "cc/test/scheduler_test_common.h"
#include "components/viz/common/features.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "components/viz/common/quads/compositor_frame_transition_directive.h"
#include "components/viz/common/surfaces/parent_local_surface_id_allocator.h"
#include "components/viz/common/surfaces/subtree_capture_id.h"
#include "components/viz/service/frame_sinks/compositor_frame_sink_support.h"
#include "components/viz/service/frame_sinks/frame_sink_manager_impl.h"
#include "components/viz/service/surfaces/pending_copy_output_request.h"
#include "components/viz/service/surfaces/surface_dependency_deadline.h"
#include "components/viz/test/begin_frame_args_test.h"
#include "components/viz/test/compositor_frame_helpers.h"
#include "components/viz/test/fake_external_begin_frame_source.h"
#include "components/viz/test/mock_compositor_frame_sink_client.h"
#include "components/viz/test/test_surface_id_allocator.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/size.h"

namespace viz {
namespace {

constexpr FrameSinkId kArbitraryFrameSinkId(1, 1);
constexpr bool kIsRoot = true;
const uint64_t kBeginFrameSourceId = 1337;

class SurfaceTest : public testing::Test {
 public:
  SurfaceTest() : frame_sink_manager_(FrameSinkManagerImpl::InitParams()) {}

 protected:
  std::unique_ptr<base::SimpleTestTickClock> now_src_;
  FrameSinkManagerImpl frame_sink_manager_;
};

TEST_F(SurfaceTest, PresentationCallback) {
  constexpr gfx::Size kSurfaceSize(300, 300);
  constexpr gfx::Rect kDamageRect(0, 0);
  const LocalSurfaceId local_surface_id(6, base::UnguessableToken::Create());

  MockCompositorFrameSinkClient client;
  auto support = std::make_unique<CompositorFrameSinkSupport>(
      &client, &frame_sink_manager_, kArbitraryFrameSinkId, kIsRoot);
  uint32_t frame_token = kInvalidFrameToken;
  {
    CompositorFrame frame =
        CompositorFrameBuilder()
            .AddRenderPass(gfx::Rect(kSurfaceSize), kDamageRect)
            .SetBeginFrameSourceId(kBeginFrameSourceId)
            .Build();
    frame_token = frame.metadata.frame_token;
    ASSERT_NE(frame_token, kInvalidFrameToken);
    EXPECT_CALL(client, DidReceiveCompositorFrameAck(testing::_)).Times(1);
    support->SubmitCompositorFrame(local_surface_id, std::move(frame));
    testing::Mock::VerifyAndClearExpectations(&client);
  }

  {
    // Replaces previous frame. The previous frame with token 1 will be
    // discarded.
    CompositorFrame frame =
        CompositorFrameBuilder()
            .AddRenderPass(gfx::Rect(kSurfaceSize), kDamageRect)
            .SetBeginFrameSourceId(kBeginFrameSourceId)
            .Build();
    EXPECT_CALL(client, DidReceiveCompositorFrameAck(testing::_)).Times(1);
    support->SubmitCompositorFrame(local_surface_id, std::move(frame));
    ASSERT_EQ(1u, support->timing_details().size());
    EXPECT_EQ(frame_token, support->timing_details().begin()->first);
    testing::Mock::VerifyAndClearExpectations(&client);
  }
}

TEST_F(SurfaceTest, SurfaceIds) {
  for (size_t i = 0; i < 3; ++i) {
    ParentLocalSurfaceIdAllocator allocator;
    allocator.GenerateId();
    LocalSurfaceId id1 = allocator.GetCurrentLocalSurfaceId();
    allocator.GenerateId();
    LocalSurfaceId id2 = allocator.GetCurrentLocalSurfaceId();
    EXPECT_NE(id1, id2);
  }
}

void TestCopyResultCallback(bool* called,
                            base::OnceClosure finished,
                            std::unique_ptr<CopyOutputResult> result) {
  *called = true;
  std::move(finished).Run();
}

// Test that CopyOutputRequests can outlive the current frame and be
// aggregated on the next frame.
TEST_F(SurfaceTest, CopyRequestLifetime) {
  SurfaceManager* surface_manager = frame_sink_manager_.surface_manager();
  auto support = std::make_unique<CompositorFrameSinkSupport>(
      nullptr, &frame_sink_manager_, kArbitraryFrameSinkId, kIsRoot);

  LocalSurfaceId local_surface_id(6, base::UnguessableToken::Create());
  SurfaceId surface_id(kArbitraryFrameSinkId, local_surface_id);
  CompositorFrame frame = MakeDefaultCompositorFrame(kBeginFrameSourceId);
  support->SubmitCompositorFrame(local_surface_id, std::move(frame));
  Surface* surface = surface_manager->GetSurfaceForId(surface_id);
  ASSERT_TRUE(surface);

  bool copy_called = false;
  base::RunLoop copy_runloop;
  support->RequestCopyOfOutput(std::make_unique<PendingCopyOutputRequest>(
      local_surface_id, SubtreeCaptureId(),
      std::make_unique<CopyOutputRequest>(
          CopyOutputRequest::ResultFormat::RGBA,
          CopyOutputRequest::ResultDestination::kSystemMemory,
          base::BindOnce(&TestCopyResultCallback, &copy_called,
                         copy_runloop.QuitClosure()))));
  surface->TakeCopyOutputRequestsFromClient();
  EXPECT_TRUE(surface_manager->GetSurfaceForId(surface_id));
  EXPECT_FALSE(copy_called);

  uint64_t max_frame = 3, start_id = 200;
  for (uint64_t i = 0; i < max_frame; ++i) {
    frame = CompositorFrameBuilder().Build();
    frame.render_pass_list.push_back(CompositorRenderPass::Create());
    frame.render_pass_list.back()->id =
        CompositorRenderPassId{i * 3 + start_id};
    frame.render_pass_list.push_back(CompositorRenderPass::Create());
    frame.render_pass_list.back()->id =
        CompositorRenderPassId{i * 3 + start_id + 1};
    frame.render_pass_list.push_back(CompositorRenderPass::Create());
    frame.render_pass_list.back()->SetNew(
        CompositorRenderPassId{i * 3 + start_id + 2}, gfx::Rect(0, 0, 20, 20),
        gfx::Rect(), gfx::Transform());
    support->SubmitCompositorFrame(local_surface_id, std::move(frame));
  }

  CompositorRenderPassId last_pass_id{(max_frame - 1) * 3 + start_id + 2};

  // The copy request should stay on the Surface as new frames are activated.
  EXPECT_FALSE(copy_called);
  ASSERT_EQ(3u, surface->GetActiveFrame().render_pass_list.size());
  EXPECT_TRUE(
      surface->GetActiveFrame().render_pass_list[0]->copy_requests.empty());
  EXPECT_TRUE(
      surface->GetActiveFrame().render_pass_list[1]->copy_requests.empty());
  auto& last_pass = surface->GetActiveFrame().render_pass_list.back();
  EXPECT_EQ(last_pass_id, last_pass->id);
  EXPECT_EQ(1u, last_pass->copy_requests.size());

  // Deleted requests will auto-send an empty result.
  last_pass->copy_requests.clear();
  copy_runloop.Run();
  EXPECT_TRUE(copy_called);
}

TEST_F(SurfaceTest, CopyRequestErrorWhenNoActiveFrame) {
  SurfaceManager* surface_manager = frame_sink_manager_.surface_manager();
  now_src_ = std::make_unique<base::SimpleTestTickClock>();
  surface_manager->SetTickClockForTesting(now_src_.get());
  auto support = std::make_unique<CompositorFrameSinkSupport>(
      nullptr, &frame_sink_manager_, kArbitraryFrameSinkId, kIsRoot);

  // Submit a frame blocked on an activation dependency so the surface exists
  // without an active frame.
  LocalSurfaceId local_surface_id(6, base::UnguessableToken::Create());
  SurfaceId surface_id(kArbitraryFrameSinkId, local_surface_id);
  SurfaceId dependency_id(FrameSinkId(2, 2),
                          LocalSurfaceId(1, base::UnguessableToken::Create()));
  CompositorFrame pending_frame =
      CompositorFrameBuilder()
          .AddDefaultRenderPass()
          .SetActivationDependencies({dependency_id})
          .SetDeadline(FrameDeadline(now_src_->NowTicks(), 10u,
                                     BeginFrameArgs::DefaultInterval(), false))
          .Build();
  support->SubmitCompositorFrame(local_surface_id, std::move(pending_frame));
  Surface* surface = surface_manager->GetSurfaceForId(surface_id);
  ASSERT_TRUE(surface);
  ASSERT_FALSE(surface->HasActiveFrame());

  // Requesting a copy directly on a surface with no active frame reports
  // `kNoActiveFrame`.
  base::test::TestFuture<std::unique_ptr<CopyOutputResult>> future;
  surface->RequestCopyOfOutput(std::make_unique<PendingCopyOutputRequest>(
      local_surface_id, SubtreeCaptureId(),
      std::make_unique<CopyOutputRequest>(
          CopyOutputRequest::ResultFormat::RGBA,
          CopyOutputRequest::ResultDestination::kSystemMemory,
          future.GetCallback())));
  const auto& result = future.Get();
  ASSERT_TRUE(result);
  EXPECT_TRUE(result->IsEmpty());
  EXPECT_EQ(result->error(), CopyOutputResult::Error::kNoActiveFrame);
}

TEST_F(SurfaceTest, CopyRequestErrorWhenSurfaceDestroyed) {
  SurfaceManager* surface_manager = frame_sink_manager_.surface_manager();
  auto support = std::make_unique<CompositorFrameSinkSupport>(
      nullptr, &frame_sink_manager_, kArbitraryFrameSinkId, kIsRoot);

  LocalSurfaceId local_surface_id(6, base::UnguessableToken::Create());
  SurfaceId surface_id(kArbitraryFrameSinkId, local_surface_id);
  support->SubmitCompositorFrame(
      local_surface_id, MakeDefaultCompositorFrame(kBeginFrameSourceId));
  Surface* surface = surface_manager->GetSurfaceForId(surface_id);
  ASSERT_TRUE(surface);
  ASSERT_TRUE(surface->HasActiveFrame());

  base::test::TestFuture<std::unique_ptr<CopyOutputResult>> future;
  surface->RequestCopyOfOutput(std::make_unique<PendingCopyOutputRequest>(
      local_surface_id, SubtreeCaptureId(),
      std::make_unique<CopyOutputRequest>(
          CopyOutputRequest::ResultFormat::RGBA,
          CopyOutputRequest::ResultDestination::kSystemMemory,
          future.GetCallback())));
  support->EvictSurface(local_surface_id);
  surface_manager->GarbageCollectSurfaces();
  EXPECT_FALSE(surface_manager->GetSurfaceForId(surface_id));

  const auto& result = future.Get();
  ASSERT_TRUE(result);
  EXPECT_TRUE(result->IsEmpty());
  EXPECT_EQ(result->error(), CopyOutputResult::Error::kSurfaceDestroyed);
}

// Verify activate referenced surfaces is correct when there are two surface
// references to overlapping surface ranges. In particular the two surface
// ranges are (S1, S1) and (S1, S2). When both S1 and S2 activate active
// referenced surfaces should include both S1 and S2. See
// https://crbug.com/1275605 for more context.
TEST_F(SurfaceTest, ActiveSurfaceReferencesWithOverlappingReferences) {
  constexpr gfx::Rect output_rect(100, 100);
  SurfaceManager* surface_manager = frame_sink_manager_.surface_manager();

  auto root_support = std::make_unique<CompositorFrameSinkSupport>(
      nullptr, &frame_sink_manager_, kArbitraryFrameSinkId,
      /*is_root=*/true);
  TestSurfaceIdAllocator root_surface_id(kArbitraryFrameSinkId);

  auto child_support1 = std::make_unique<CompositorFrameSinkSupport>(
      nullptr, &frame_sink_manager_, FrameSinkId(2, 1), /*is_root=*/false);
  TestSurfaceIdAllocator child_surface_id1(child_support1->frame_sink_id());

  auto child_support2 = std::make_unique<CompositorFrameSinkSupport>(
      nullptr, &frame_sink_manager_, FrameSinkId(3, 1), /*is_root=*/false);
  TestSurfaceIdAllocator child_surface_id2(child_support2->frame_sink_id());

  // Submit a root frame with two SurfaceDrawQuads. The first SurfaceDrawQuad
  // embeds |child_support1|. The second SurfaceDrawQuad embeds |child_support2|
  // but has |child_support1| as a fallback which mimics a navigating renderer.
  // Note that |old_surface_range| and |navigation_surface_range| overlap.
  SurfaceRange old_surface_range(child_surface_id1, child_surface_id1);
  SurfaceRange navigation_surface_range(child_surface_id1, child_surface_id2);
  auto root_render_pass =
      RenderPassBuilder(CompositorRenderPassId{1}, output_rect)
          .AddSurfaceQuad(output_rect, old_surface_range)
          .AddSurfaceQuad(output_rect, navigation_surface_range)
          .Build();

  {
    CompositorFrame frame = MakeCompositorFrame(root_render_pass->DeepCopy());
    EXPECT_THAT(
        frame.metadata.referenced_surfaces,
        testing::ElementsAre(old_surface_range, navigation_surface_range));

    root_support->SubmitCompositorFrame(root_surface_id.local_surface_id(),
                                        std::move(frame));
  }

  Surface* root_surface = surface_manager->GetSurfaceForId(root_surface_id);
  ASSERT_TRUE(root_surface);

  // No active references yet because no child surfaces have been submitted yet.
  EXPECT_THAT(root_surface->active_referenced_surfaces(), testing::IsEmpty());

  // Submit something to the second child surface and verify it's now included
  // in active referenced surfaces.
  child_support2->SubmitCompositorFrame(
      child_surface_id2.local_surface_id(),
      MakeDefaultCompositorFrame(kBeginFrameSourceId));
  EXPECT_TRUE(surface_manager->GetSurfaceForId(child_surface_id2));
  EXPECT_THAT(root_surface->active_referenced_surfaces(),
              testing::ElementsAre(child_surface_id2));

  // Submit something to the first child surface and verify both are in active
  // surface references. Note this order of activation is "backwards" as
  // normally the |child_surface_id1| would have activated first if the browser
  // is navigating away from it but if the first renderer is slow to produce
  // content the order can be reversed.
  child_support1->SubmitCompositorFrame(
      child_surface_id1.local_surface_id(),
      MakeDefaultCompositorFrame(kBeginFrameSourceId));
  EXPECT_TRUE(surface_manager->GetSurfaceForId(child_surface_id1));
  EXPECT_THAT(root_surface->active_referenced_surfaces(),
              testing::ElementsAre(child_surface_id1, child_surface_id2));

  // Resubmit root frame with the same SurfaceDrawQuads and verify active
  // surface references are unchanged.
  root_support->SubmitCompositorFrame(
      root_surface_id.local_surface_id(),
      MakeCompositorFrame(std::move(root_render_pass)));
  EXPECT_THAT(root_surface->active_referenced_surfaces(),
              testing::ElementsAre(child_surface_id1, child_surface_id2));

  // Submit a new root frame without the reference to the first child surface
  // and verify |child_surface_id1| is no longer part of active referenced
  // surfaces.
  {
    SurfaceRange post_navigation_surface_range(child_surface_id2,
                                               child_surface_id2);
    CompositorFrame frame =
        CompositorFrameBuilder()
            .AddRenderPass(
                RenderPassBuilder(CompositorRenderPassId{1}, output_rect)
                    .AddSurfaceQuad(output_rect, post_navigation_surface_range))
            .Build();

    root_support->SubmitCompositorFrame(root_surface_id.local_surface_id(),
                                        std::move(frame));
  }

  EXPECT_THAT(root_surface->active_referenced_surfaces(),
              testing::ElementsAre(child_surface_id2));
}

TEST_F(SurfaceTest, PendingCopySurfaceIncludedInActiveReferencedSurfaces) {
  SurfaceManager* surface_manager = frame_sink_manager_.surface_manager();

  gfx::Rect rect(5, 5);

  auto support = std::make_unique<CompositorFrameSinkSupport>(
      nullptr, &frame_sink_manager_, kArbitraryFrameSinkId,
      /*is_root=*/false);

  TestSurfaceIdAllocator allocator(kArbitraryFrameSinkId);
  SurfaceId prev_id = allocator.Get();
  allocator.Increment();
  SurfaceId curr_id = allocator.Get();

  {
    CompositorFrame frame =
        MakeCompositorFrame(RenderPassBuilder(CompositorRenderPassId{1}, rect)
                                .AddSolidColorQuad(rect, SkColors::kBlue)
                                .AddSolidColorQuad(rect, SkColors::kBlue)
                                .Build());
    support->SubmitCompositorFrame(prev_id.local_surface_id(),
                                   std::move(frame));
  }
  {
    CompositorFrame frame =
        MakeCompositorFrame(RenderPassBuilder(CompositorRenderPassId{2}, rect)
                                .AddSolidColorQuad(rect, SkColors::kBlue)
                                .AddSolidColorQuad(rect, SkColors::kBlue)
                                .Build());
    frame.metadata.screenshot_destination =
        blink::SameDocNavigationScreenshotDestinationToken(
            base::UnguessableToken::Create());
    support->SubmitCompositorFrame(curr_id.local_surface_id(),
                                   std::move(frame));
  }

  auto* curr_surface = surface_manager->GetSurfaceForId(curr_id);
  ASSERT_TRUE(curr_surface);
  ASSERT_THAT(curr_surface->active_referenced_surfaces(),
              ::testing::UnorderedElementsAre(prev_id));

  curr_surface->ResetPendingCopySurfaceId();
  ASSERT_TRUE(curr_surface->active_referenced_surfaces().empty());
}

// Verifies that when a pending parent surface activates as a fallback, any
// referenced child surfaces that activate via deadline inheritance are
// properly included in the parent's active referenced surfaces.
TEST_F(SurfaceTest, ActiveReferencedSurfacesOnFallbackActivation) {
  SurfaceManager* surface_manager = frame_sink_manager_.surface_manager();

  constexpr FrameSinkId fs_child(10, 1);
  constexpr FrameSinkId fs_parent(20, 1);
  constexpr FrameSinkId fs_embedder(30, 1);

  auto child_support = std::make_unique<CompositorFrameSinkSupport>(
      nullptr, &frame_sink_manager_, fs_child, /*is_root=*/false);
  auto parent_support = std::make_unique<CompositorFrameSinkSupport>(
      nullptr, &frame_sink_manager_, fs_parent, /*is_root=*/false);
  auto embedder_support = std::make_unique<CompositorFrameSinkSupport>(
      nullptr, &frame_sink_manager_, fs_embedder, /*is_root=*/false);

  const base::UnguessableToken token_child = base::UnguessableToken::Create();
  const base::UnguessableToken token_parent = base::UnguessableToken::Create();
  const base::UnguessableToken token_embedder =
      base::UnguessableToken::Create();

  SurfaceId unresolvable_dep(
      FrameSinkId(99, 1),
      LocalSurfaceId(1, 1, base::UnguessableToken::Create()));

  auto build_frame = [](std::vector<SurfaceId> deps,
                        std::vector<SurfaceRange> refs) {
    return CompositorFrameBuilder()
        .AddRenderPass(gfx::Rect(10, 10), gfx::Rect(10, 10))
        .SetActivationDependencies(std::move(deps))
        .SetReferencedSurfaces(std::move(refs))
        .SetDeadline(FrameDeadline(base::TimeTicks::Now(), 10000u,
                                   base::Milliseconds(16), false))
        .Build();
  };

  // Step 1: Submit child frame with an unresolvable dependency. Child stays
  // pending and has a temporary reference.
  LocalSurfaceId child_lsid(1, 1, token_child);
  SurfaceId child_id(fs_child, child_lsid);
  child_support->SubmitCompositorFrame(
      child_lsid,
      build_frame({unresolvable_dep}, {SurfaceRange(unresolvable_dep)}));

  Surface* child_surface = surface_manager->GetSurfaceForId(child_id);
  ASSERT_TRUE(child_surface);
  EXPECT_FALSE(child_surface->HasActiveFrame());
  EXPECT_TRUE(child_surface->HasPendingFrame());

  // Step 2: Submit parent frame referencing the child surface, but blocked
  // on an unresolvable dependency. Parent stays pending.
  LocalSurfaceId parent_lsid(1, 1, token_parent);
  SurfaceId parent_id(fs_parent, parent_lsid);
  parent_support->SubmitCompositorFrame(
      parent_lsid,
      build_frame({unresolvable_dep},
                  {SurfaceRange(child_id), SurfaceRange(unresolvable_dep)}));

  Surface* parent_surface = surface_manager->GetSurfaceForId(parent_id);
  ASSERT_TRUE(parent_surface);
  EXPECT_FALSE(parent_surface->HasActiveFrame());
  EXPECT_TRUE(parent_surface->HasPendingFrame());

  // Step 3: Embedder submits a frame depending on a newer surface in parent's
  // allocation group. This triggers fallback activation of parent(1, 1).
  LocalSurfaceId embedder_lsid(1, 1, token_embedder);
  SurfaceId parent_newer_id(fs_parent, LocalSurfaceId(2, 1, token_parent));
  embedder_support->SubmitCompositorFrame(embedder_lsid,
                                          build_frame({parent_newer_id}, {}));

  // Parent(1, 1) should now be activated as a fallback.
  EXPECT_TRUE(parent_surface->HasActiveFrame());
  EXPECT_FALSE(parent_surface->HasPendingFrame());

  // Child(1, 1) should also be activated via inherited deadline.
  EXPECT_TRUE(child_surface->HasActiveFrame());
  EXPECT_FALSE(child_surface->HasPendingFrame());

  // Parent must include child in its active referenced surfaces.
  EXPECT_THAT(parent_surface->active_referenced_surfaces(),
              testing::Contains(child_id));

  // SurfaceManager must record the reference from parent to child.
  EXPECT_THAT(surface_manager->GetSurfacesReferencedByParent(parent_id),
              testing::Contains(child_id));
}

class ImmediateActivationSurfaceTest : public SurfaceTest {
 public:
  ImmediateActivationSurfaceTest() = default;
  ~ImmediateActivationSurfaceTest() override = default;

  void SetUp() override {
    SurfaceTest::SetUp();
    now_src_ = std::make_unique<base::SimpleTestTickClock>();
    frame_sink_manager_.surface_manager()->SetTickClockForTesting(
        now_src_.get());
  }

  base::TimeTicks Now() { return now_src_->NowTicks(); }
};

// Checks that submitting a compositor frame with a dependency always results in
// activation dependencies if we have no interaction.
TEST_F(ImmediateActivationSurfaceTest, WithNoInteraction) {
  constexpr gfx::Rect output_rect(100, 100);
  SurfaceManager* surface_manager = frame_sink_manager_.surface_manager();

  auto root_support = std::make_unique<CompositorFrameSinkSupport>(
      nullptr, &frame_sink_manager_, kArbitraryFrameSinkId,
      /*is_root=*/true);
  TestSurfaceIdAllocator root_surface_id(kArbitraryFrameSinkId);

  auto child_support = std::make_unique<CompositorFrameSinkSupport>(
      nullptr, &frame_sink_manager_, FrameSinkId(2, 1), /*is_root=*/false);
  TestSurfaceIdAllocator child_surface_id(child_support->frame_sink_id());

  // Submit a root frame with one SurfaceDrawQuad. The SurfaceDrawQuad embeds
  // |child_support| as it would with an OOPIF.
  SurfaceRange surface_range(child_surface_id);
  auto root_render_pass =
      RenderPassBuilder(CompositorRenderPassId{1}, output_rect)
          .AddSurfaceQuad(output_rect, surface_range)
          .Build();

  {
    CompositorFrame frame = MakeCompositorFrame(root_render_pass->DeepCopy());
    frame.metadata.activation_dependencies.emplace_back(
        SurfaceId(child_surface_id), 4u);
    frame.metadata.deadline =
        FrameDeadline(Now(), 4u, BeginFrameArgs::DefaultInterval(), false);
    EXPECT_THAT(frame.metadata.referenced_surfaces,
                testing::ElementsAre(surface_range));
    root_support->SubmitCompositorFrame(root_surface_id.local_surface_id(),
                                        std::move(frame));
  }

  Surface* surface = surface_manager->GetSurfaceForId(root_surface_id);
  EXPECT_FALSE(surface->activation_dependencies().empty());
}

// Checks that submitting a compositor frame with a dependency and interaction
// does not result in activation dependencies.
TEST_F(ImmediateActivationSurfaceTest, WithInteraction) {
  constexpr gfx::Rect output_rect(100, 100);
  SurfaceManager* surface_manager = frame_sink_manager_.surface_manager();

  auto root_support = std::make_unique<CompositorFrameSinkSupport>(
      nullptr, &frame_sink_manager_, kArbitraryFrameSinkId,
      /*is_root=*/true);
  TestSurfaceIdAllocator root_surface_id(kArbitraryFrameSinkId);

  auto child_support = std::make_unique<CompositorFrameSinkSupport>(
      nullptr, &frame_sink_manager_, FrameSinkId(2, 1), /*is_root=*/false);
  TestSurfaceIdAllocator child_surface_id(child_support->frame_sink_id());

  // Submit a root frame with one SurfaceDrawQuad. The SurfaceDrawQuad embeds
  // |child_support| as it would with an OOPIF.
  SurfaceRange surface_range(child_surface_id);
  auto root_render_pass =
      RenderPassBuilder(CompositorRenderPassId{1}, output_rect)
          .AddSurfaceQuad(output_rect, surface_range)
          .Build();

  {
    CompositorFrame frame = MakeCompositorFrame(root_render_pass->DeepCopy());
    frame.metadata.activation_dependencies.emplace_back(
        SurfaceId(child_surface_id), 4u);
    frame.metadata.deadline =
        FrameDeadline(Now(), 4u, BeginFrameArgs::DefaultInterval(), false);
    frame.metadata.is_handling_interaction = true;
    EXPECT_THAT(frame.metadata.referenced_surfaces,
                testing::ElementsAre(surface_range));
    root_support->SubmitCompositorFrame(root_surface_id.local_surface_id(),
                                        std::move(frame));
  }

  Surface* surface = surface_manager->GetSurfaceForId(root_surface_id);
  EXPECT_TRUE(surface->activation_dependencies().empty());
}

// Checks that modifying surface activation group vector while iterating through
// the existing entries doesn't cause problems.
TEST_F(SurfaceTest, RentrantSurfaceActivationGroups) {
  SurfaceManager* surface_manager = frame_sink_manager_.surface_manager();

  auto will_invalidate_support = std::make_unique<CompositorFrameSinkSupport>(
      nullptr, &frame_sink_manager_, kArbitraryFrameSinkId, /*is_root=*/false);
  auto y1_support = std::make_unique<CompositorFrameSinkSupport>(
      nullptr, &frame_sink_manager_, FrameSinkId(3, 1), /*is_root=*/false);
  auto y2_support = std::make_unique<CompositorFrameSinkSupport>(
      nullptr, &frame_sink_manager_, FrameSinkId(4, 1), /*is_root=*/false);

  // Builds a frame with dependencies and a long deadline for activation.
  auto build_frame = [](std::vector<SurfaceId> deps,
                        std::vector<SurfaceRange> refs) {
    return CompositorFrameBuilder()
        .AddRenderPass(gfx::Rect(10, 10), gfx::Rect(10, 10))
        .SetActivationDependencies(std::move(deps))
        .SetReferencedSurfaces(std::move(refs))
        .SetDeadline(FrameDeadline(base::TimeTicks::Now(), 10000u,
                                   base::Milliseconds(16), false))
        .Build();
  };

  // Each of these SurfaceIds are from the same FrameSinkId but have different
  // embed_tokens therefore different SurfaceAllocationGroups.
  std::vector<SurfaceRange> malicious_refs;
  malicious_refs.reserve(100);
  for (int i = 0; i < 100; i++) {
    SurfaceId sid(kArbitraryFrameSinkId,
                  LocalSurfaceId(i, 1, base::UnguessableToken::Create()));
    malicious_refs.emplace_back(sid);
  }

  // A SurfaceAllocationGroup for `dep1` is added immediately but groups for
  // `malicious_refs` are only added once the CompositorFrame activates.
  SurfaceId dep1(kArbitraryFrameSinkId,
                 LocalSurfaceId(1, 1, base::UnguessableToken::Create()));
  LocalSurfaceId y1_lsid(1, 1, base::UnguessableToken::Create());
  y1_support->SubmitCompositorFrame(y1_lsid,
                                    build_frame({dep1}, malicious_refs));

  SurfaceId dep2(kArbitraryFrameSinkId,
                 LocalSurfaceId(2, 1, base::UnguessableToken::Create()));
  LocalSurfaceId y2_lsid(1, 1, base::UnguessableToken::Create());
  y2_support->SubmitCompositorFrame(y2_lsid, build_frame({dep2}, {}));

  // There will be two SurfaceAllocationGroups for `kArbitraryFrameSinkId` at
  // this point. WillNotRegisterNewSurfaces() will be called on each allocation
  // groups, first for `y1_lsid` group which activates the surface and add 100
  // more SurfaceAllocationGroups to the vector. This tests that modifying
  // the vector being iterated doesn't cause problems.
  surface_manager->InvalidateFrameSinkId(kArbitraryFrameSinkId);

  // Both y1 and y2 surfaces are now active.
  EXPECT_TRUE(surface_manager->GetSurfaceForId(
      SurfaceId(y1_support->frame_sink_id(), y1_lsid)));
  EXPECT_TRUE(surface_manager->GetSurfaceForId(
      SurfaceId(y2_support->frame_sink_id(), y2_lsid)));
}

// Regression test for iterator invalidation in
// SurfaceAllocationGroup::OnFirstSurfaceActivation().
TEST_F(SurfaceTest, ActiveEmbeddersIteratorInvalidation) {
  // We need three FrameSinkIds:
  //   fs_target: surfaces that belong to the target allocation groups G1 and G2
  //   fs_e1, fs_e2: embedder surfaces that reference G1
  constexpr FrameSinkId fs_target(2, 1);
  constexpr FrameSinkId fs_e1(3, 1);
  constexpr FrameSinkId fs_e2(4, 1);

  auto target_support = std::make_unique<CompositorFrameSinkSupport>(
      nullptr, &frame_sink_manager_, fs_target, /*is_root=*/false);
  auto e1_support = std::make_unique<CompositorFrameSinkSupport>(
      nullptr, &frame_sink_manager_, fs_e1, /*is_root=*/false);
  auto e2_support = std::make_unique<CompositorFrameSinkSupport>(
      nullptr, &frame_sink_manager_, fs_e2, /*is_root=*/false);

  // Two different embed tokens on the same FrameSinkId = two allocation groups.
  const base::UnguessableToken token_g1 = base::UnguessableToken::Create();
  const base::UnguessableToken token_g2 = base::UnguessableToken::Create();

  // SurfaceIds in allocation group G1 (token_g1).
  SurfaceId sid_g1_start(fs_target, LocalSurfaceId(1, 1, token_g1));
  SurfaceId sid_g1_activating(fs_target, LocalSurfaceId(2, 1, token_g1));

  // SurfaceId in allocation group G2 (token_g2).
  SurfaceId sid_g2_end(fs_target, LocalSurfaceId(1, 1, token_g2));

  // A dependency that will never be resolved, keeping the G2 surface pending.
  SurfaceId unresolvable_dep(
      FrameSinkId(99, 1),
      LocalSurfaceId(1, 1, base::UnguessableToken::Create()));

  auto build_frame = [](std::vector<SurfaceId> deps,
                        std::vector<SurfaceRange> refs) {
    return CompositorFrameBuilder()
        .AddRenderPass(gfx::Rect(10, 10), gfx::Rect(10, 10))
        .SetActivationDependencies(std::move(deps))
        .SetReferencedSurfaces(std::move(refs))
        .SetDeadline(FrameDeadline(base::TimeTicks::Now(), 10000u,
                                   base::Milliseconds(16), false))
        .Build();
  };

  // Step 1: Submit a pending frame in G2. The activation dependency keeps it
  // pending so GetLatestInFlightSurface won't find an active surface yet.
  LocalSurfaceId g2_lsid(1, 1, token_g2);
  target_support->SubmitCompositorFrame(g2_lsid,
                                        build_frame({unresolvable_dep}, {}));

  // Step 2: E1 references SurfaceRange(sid_g1_start → sid_g2_end). Because
  // HasDifferentEmbedTokens() is true and no active surface exists in the
  // range, E1 becomes an active embedder of BOTH G1 (start) and G2 (end).
  LocalSurfaceId e1_lsid(1, 1, base::UnguessableToken::Create());
  e1_support->SubmitCompositorFrame(
      e1_lsid, build_frame({}, {SurfaceRange(sid_g1_start, sid_g2_end)}));

  // Step 3: E2 references G1 directly. E2 becomes an active embedder of G1.
  // Now G1 has two active embedders: E1 and E2.
  LocalSurfaceId e2_lsid(1, 1, base::UnguessableToken::Create());
  e2_support->SubmitCompositorFrame(
      e2_lsid, build_frame({}, {SurfaceRange(sid_g1_start)}));

  // Step 4: Activate surface in G1 to trigger OnFirstSurfaceActivation(S)
  // which iterates over the `active_embedders_` flat_set {E1, E2}.
  // The OnChildActivatedForActiveFrame() callback chain for E1 leads to
  // UnregisterActiveEmbedder(E1) being called which mutates the flat_set.
  LocalSurfaceId g1_lsid(2, 1, token_g1);
  target_support->SubmitCompositorFrame(g1_lsid, build_frame({}, {}));

  // If we reach here without crashing on ASAN, the fix is in place (or the call
  // chain didn't trigger). Verify surfaces exist.
  SurfaceManager* surface_manager = frame_sink_manager_.surface_manager();
  EXPECT_TRUE(surface_manager->GetSurfaceForId(SurfaceId(fs_target, g1_lsid)));
}

// Verifies that when `features::kBypassOutdatedSurfaceActivation` is enabled,
// a parent surface with an activation dependency on an inactive, outdated child
// surface ID activates immediately without deadlocking if a newer surface ID
// in the same allocation group is already active.
TEST_F(SurfaceTest, BypassOutdatedSurfaceActivation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kBypassOutdatedSurfaceActivation);

  // Establish independent sink interfaces representing embedder (parent) and
  // target (child) execution streams.
  constexpr FrameSinkId fs_parent(2, 1);
  constexpr FrameSinkId fs_child(3, 1);

  auto parent_support = std::make_unique<CompositorFrameSinkSupport>(
      nullptr, &frame_sink_manager_, fs_parent, /*is_root=*/true);
  auto child_support = std::make_unique<CompositorFrameSinkSupport>(
      nullptr, &frame_sink_manager_, fs_child, /*is_root=*/false);

  // Allocate a shared embedding scope for the child sequence to model an
  // unfulfilled historic frame demand alongside an active presentation state.
  const base::UnguessableToken child_token = base::UnguessableToken::Create();

  SurfaceId child_inactive_id(fs_child, LocalSurfaceId(1, 1, child_token));
  SurfaceId child_active_id(fs_child, LocalSurfaceId(2, 1, child_token));

  // Configure a baseline frame template with an extended deadline to ensure
  // activation dependencies are strictly evaluated rather than timing out.
  auto build_frame = [](std::vector<SurfaceId> deps) {
    return CompositorFrameBuilder()
        .AddRenderPass(gfx::Rect(10, 10), gfx::Rect(10, 10))
        .SetActivationDependencies(std::move(deps))
        // Arbitrary large deadline (10,000 frames) guarantees the surface
        // remains pending/blocked on dependencies instead of activating early.
        .SetDeadline(FrameDeadline(base::TimeTicks::Now(), 10000u,
                                   base::Milliseconds(16), false))
        .Build();
  };

  // Step 1: Submit an active frame for the newer child surface ID.
  child_support->SubmitCompositorFrame(child_active_id.local_surface_id(),
                                       build_frame({}));

  SurfaceManager* surface_manager = frame_sink_manager_.surface_manager();
  Surface* child_surface = surface_manager->GetSurfaceForId(child_active_id);
  ASSERT_TRUE(child_surface);
  EXPECT_TRUE(child_surface->HasActiveFrame());

  // Step 2: Submit a parent frame with an activation dependency on the older,
  // inactive child surface ID.
  LocalSurfaceId parent_lsid(1, 1, base::UnguessableToken::Create());
  parent_support->SubmitCompositorFrame(parent_lsid,
                                        build_frame({child_inactive_id}));

  // Verify that the parent surface activates immediately because the outdated
  // activation dependency is bypassed by the newer active surface in the same
  // allocation group.
  Surface* parent_surface =
      surface_manager->GetSurfaceForId(SurfaceId(fs_parent, parent_lsid));
  ASSERT_TRUE(parent_surface);
  EXPECT_TRUE(parent_surface->HasActiveFrame());
  EXPECT_TRUE(parent_surface->activation_dependencies().empty());
}

// Tests that reentrant surface activation doesn't cause a stale
// SurfaceAllocationGroup* to be stored. See crbug.com/540357382 for details.
TEST_F(SurfaceTest, ReentrantSurfaceActivationStaleAllocationGroup) {
  SurfaceManager* surface_manager = frame_sink_manager_.surface_manager();

  constexpr FrameSinkId fs_c1(10, 1);
  constexpr FrameSinkId fs_c2(20, 1);
  constexpr FrameSinkId fs_s(30, 1);

  auto c1_support = std::make_unique<CompositorFrameSinkSupport>(
      nullptr, &frame_sink_manager_, fs_c1, /*is_root=*/false);
  auto c2_support = std::make_unique<CompositorFrameSinkSupport>(
      nullptr, &frame_sink_manager_, fs_c2, /*is_root=*/false);
  auto s_support = std::make_unique<CompositorFrameSinkSupport>(
      nullptr, &frame_sink_manager_, fs_s, /*is_root=*/false);

  const base::UnguessableToken token_c1 = base::UnguessableToken::Create();
  const base::UnguessableToken token_c2 = base::UnguessableToken::Create();
  const base::UnguessableToken token_s = base::UnguessableToken::Create();

  SurfaceId unresolvable_dep(
      FrameSinkId(99, 1),
      LocalSurfaceId(1, 1, base::UnguessableToken::Create()));

  auto build_frame = [](std::vector<SurfaceId> deps,
                        std::vector<SurfaceRange> refs) {
    return CompositorFrameBuilder()
        .AddRenderPass(gfx::Rect(10, 10), gfx::Rect(10, 10))
        .SetActivationDependencies(std::move(deps))
        .SetReferencedSurfaces(std::move(refs))
        .SetDeadline(FrameDeadline(base::TimeTicks::Now(), 10000u,
                                   base::Milliseconds(16), false))
        .Build();
  };

  // Step 1: Submit C1 frame with an unresolvable dependency. This creates
  // allocation group G1 and keeps C1 pending.
  LocalSurfaceId c1_lsid(2, 1, token_c1);
  SurfaceId c1_surface_id(fs_c1, c1_lsid);
  c1_support->SubmitCompositorFrame(
      c1_lsid,
      build_frame({unresolvable_dep}, {SurfaceRange(unresolvable_dep)}));

  // Step 2: Submit C2 frame with an unresolvable dependency and referencing
  // C1's surface. This creates allocation group G2 and keeps C2 pending.
  LocalSurfaceId c2_lsid(1, 1, token_c2);
  c2_support->SubmitCompositorFrame(
      c2_lsid, build_frame({unresolvable_dep}, {SurfaceRange(unresolvable_dep),
                                                SurfaceRange(c1_surface_id)}));

  // Step 3: Submit surface S that would trigger reentrancy. S depends on an
  // older surface in G1, so C1(2, 1) satisfies it, and a newer surface in G2,
  // so C2(1, 1) activates as a fallback. The animate transition directive
  // ensures that reentrant OnActivationDependencyResolved() returns early
  // instead of hitting `CHECK(pending_frame_data_)`.
  SurfaceId c1_older_surface_id(fs_c1, LocalSurfaceId(1, 1, token_c1));
  SurfaceId c2_newer_surface_id(fs_c2, LocalSurfaceId(2, 1, token_c2));

  CompositorFrame s_frame = build_frame(
      {c1_older_surface_id, c2_newer_surface_id},
      {SurfaceRange(c1_older_surface_id), SurfaceRange(c2_newer_surface_id)});
  s_frame.metadata.transition_directives.push_back(
      CompositorFrameTransitionDirective::CreateAnimate(
          blink::ViewTransitionToken(), /*maybe_cross_frame_sink=*/false,
          /*sequence_id=*/1, /*delay_layer_tree_view_deletion=*/true));

  LocalSurfaceId s_lsid(1, 1, token_s);
  s_support->SubmitCompositorFrame(s_lsid, std::move(s_frame));

  // Step 4: Remove C2's reference to C1 so G1 has no active embedders.
  c2_support->SubmitCompositorFrame(c2_lsid, build_frame({}, {}));

  // Destroy C1 and garbage collect. This deletes C1 and destroys G1.
  c1_support.reset();
  surface_manager->GarbageCollectSurfaces();

  // Step 5: Submit a new frame for S. UpdateActivationDependencies() iterates
  // `blocking_allocation_groups_` which shouldn't contain G1.
  s_support->SubmitCompositorFrame(s_lsid, build_frame({}, {}));
}

TEST_F(SurfaceTest, PerDependencyDeadlines) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kPerDependencyDeadlines);

  constexpr FrameSinkId fs_parent(1, 1);
  constexpr FrameSinkId fs_child1(2, 1);
  constexpr FrameSinkId fs_child2(3, 1);

  auto parent_support = std::make_unique<CompositorFrameSinkSupport>(
      nullptr, &frame_sink_manager_, fs_parent, /*is_root=*/true);
  auto child1_support = std::make_unique<CompositorFrameSinkSupport>(
      nullptr, &frame_sink_manager_, fs_child1, /*is_root=*/false);
  auto child2_support = std::make_unique<CompositorFrameSinkSupport>(
      nullptr, &frame_sink_manager_, fs_child2, /*is_root=*/false);

  LocalSurfaceId child1_lsid(1, 1, base::UnguessableToken::Create());
  LocalSurfaceId child2_lsid(1, 1, base::UnguessableToken::Create());
  SurfaceId child1_id(fs_child1, child1_lsid);
  SurfaceId child2_id(fs_child2, child2_lsid);

  // Step 1: Submit an active frame for child1 so it is already active.
  child1_support->SubmitCompositorFrame(
      child1_lsid, CompositorFrameBuilder()
                       .AddRenderPass(gfx::Rect(10, 10), gfx::Rect(10, 10))
                       .Build());

  SurfaceManager* surface_manager = frame_sink_manager_.surface_manager();
  Surface* child1_surface = surface_manager->GetSurfaceForId(child1_id);
  ASSERT_TRUE(child1_surface);
  EXPECT_TRUE(child1_surface->HasActiveFrame());

  // Step 2: Submit a parent frame depending on child1 (already active) with
  // deadline 2 frames, and child2 (inactive) with deadline 5 frames.
  base::TimeTicks frame_start_time = base::TimeTicks::Now();
  base::TimeDelta frame_interval = base::Milliseconds(16);
  FrameDeadline frame_deadline(frame_start_time, 100u, frame_interval,
                               /*use_default_lower_bound_deadline=*/false);

  LocalSurfaceId parent_lsid(1, 1, base::UnguessableToken::Create());
  SurfaceId parent_id(fs_parent, parent_lsid);

  CompositorFrame parent_frame =
      CompositorFrameBuilder()
          .AddRenderPass(gfx::Rect(10, 10), gfx::Rect(10, 10))
          .SetActivationDependencies(std::vector<SurfaceIdAndDeadline>{
              SurfaceIdAndDeadline(child1_id, 2u),
              SurfaceIdAndDeadline(child2_id, 5u)})
          .SetDeadline(frame_deadline)
          .Build();

  parent_support->SubmitCompositorFrame(parent_lsid, std::move(parent_frame));

  Surface* parent_surface = surface_manager->GetSurfaceForId(parent_id);
  ASSERT_TRUE(parent_surface);
  // The frame should not immediately activate because child2 is not active.
  EXPECT_FALSE(parent_surface->HasActiveFrame());
  EXPECT_TRUE(parent_surface->HasPendingFrame());

  // Check deadline_: child1 is already active so it should not be in
  // dependency_deadlines_. child2 is still pending, so its deadline is
  // converted to wall time and tracked in dependency_deadlines_.
  ASSERT_TRUE(parent_surface->deadline_for_testing());
  EXPECT_FALSE(parent_surface->deadline_for_testing()->HasDeadlinePassed());
  const auto& dep_deadlines =
      parent_surface->deadline_for_testing()->dependency_deadlines_for_testing();
  EXPECT_EQ(dep_deadlines.size(), 1u);
  EXPECT_FALSE(dep_deadlines.contains(child1_id));
  ASSERT_TRUE(dep_deadlines.contains(child2_id));
  base::TimeTicks expected_child2_deadline =
      frame_start_time + 5u * frame_interval;
  EXPECT_EQ(dep_deadlines.at(child2_id), expected_child2_deadline);
}

TEST_F(SurfaceTest, DuplicateActivationDependenciesWithDifferentDeadlines) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kPerDependencyDeadlines);

  constexpr FrameSinkId fs_parent(1, 1);
  constexpr FrameSinkId fs_child(2, 1);

  auto parent_support = std::make_unique<CompositorFrameSinkSupport>(
      nullptr, &frame_sink_manager_, fs_parent, /*is_root=*/true);

  LocalSurfaceId child_lsid(1, 1, base::UnguessableToken::Create());
  SurfaceId child_id(fs_child, child_lsid);

  base::TimeTicks frame_start_time = base::TimeTicks::Now();
  base::TimeDelta frame_interval = base::Milliseconds(16);
  FrameDeadline frame_deadline(frame_start_time, 100u, frame_interval,
                               /*use_default_lower_bound_deadline=*/false);

  LocalSurfaceId parent_lsid(1, 1, base::UnguessableToken::Create());
  SurfaceId parent_id(fs_parent, parent_lsid);

  // Submit a frame with duplicate activation dependencies having different
  // deadlines.
  CompositorFrame parent_frame =
      CompositorFrameBuilder()
          .AddRenderPass(gfx::Rect(10, 10), gfx::Rect(10, 10))
          .SetActivationDependencies(std::vector<SurfaceIdAndDeadline>{
              SurfaceIdAndDeadline(child_id, 2u),
              SurfaceIdAndDeadline(child_id, 5u)})
          .SetDeadline(frame_deadline)
          .Build();

  parent_support->SubmitCompositorFrame(parent_lsid, std::move(parent_frame));

  SurfaceManager* surface_manager = frame_sink_manager_.surface_manager();
  Surface* parent_surface = surface_manager->GetSurfaceForId(parent_id);
  ASSERT_TRUE(parent_surface);
  EXPECT_FALSE(parent_surface->HasActiveFrame());
  EXPECT_TRUE(parent_surface->HasPendingFrame());

  // Verify that the duplicate dependency was deduplicated and the last deadline
  // was used.
  ASSERT_TRUE(parent_surface->deadline_for_testing());
  EXPECT_FALSE(parent_surface->deadline_for_testing()->HasDeadlinePassed());
  const auto& dep_deadlines =
      parent_surface->deadline_for_testing()->dependency_deadlines_for_testing();
  EXPECT_EQ(dep_deadlines.size(), 1u);
  ASSERT_TRUE(dep_deadlines.contains(child_id));
  base::TimeTicks expected_deadline = frame_start_time + 5u * frame_interval;
  EXPECT_EQ(dep_deadlines.at(child_id), expected_deadline);
}


}  // namespace
}  // namespace viz
