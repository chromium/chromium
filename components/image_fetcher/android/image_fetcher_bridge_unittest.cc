// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/image_fetcher/android/image_fetcher_bridge.h"

#include <cstdint>
#include <optional>

#include "components/image_fetcher/core/image_fetcher.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace image_fetcher {
namespace {

TEST(ImageFetcherBridgeTest,
     BuildFetchImageParamsAppliesRestrictionsIndependently) {
  ImageFetcherParams local_only = ImageFetcherBridge::BuildFetchImageParams(
      "TestClient", /*traffic_annotation_hash=*/-1, /*frame_width=*/100,
      /*frame_height=*/100, /*expiration_interval_mins=*/0,
      /*block_local_requests=*/true, /*bound_download_size=*/false);
  EXPECT_TRUE(local_only.block_local_requests());
  EXPECT_EQ(local_only.max_download_size(), std::nullopt);

  ImageFetcherParams bounded_only = ImageFetcherBridge::BuildFetchImageParams(
      "TestClient", /*traffic_annotation_hash=*/-1, /*frame_width=*/100,
      /*frame_height=*/100, /*expiration_interval_mins=*/0,
      /*block_local_requests=*/false, /*bound_download_size=*/true);
  EXPECT_FALSE(bounded_only.block_local_requests());
  EXPECT_EQ(bounded_only.max_download_size(),
            static_cast<int64_t>(
                network::SimpleURLLoader::kMaxBoundedStringDownloadSize));
}

TEST(ImageFetcherBridgeTest,
     BuildFetchImageDataParamsAppliesRestrictionsIndependently) {
  const GURL kUrl("https://example.com/image.gif");
  ImageFetcherParams local_only = ImageFetcherBridge::BuildFetchImageDataParams(
      kUrl, "TestClient", /*traffic_annotation_hash=*/-1,
      /*expiration_interval_mins=*/0, /*is_trusted_source=*/false,
      /*block_local_requests=*/true, /*bound_download_size=*/false);
  EXPECT_TRUE(local_only.block_local_requests());
  EXPECT_EQ(local_only.max_download_size(), std::nullopt);
  EXPECT_FALSE(local_only.skip_transcoding());

  ImageFetcherParams bounded_only =
      ImageFetcherBridge::BuildFetchImageDataParams(
          kUrl, "TestClient", /*traffic_annotation_hash=*/-1,
          /*expiration_interval_mins=*/0, /*is_trusted_source=*/true,
          /*block_local_requests=*/false, /*bound_download_size=*/true);
  EXPECT_FALSE(bounded_only.block_local_requests());
  EXPECT_EQ(bounded_only.max_download_size(),
            static_cast<int64_t>(
                network::SimpleURLLoader::kMaxBoundedStringDownloadSize));
  EXPECT_TRUE(bounded_only.skip_transcoding());
}

}  // namespace
}  // namespace image_fetcher
