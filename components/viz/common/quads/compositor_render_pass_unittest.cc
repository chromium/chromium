// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/viz/common/quads/compositor_render_pass.h"

#include <stddef.h>

#include <memory>
#include <utility>
#include <vector>

#include "components/viz/common/frame_sinks/copy_output_request.h"
#include "components/viz/common/quads/aggregated_render_pass.h"
#include "components/viz/common/quads/aggregated_render_pass_draw_quad.h"
#include "components/viz/common/quads/compositor_render_pass_draw_quad.h"
#include "components/viz/common/quads/solid_color_draw_quad.h"
#include "components/viz/common/quads/texture_draw_quad.h"
#include "components/viz/common/surfaces/region_capture_bounds.h"
#include "components/viz/common/surfaces/subtree_capture_id.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/geometry/rrect_f.h"
#include "ui/gfx/geometry/transform.h"
#include "ui/gfx/video_types.h"

namespace viz {
namespace {

static void CompareRenderPassLists(
    const CompositorRenderPassList& expected_list,
    const CompositorRenderPassList& actual_list) {
  EXPECT_EQ(expected_list.size(), actual_list.size());
  for (size_t i = 0; i < actual_list.size(); ++i) {
    CompositorRenderPass* expected = expected_list[i].get();
    CompositorRenderPass* actual = actual_list[i].get();

    EXPECT_EQ(expected->id, actual->id);
    EXPECT_EQ(expected->output_rect, actual->output_rect);
    EXPECT_EQ(expected->transform_to_root_target,
              actual->transform_to_root_target);
    EXPECT_EQ(expected->damage_rect, actual->damage_rect);
    EXPECT_EQ(expected->subtree_capture_id, actual->subtree_capture_id);
    EXPECT_EQ(expected->has_transparent_background,
              actual->has_transparent_background);
    EXPECT_EQ(expected->has_per_quad_damage, actual->has_per_quad_damage);
    EXPECT_EQ(expected->shared_quad_state_list.size(),
              actual->shared_quad_state_list.size());
    EXPECT_EQ(expected->quad_list.size(), actual->quad_list.size());

    for (auto exp_iter = expected->quad_list.cbegin(),
              act_iter = actual->quad_list.cbegin();
         exp_iter != expected->quad_list.cend(); ++exp_iter, ++act_iter) {
      EXPECT_EQ(exp_iter->rect.ToString(), act_iter->rect.ToString());
      EXPECT_EQ(exp_iter->shared_quad_state->quad_layer_rect.ToString(),
                act_iter->shared_quad_state->quad_layer_rect.ToString());
      auto* exp_rpdq = exp_iter->DynamicCast<CompositorRenderPassDrawQuad>();
      auto* act_rpdq = act_iter->DynamicCast<CompositorRenderPassDrawQuad>();
      if ((exp_rpdq)) {
        ASSERT_TRUE(act_rpdq);
        EXPECT_EQ(exp_rpdq->render_pass_id, act_rpdq->render_pass_id);
        EXPECT_EQ(exp_rpdq->filters, act_rpdq->filters);
        EXPECT_EQ(exp_rpdq->backdrop_filters, act_rpdq->backdrop_filters);
        EXPECT_EQ(exp_rpdq->backdrop_filter_bounds,
                  act_rpdq->backdrop_filter_bounds);
      }
    }
  }
}

TEST(CompositorRenderPassTest,
     AggregatedCopyShouldBeIdenticalExceptIdAndQuads) {
  AggregatedRenderPassId render_pass_id{3u};
  gfx::Rect output_rect(45, 22, 120, 13);
  gfx::Transform transform_to_root =
      gfx::Transform::Affine(1.0, 0.5, 0.5, -0.5, -1.0, 0.0);
  gfx::Rect damage_rect(56, 123, 19, 43);
  gfx::ContentColorUsage content_color_usage = gfx::ContentColorUsage::kHDR;
  bool has_transparent_background = true;
  bool cache_render_pass = false;
  bool has_damage_from_contributing_content = false;

  auto pass = std::make_unique<AggregatedRenderPass>();
  pass->SetAll(render_pass_id, output_rect, damage_rect, transform_to_root,
               content_color_usage, has_transparent_background,
               cache_render_pass, has_damage_from_contributing_content);
  pass->copy_requests.push_back(CopyOutputRequest::CreateStubForTesting());

  // Stick a quad in the pass, this should not get copied.
  SharedQuadState* shared_state = pass->CreateAndAppendSharedQuadState();
  shared_state->SetAll(gfx::Transform(), gfx::Rect(), gfx::Rect(),
                       gfx::MaskFilterInfo(), /*clip=*/std::nullopt,
                       /*contents_opaque=*/false, /*opacity_f=*/1,
                       SkBlendMode::kSrcOver, /*sorting_context=*/0,
                       /*layer_id=*/0u, /*fast_rounded_corner=*/false);

  auto* color_quad = pass->CreateAndAppendDrawQuad<SolidColorDrawQuad>();
  color_quad->SetNew(pass->shared_quad_state_list.back(), gfx::Rect(),
                     gfx::Rect(), SkColor4f(), false);

  AggregatedRenderPassId new_render_pass_id{63u};

  auto copy = pass->Copy(new_render_pass_id);
  EXPECT_EQ(new_render_pass_id, copy->id);
  EXPECT_EQ(pass->output_rect, copy->output_rect);
  EXPECT_EQ(pass->transform_to_root_target, copy->transform_to_root_target);
  EXPECT_EQ(pass->damage_rect, copy->damage_rect);
  EXPECT_EQ(pass->content_color_usage, copy->content_color_usage);
  EXPECT_EQ(pass->has_transparent_background, copy->has_transparent_background);
  EXPECT_EQ(pass->cache_render_pass, copy->cache_render_pass);
  EXPECT_EQ(pass->has_damage_from_contributing_content,
            copy->has_damage_from_contributing_content);
  EXPECT_EQ(0u, copy->quad_list.size());

  // The copy request should not be copied/duplicated.
  EXPECT_EQ(1u, pass->copy_requests.size());
  EXPECT_EQ(0u, copy->copy_requests.size());
}

TEST(CompositorRenderPassTest, CopyAllShouldBeIdentical) {
  CompositorRenderPassList pass_list;

  CompositorRenderPassId id{3};
  gfx::Rect output_rect(45, 22, 120, 13);
  gfx::Transform transform_to_root =
      gfx::Transform::Affine(1.0, 0.5, 0.5, -0.5, -1.0, 0.0);
  gfx::Rect damage_rect(56, 123, 19, 43);
  bool has_transparent_background = true;
  bool cache_render_pass = false;
  bool has_damage_from_contributing_content = false;
  bool has_per_quad_damage = false;

  auto pass = CompositorRenderPass::Create();
  pass->SetAll(id, output_rect, damage_rect, transform_to_root,
               SubtreeCaptureId(base::Token(0u, 1u)), output_rect.size(),
               ViewTransitionElementResourceId(), has_transparent_background,
               cache_render_pass, has_damage_from_contributing_content,
               has_per_quad_damage);

  // Two quads using one shared state.
  SharedQuadState* shared_state1 = pass->CreateAndAppendSharedQuadState();
  shared_state1->SetAll(gfx::Transform(), gfx::Rect(0, 0, 1, 1), gfx::Rect(),
                        gfx::MaskFilterInfo(), /*clip=*/std::nullopt,
                        /*contents_opaque=*/false, /*opacity_f=*/1,
                        SkBlendMode::kSrcOver, /*sorting_context=*/0,
                        /*layer_id=*/0u, /*fast_rounded_corner=*/false);

  auto* color_quad1 = pass->CreateAndAppendDrawQuad<SolidColorDrawQuad>();
  color_quad1->SetNew(pass->shared_quad_state_list.back(),
                      gfx::Rect(1, 1, 1, 1), gfx::Rect(1, 1, 1, 1), SkColor4f(),
                      false);

  auto* color_quad2 = pass->CreateAndAppendDrawQuad<SolidColorDrawQuad>();
  color_quad2->SetNew(pass->shared_quad_state_list.back(),
                      gfx::Rect(2, 2, 2, 2), gfx::Rect(2, 2, 2, 2), SkColor4f(),
                      false);

  // And two quads using another shared state.
  SharedQuadState* shared_state2 = pass->CreateAndAppendSharedQuadState();
  shared_state2->SetAll(gfx::Transform(), gfx::Rect(0, 0, 2, 2), gfx::Rect(),
                        gfx::MaskFilterInfo(), /*clip=*/std::nullopt,
                        /*contents_opaque=*/false, /*opacity_f=*/1,
                        SkBlendMode::kSrcOver, /*sorting_context=*/0,
                        /*layer_id=*/0u, /*fast_rounded_corner=*/false);

  auto* color_quad3 = pass->CreateAndAppendDrawQuad<SolidColorDrawQuad>();
  color_quad3->SetNew(pass->shared_quad_state_list.back(),
                      gfx::Rect(3, 3, 3, 3), gfx::Rect(3, 3, 3, 3), SkColor4f(),
                      false);

  auto* color_quad4 = pass->CreateAndAppendDrawQuad<SolidColorDrawQuad>();
  color_quad4->SetNew(pass->shared_quad_state_list.back(),
                      gfx::Rect(4, 4, 4, 4), gfx::Rect(4, 4, 4, 4), SkColor4f(),
                      false);

  // A second render pass with a quad.
  CompositorRenderPassId contrib_id{4};
  gfx::Rect contrib_output_rect(10, 15, 12, 17);
  gfx::Transform contrib_transform_to_root =
      gfx::Transform::Affine(1.0, 0.5, 0.5, -0.5, -1.0, 0.0);
  gfx::Rect contrib_damage_rect(11, 16, 10, 15);
  bool contrib_has_transparent_background = true;
  bool contrib_cache_render_pass = false;
  bool contrib_has_damage_from_contributing_content = false;
  bool contrib_has_per_quad_damage = false;

  auto contrib = CompositorRenderPass::Create();
  contrib->SetAll(contrib_id, contrib_output_rect, contrib_damage_rect,
                  contrib_transform_to_root,
                  SubtreeCaptureId(base::Token(0u, 2u)),
                  contrib_output_rect.size(), ViewTransitionElementResourceId(),
                  contrib_has_transparent_background, contrib_cache_render_pass,
                  contrib_has_damage_from_contributing_content,
                  contrib_has_per_quad_damage);

  SharedQuadState* contrib_shared_state =
      contrib->CreateAndAppendSharedQuadState();
  contrib_shared_state->SetAll(
      gfx::Transform(), gfx::Rect(0, 0, 2, 2), gfx::Rect(),
      gfx::MaskFilterInfo(), /*clip=*/std::nullopt, /*contents_opaque=*/false,
      /*opacity_f=*/1, SkBlendMode::kSrcOver, /*sorting_context=*/0,
      /*layer_id=*/0u, /*fast_rounded_corner=*/false);

  auto* contrib_quad = contrib->CreateAndAppendDrawQuad<SolidColorDrawQuad>();
  contrib_quad->SetNew(contrib->shared_quad_state_list.back(),
                       gfx::Rect(3, 3, 3, 3), gfx::Rect(3, 3, 3, 3),
                       SkColor4f(), false);

  // And a CompositorRenderPassDrawQuad for the contributing pass.
  auto pass_quad = std::make_unique<CompositorRenderPassDrawQuad>();
  pass_quad->SetNew(pass->shared_quad_state_list.back(), contrib_output_rect,
                    contrib_output_rect, contrib_id, ResourceId(1u),
                    gfx::RectF(), gfx::Size(), false);

  std::optional<SkPath> backdrop_filter_bounds(SkPath::RRect(
      SkRRect(gfx::RRectF{10, 20, 130, 140, 1, 2, 3, 4, 5, 6, 7, 8})));
  pass_quad->SetFilters(
      /*filters=*/cc::FilterOperations(
          {cc::FilterOperation::CreateOpacityFilter(0.5)}),
      /*backdrop_filters=*/
      cc::FilterOperations({cc::FilterOperation::CreateInvertFilter(1.0)}),
      /*backdrop_filter_bounds=*/backdrop_filter_bounds,
      /*filters_scale=*/gfx::Vector2dF(1.0f, 1.0f),
      /*filters_origin=*/gfx::PointF(),
      /*backdrop_filter_quality=*/1.0f);

  pass_list.push_back(std::move(pass));
  pass_list.push_back(std::move(contrib));

  // Make a copy with CopyAll().
  CompositorRenderPassList copy_list;
  CompositorRenderPass::CopyAllForTest(pass_list, &copy_list);

  CompareRenderPassLists(pass_list, copy_list);
}

TEST(CompositorRenderPassTest, CopyAllWithCulledQuads) {
  CompositorRenderPassList pass_list;

  CompositorRenderPassId id{3};
  gfx::Rect output_rect(45, 22, 120, 13);
  gfx::Transform transform_to_root =
      gfx::Transform::Affine(1.0, 0.5, 0.5, -0.5, -1.0, 0.0);
  gfx::Rect damage_rect(56, 123, 19, 43);
  bool has_transparent_background = true;
  bool cache_render_pass = false;
  bool has_damage_from_contributing_content = false;
  bool has_per_quad_damage = false;
  auto pass = CompositorRenderPass::Create();
  pass->SetAll(id, output_rect, damage_rect, transform_to_root,
               SubtreeCaptureId(), output_rect.size(),
               ViewTransitionElementResourceId(), has_transparent_background,
               cache_render_pass, has_damage_from_contributing_content,
               has_per_quad_damage);

  // A shared state with a quad.
  SharedQuadState* shared_state1 = pass->CreateAndAppendSharedQuadState();
  shared_state1->SetAll(gfx::Transform(), gfx::Rect(0, 0, 1, 1), gfx::Rect(),
                        gfx::MaskFilterInfo(), /*clip=*/std::nullopt,
                        /*contents_opaque=*/false, /*opacity_f=*/1,
                        SkBlendMode::kSrcOver, /*sorting_context=*/0,
                        /*layer_id=*/0u, /*fast_rounded_corner=*/false);

  auto* color_quad1 = pass->CreateAndAppendDrawQuad<SolidColorDrawQuad>();
  color_quad1->SetNew(pass->shared_quad_state_list.back(),
                      gfx::Rect(1, 1, 1, 1), gfx::Rect(1, 1, 1, 1), SkColor4f(),
                      false);

  // A shared state with no quads, they were culled.
  SharedQuadState* shared_state2 = pass->CreateAndAppendSharedQuadState();
  shared_state2->SetAll(gfx::Transform(), gfx::Rect(0, 0, 2, 2), gfx::Rect(),
                        gfx::MaskFilterInfo(), /*clip=*/std::nullopt,
                        /*contents_opaque=*/false, /*opacity_f=*/1,
                        SkBlendMode::kSrcOver, /*sorting_context=*/0,
                        /*layer_id=*/0u, /*fast_rounded_corner=*/false);

  // A second shared state with no quads.
  SharedQuadState* shared_state3 = pass->CreateAndAppendSharedQuadState();
  shared_state3->SetAll(gfx::Transform(), gfx::Rect(0, 0, 2, 2), gfx::Rect(),
                        gfx::MaskFilterInfo(), /*clip=*/std::nullopt,
                        /*contents_opaque=*/false, /*opacity_f=*/1,
                        SkBlendMode::kSrcOver, /*sorting_context=*/0,
                        /*layer_id=*/0u, /*fast_rounded_corner=*/false);

  // A last shared state with a quad again.
  SharedQuadState* shared_state4 = pass->CreateAndAppendSharedQuadState();
  shared_state4->SetAll(gfx::Transform(), gfx::Rect(0, 0, 2, 2), gfx::Rect(),
                        gfx::MaskFilterInfo(), /*clip=*/std::nullopt,
                        /*contents_opaque=*/false, /*opacity_f=*/1,
                        SkBlendMode::kSrcOver, /*sorting_context=*/0,
                        /*layer_id=*/0u, /*fast_rounded_corner=*/false);

  auto* color_quad2 = pass->CreateAndAppendDrawQuad<SolidColorDrawQuad>();
  color_quad2->SetNew(pass->shared_quad_state_list.back(),
                      gfx::Rect(3, 3, 3, 3), gfx::Rect(3, 3, 3, 3), SkColor4f(),
                      false);

  pass_list.push_back(std::move(pass));

  // Make a copy with CopyAll().
  CompositorRenderPassList copy_list;
  CompositorRenderPass::CopyAllForTest(pass_list, &copy_list);

  CompareRenderPassLists(pass_list, copy_list);
}

TEST(CompositorRenderPassTest, ReplacedQuadsShouldntMove) {
  auto pass = CompositorRenderPass::Create();
  SharedQuadState* quad_state = pass->CreateAndAppendSharedQuadState();
  auto* quad = pass->quad_list.AllocateAndConstruct<SolidColorDrawQuad>();
  gfx::Rect quad_rect(1, 2, 3, 4);
  quad->SetNew(quad_state, quad_rect, quad_rect, SkColor4f(), false);
  pass->ReplaceExistingQuadWithSolidColor(pass->quad_list.begin(), SkColor4f(),
                                          SkBlendMode::kSrcOver);
  EXPECT_EQ(pass->quad_list.begin()->rect, quad_rect);
}

TEST(CompositorRenderPassTest, ReplacedQuadsShouldntBeOpaque) {
  auto pass = CompositorRenderPass::Create();
  SharedQuadState* quad_state = pass->CreateAndAppendSharedQuadState();
  auto* quad = pass->quad_list.AllocateAndConstruct<SolidColorDrawQuad>();
  gfx::Rect quad_rect(1, 2, 3, 4);
  quad->SetNew(quad_state, quad_rect, quad_rect, SkColor4f(), false);
  pass->ReplaceExistingQuadWithSolidColor(pass->quad_list.begin(), SkColor4f(),
                                          SkBlendMode::kSrcOver);
  EXPECT_FALSE(pass->quad_list.begin()->shared_quad_state->are_contents_opaque);
}

TEST(CompositorRenderPassTest, ReplacedQuadsGetColor) {
  auto pass = CompositorRenderPass::Create();
  const SharedQuadState* quad_state = pass->CreateAndAppendSharedQuadState();
  auto* quad = pass->quad_list.AllocateAndConstruct<SolidColorDrawQuad>();
  const gfx::Rect quad_rect(1, 2, 3, 4);
  quad->SetNew(quad_state, quad_rect, quad_rect, SkColors::kRed, false);
  pass->ReplaceExistingQuadWithSolidColor(
      pass->quad_list.begin(), SkColors::kGreen, SkBlendMode::kSrcOver);
  EXPECT_EQ(SkColors::kGreen, quad->color);
}

TEST(CompositorRenderPassTest, ReplacedQuadsGetBlendMode) {
  auto pass = CompositorRenderPass::Create();
  SharedQuadState* quad_state = pass->CreateAndAppendSharedQuadState();
  // Make |are_contents_opaque| already false, to test that the blend mode is
  // recognized as a reason for needing a new |SharedQuadState|.
  quad_state->are_contents_opaque = false;
  auto* quad = pass->quad_list.AllocateAndConstruct<SolidColorDrawQuad>();
  const gfx::Rect quad_rect(1, 2, 3, 4);
  quad->SetNew(quad_state, quad_rect, quad_rect, SkColor4f(), false);
  pass->ReplaceExistingQuadWithSolidColor(pass->quad_list.begin(), SkColor4f(),
                                          SkBlendMode::kDstOut);
  EXPECT_EQ(SkBlendMode::kDstOut, quad->shared_quad_state->blend_mode);
}

TEST(CompositorRenderPassTest,
     ReplacedQuadsKeepOldSharedQuadStateWhenPossible) {
  auto pass = CompositorRenderPass::Create();
  SharedQuadState* quad_state = pass->CreateAndAppendSharedQuadState();
  quad_state->are_contents_opaque = false;
  quad_state->blend_mode = SkBlendMode::kSoftLight;
  auto* quad = pass->quad_list.AllocateAndConstruct<SolidColorDrawQuad>();
  const gfx::Rect quad_rect(1, 2, 3, 4);
  quad->SetNew(quad_state, quad_rect, quad_rect, SkColors::kRed, false);
  pass->ReplaceExistingQuadWithSolidColor(
      pass->quad_list.begin(), SkColors::kGreen, SkBlendMode::kSoftLight);
  EXPECT_EQ(quad_state, quad->shared_quad_state);
}

TEST(CompositorRenderPassTest, HolePunchedQuadsShouldntBeOpaque) {
  auto pass = CompositorRenderPass::Create();
  SharedQuadState* quad_state = pass->CreateAndAppendSharedQuadState();
  auto* quad = pass->quad_list.AllocateAndConstruct<SolidColorDrawQuad>();
  gfx::Rect quad_rect(1, 2, 3, 4);
  quad->SetNew(quad_state, quad_rect, quad_rect, SkColors::kRed, false);
  bool quad_was_opaque = false;
  pass->ReplaceExistingQuadWithHolePunch(pass->quad_list.begin(),
                                         &quad_was_opaque);
  EXPECT_TRUE(quad_was_opaque);
  EXPECT_FALSE(pass->quad_list.begin()->shared_quad_state->are_contents_opaque);
  EXPECT_EQ(SkBlendMode::kSrcOver, quad->shared_quad_state->blend_mode);
  EXPECT_EQ(SolidColorDrawQuad::MaterialCast(quad)->color,
            SkColors::kTransparent);
}

TEST(CompositorRenderPassTest, HolePunchedQuadsGetBlendMode) {
  auto pass = CompositorRenderPass::Create();
  SharedQuadState* quad_state = pass->CreateAndAppendSharedQuadState();
  // Make |are_contents_opaque| already false, to test that the blend mode is
  // recognized as a reason for needing a new |SharedQuadState|.
  quad_state->are_contents_opaque = false;
  auto* quad = pass->quad_list.AllocateAndConstruct<SolidColorDrawQuad>();
  const gfx::Rect quad_rect(1, 2, 3, 4);
  quad->SetNew(quad_state, quad_rect, quad_rect, SkColor4f(), false);
  // Forcing (kSrcOver) blending causes the resulting quad to be kBlack
  // with kDstOut blending.
  quad->needs_blending = true;
  bool quad_was_opaque = true;
  pass->ReplaceExistingQuadWithHolePunch(pass->quad_list.begin(),
                                         &quad_was_opaque);
  EXPECT_FALSE(quad_was_opaque);
  EXPECT_EQ(SkBlendMode::kDstOut, quad->shared_quad_state->blend_mode);
  EXPECT_EQ(SolidColorDrawQuad::MaterialCast(quad)->color, SkColors::kBlack);
}

TEST(CompositorRenderPassTest, AggregatedRenderPassHasInsecureCopyRequest) {
  auto pass = std::make_unique<AggregatedRenderPass>();
  EXPECT_FALSE(pass->HasInsecureCopyRequest());

  // `video_capture_enabled` alone does not count as an insecure copy request.
  pass->video_capture_enabled = true;
  EXPECT_FALSE(pass->HasInsecureCopyRequest());

  auto secure_request = CopyOutputRequest::CreateStubForTesting();
  secure_request->set_is_secure(true);
  pass->copy_requests.push_back(std::move(secure_request));
  EXPECT_FALSE(pass->HasInsecureCopyRequest());

  // CopyOutputRequest defaults to insecure (fail-closed).
  pass->copy_requests.push_back(CopyOutputRequest::CreateStubForTesting());
  EXPECT_TRUE(pass->HasInsecureCopyRequest());

  pass->copy_requests.clear();
  auto insecure_request = CopyOutputRequest::CreateStubForTesting();
  insecure_request->set_is_secure(false);
  pass->copy_requests.push_back(std::move(insecure_request));
  EXPECT_TRUE(pass->HasInsecureCopyRequest());
}

TEST(CompositorRenderPassTest, AggregatedRenderPassHasProtectedVideo) {
  auto pass = std::make_unique<AggregatedRenderPass>();
  SharedQuadState* sqs = pass->CreateAndAppendSharedQuadState();
  EXPECT_FALSE(pass->HasProtectedVideo());

  auto* color_quad = pass->CreateAndAppendDrawQuad<SolidColorDrawQuad>();
  color_quad->SetNew(sqs, gfx::Rect(10, 10), gfx::Rect(10, 10), SkColors::kRed,
                     false);
  EXPECT_FALSE(pass->HasProtectedVideo());

  // Embedded child render passes are not inspected; only direct quads count.
  auto* rpdq = pass->CreateAndAppendDrawQuad<AggregatedRenderPassDrawQuad>();
  rpdq->SetNew(sqs, gfx::Rect(10, 10), gfx::Rect(10, 10),
               AggregatedRenderPassId{2}, kInvalidResourceId, gfx::RectF(),
               gfx::Size(), /*force_anti_aliasing_off=*/false);
  EXPECT_FALSE(pass->HasProtectedVideo());

  auto* tex_quad = pass->CreateAndAppendDrawQuad<TextureDrawQuad>();
  tex_quad->SetNew(sqs, gfx::Rect(10, 10), gfx::Rect(10, 10),
                   /*needs_blending=*/false, ResourceId(1u), gfx::PointF(),
                   gfx::PointF(10.0f, 10.0f), SkColors::kBlack,
                   /*nearest=*/false, /*secure_output=*/false,
                   gfx::ProtectedVideoType::kClear,
                   /*is_tex_coords_normalized=*/false);
  EXPECT_FALSE(tex_quad->IsProtectedVideo());
  EXPECT_FALSE(pass->HasProtectedVideo());

  // Clear video frame is not protected video.
  tex_quad->is_video_frame = true;
  EXPECT_FALSE(tex_quad->IsProtectedVideo());
  EXPECT_FALSE(pass->HasProtectedVideo());

  // Any non-kClear `protected_video_type` counts as protected video, regardless
  // of `is_video_frame`.
  tex_quad->is_video_frame = false;
  tex_quad->protected_video_type = gfx::ProtectedVideoType::kSoftwareProtected;
  EXPECT_TRUE(tex_quad->IsProtectedVideo());
  EXPECT_TRUE(pass->HasProtectedVideo());

  tex_quad->is_video_frame = true;
  tex_quad->protected_video_type = gfx::ProtectedVideoType::kHardwareProtected;
  EXPECT_TRUE(tex_quad->IsProtectedVideo());
  EXPECT_TRUE(pass->HasProtectedVideo());
}

}  // namespace
}  // namespace viz
