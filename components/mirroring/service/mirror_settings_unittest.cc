// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/mirroring/service/mirror_settings.h"

#include <optional>

#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "components/mirroring/service/mirroring_features.h"
#include "media/base/video_types.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace mirroring {

TEST(MirrorSettingsTest, RequestsI420WithoutNativeNV12) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kCastMirroringNativeNV12);

  MirrorSettings settings(std::nullopt);
  EXPECT_EQ(settings.GetVideoCaptureParams().requested_format.pixel_format,
            media::PIXEL_FORMAT_I420);
}

TEST(MirrorSettingsTest, RequestedFormatWithNativeNV12) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kCastMirroringNativeNV12);

  MirrorSettings settings(std::nullopt);
  const media::VideoCaptureParams params = settings.GetVideoCaptureParams();
#if BUILDFLAG(IS_MAC)
  EXPECT_EQ(params.requested_format.pixel_format, media::PIXEL_FORMAT_UNKNOWN);
#else
  // Tab capture delivers NV12 via GPU memory buffer handles, which
  // VideoCaptureClient only accepts on macOS today.
  EXPECT_EQ(params.requested_format.pixel_format, media::PIXEL_FORMAT_I420);
#endif
  EXPECT_TRUE(params.IsValid());
}

}  // namespace mirroring
