// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/viz/service/display/overlay_processor_surface_control.h"

#include <variant>

#include "base/android/device_info.h"
#include "base/test/scoped_feature_list.h"
#include "components/viz/common/features.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/color_space.h"
#include "ui/gfx/geometry/test/geometry_util.h"
#include "ui/gfx/video_types.h"
#include "ui/gl/gl_features.h"

namespace viz {

TEST(OverlayCandidateValidatorSurfaceControlTest, NoClipOrNegativeOffset) {
  OverlayCandidate candidate;
  candidate.display_rect = gfx::RectF(10.f, 10.f);
  candidate.uv_rect = gfx::RectF(1.f, 1.f);
  candidate.overlay_handled = false;

  OverlayCandidateList candidates;
  candidates.push_back(candidate);

  OverlayProcessorSurfaceControl processor;
  processor.CheckOverlaySupport(std::nullopt, &candidates);
  EXPECT_TRUE(candidates.at(0).overlay_handled);
  EXPECT_RECTF_EQ(candidates.at(0).display_rect, gfx::RectF(10.f, 10.f));
}

TEST(OverlayProcessorSurfaceControlTest, Clipped) {
  OverlayCandidate candidate;
  candidate.display_rect = gfx::RectF(10.f, 10.f);
  candidate.uv_rect = gfx::RectF(1.f, 1.f);
  candidate.clip_rect = gfx::Rect(2, 2, 5, 5);
  candidate.overlay_handled = false;

  OverlayCandidateList candidates;
  candidates.push_back(candidate);

  OverlayProcessorSurfaceControl processor;
  processor.CheckOverlaySupport(std::nullopt, &candidates);
  EXPECT_TRUE(candidates.at(0).overlay_handled);
  EXPECT_RECTF_EQ(candidates.at(0).display_rect,
                  gfx::RectF(2.f, 2.f, 5.f, 5.f));
  EXPECT_RECTF_EQ(candidates.at(0).uv_rect, gfx::RectF(0.2f, 0.2f, 0.5f, 0.5f));
}

TEST(OverlayProcessorSurfaceControlTest, NegativeOffset) {
  OverlayCandidate candidate;
  candidate.display_rect = gfx::RectF(-2.f, -4.f, 10.f, 10.f);
  candidate.uv_rect = gfx::RectF(0.5f, 0.5f);
  candidate.overlay_handled = false;

  OverlayCandidateList candidates;
  candidates.push_back(candidate);

  OverlayProcessorSurfaceControl processor;
  processor.CheckOverlaySupport(std::nullopt, &candidates);
  EXPECT_TRUE(candidates.at(0).overlay_handled);
  EXPECT_RECTF_EQ(candidates.at(0).display_rect,
                  gfx::RectF(0.f, 0.f, 8.f, 6.f));
  EXPECT_RECTF_EQ(candidates.at(0).uv_rect, gfx::RectF(0.1f, 0.2f, 0.4f, 0.3f));
}

TEST(OverlayProcessorSurfaceControlTest, ClipAndNegativeOffset) {
  OverlayCandidate candidate;
  candidate.display_rect = gfx::RectF(-5.0f, -5.0f, 10.0f, 10.0f);
  candidate.uv_rect = gfx::RectF(0.5f, 0.5f, 0.5f, 0.5f);
  candidate.clip_rect = gfx::Rect(5, 5);
  candidate.overlay_handled = false;

  OverlayCandidateList candidates;
  candidates.push_back(candidate);

  OverlayProcessorSurfaceControl processor;
  processor.CheckOverlaySupport(std::nullopt, &candidates);
  EXPECT_TRUE(candidates.at(0).overlay_handled);
  EXPECT_RECTF_EQ(candidates.at(0).display_rect,
                  gfx::RectF(0.f, 0.f, 5.f, 5.f));
  EXPECT_RECTF_EQ(candidates.at(0).uv_rect,
                  gfx::RectF(0.75f, 0.75f, 0.25f, 0.25f));
}

TEST(OverlayProcessorSurfaceControlTest, DisplayTransformOverlayVFlip) {
  OverlayCandidate candidate;
  candidate.display_rect = gfx::RectF(10, 10, 50, 100);
  candidate.overlay_handled = false;

  OverlayCandidateList candidates;
  candidates.push_back(candidate);

  OverlayProcessorSurfaceControl processor;
  processor.SetViewportSize(gfx::Size(100, 200));
  processor.SetDisplayTransformHint(gfx::OVERLAY_TRANSFORM_ROTATE_CLOCKWISE_90);

  candidates.back().transform =
      gfx::OVERLAY_TRANSFORM_FLIP_VERTICAL_CLOCKWISE_90;
  processor.CheckOverlaySupport(std::nullopt, &candidates);
  EXPECT_TRUE(candidates.back().overlay_handled);

  EXPECT_EQ(std::get<gfx::OverlayTransform>(candidates.back().transform),
            gfx::OVERLAY_TRANSFORM_FLIP_VERTICAL);
  EXPECT_RECTF_EQ(candidates.back().display_rect, gfx::RectF(10, 40, 100, 50));
}

TEST(OverlayProcessorSurfaceControlTest, DisplayTransformOverlay) {
  OverlayCandidate candidate;
  candidate.display_rect = gfx::RectF(10, 10, 50, 100);
  candidate.overlay_handled = false;

  OverlayCandidateList candidates;
  candidates.push_back(candidate);

  OverlayProcessorSurfaceControl processor;
  processor.SetViewportSize(gfx::Size(100, 200));
  processor.SetDisplayTransformHint(gfx::OVERLAY_TRANSFORM_ROTATE_CLOCKWISE_90);

  // First use a different transform than the display transform, the overlay is
  // rejected.
  candidates.back().transform = gfx::OVERLAY_TRANSFORM_NONE;
  processor.CheckOverlaySupport(std::nullopt, &candidates);
  EXPECT_FALSE(candidates.back().overlay_handled);

  candidates.back().transform = gfx::OVERLAY_TRANSFORM_ROTATE_CLOCKWISE_90;
  processor.CheckOverlaySupport(std::nullopt, &candidates);
  EXPECT_TRUE(candidates.back().overlay_handled);
  EXPECT_EQ(std::get<gfx::OverlayTransform>(candidates.back().transform),
            gfx::OVERLAY_TRANSFORM_NONE);
  EXPECT_RECTF_EQ(candidates.back().display_rect, gfx::RectF(10, 40, 100, 50));
}

TEST(OverlayProcessorSurfaceControlTest, DisplayTransformOutputSurfaceOverlay) {
  OverlayCandidate candidate;
  candidate.display_rect = gfx::RectF(100, 200);
  candidate.transform = gfx::OVERLAY_TRANSFORM_NONE;

  OverlayProcessorSurfaceControl processor;
  processor.SetViewportSize(gfx::Size(100, 200));
  processor.SetDisplayTransformHint(gfx::OVERLAY_TRANSFORM_ROTATE_CLOCKWISE_90);
  processor.AdjustPrimaryPlaneForDisplayTransformForTesting(candidate);
  EXPECT_RECTF_EQ(candidate.display_rect, gfx::RectF(200, 100));
  EXPECT_EQ(std::get<gfx::OverlayTransform>(candidate.transform),
            gfx::OVERLAY_TRANSFORM_ROTATE_CLOCKWISE_90);
}

TEST(OverlayCandidateValidatorTest, OverlayDamageRectForOutputSurface) {
  OverlayCandidate candidate;
  candidate.display_rect = gfx::RectF(10, 10, 50, 100);
  candidate.transform = gfx::OVERLAY_TRANSFORM_ROTATE_CLOCKWISE_90;
  candidate.overlay_handled = false;

  OverlayProcessorSurfaceControl processor;
  processor.SetViewportSize(gfx::Size(100, 200));
  processor.SetDisplayTransformHint(gfx::OVERLAY_TRANSFORM_ROTATE_CLOCKWISE_90);

  OverlayCandidateList candidates;
  candidates.push_back(candidate);
  processor.CheckOverlaySupport(std::nullopt, &candidates);
  EXPECT_TRUE(candidates.back().overlay_handled);
  EXPECT_RECTF_EQ(candidates.back().display_rect, gfx::RectF(10, 40, 100, 50));
  EXPECT_EQ(processor.GetOverlayDamageRectForOutputSurface(candidates.back()),
            gfx::Rect(10, 10, 50, 100));
}

TEST(OverlayProcessorSurfaceControlTest,
     SoftwareProtectedHdrOverlayRequiresSecureSupport) {
  if (base::android::device_info::is_tv()) {
    GTEST_SKIP() << "TV always permits HDR overlays";
  }

  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitWithFeatures(
      {features::kAndroidSurfaceControlSetSecure},
      {features::kAndroidSurfaceControlHdrOverlays});

  OverlayProcessorSurfaceControl processor;
  auto check_hdr = [&](gfx::ProtectedVideoType protected_type,
                       const gfx::ColorSpace& color_space) {
    OverlayCandidate candidate;
    candidate.display_rect = gfx::RectF(10.0f, 10.0f);
    candidate.uv_rect = gfx::RectF(1.0f, 1.0f);
    candidate.color_space = color_space;
    candidate.protected_video_type = protected_type;
    OverlayCandidateList candidates{candidate};
    processor.CheckOverlaySupport(std::nullopt, &candidates);
    return candidates.back().overlay_handled;
  };

  const gfx::ColorSpace hdr10 = gfx::ColorSpace::CreateHDR10();
  processor.set_is_set_secure_supported_for_testing(false);
  EXPECT_FALSE(check_hdr(gfx::ProtectedVideoType::kSoftwareProtected, hdr10));

  processor.set_is_set_secure_supported_for_testing(true);
  EXPECT_FALSE(check_hdr(gfx::ProtectedVideoType::kClear, hdr10));
  EXPECT_TRUE(check_hdr(gfx::ProtectedVideoType::kSoftwareProtected, hdr10));
  if (!OverlayProcessorSurfaceControl::GetOverrideColorSpace().has_value()) {
    const gfx::ColorSpace unsupported_hdr(gfx::ColorSpace::PrimaryID::XYZ_D50,
                                          gfx::ColorSpace::TransferID::PQ);
    EXPECT_FALSE(check_hdr(gfx::ProtectedVideoType::kSoftwareProtected,
                           unsupported_hdr));
  }

  base::test::ScopedFeatureList disable_set_secure;
  disable_set_secure.InitAndDisableFeature(
      features::kAndroidSurfaceControlSetSecure);
  EXPECT_FALSE(check_hdr(gfx::ProtectedVideoType::kSoftwareProtected, hdr10));
}

}  // namespace viz
