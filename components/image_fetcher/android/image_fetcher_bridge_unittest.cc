// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/image_fetcher/android/image_fetcher_bridge.h"

#include <cstdint>
#include <optional>

#include "base/feature_list.h"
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

TEST(ImageFetcherBridgeTest, BuildParamsPropagatesSkipDiskCacheRead) {
  ImageFetcherParams default_image_params =
      ImageFetcherBridge::BuildFetchImageParams(
          "TestClient", /*traffic_annotation_hash=*/-1, /*frame_width=*/100,
          /*frame_height=*/100, /*expiration_interval_mins=*/0,
          /*block_local_requests=*/false, /*bound_download_size=*/false);
  EXPECT_FALSE(default_image_params.skip_disk_cache_read());

  ImageFetcherParams skip_image_params =
      ImageFetcherBridge::BuildFetchImageParams(
          "TestClient", /*traffic_annotation_hash=*/-1, /*frame_width=*/100,
          /*frame_height=*/100, /*expiration_interval_mins=*/0,
          /*block_local_requests=*/false, /*bound_download_size=*/false,
          /*skip_disk_cache_read=*/true);
  EXPECT_TRUE(skip_image_params.skip_disk_cache_read());

  const GURL kUrl("https://example.com/image.gif");
  ImageFetcherParams default_data_params =
      ImageFetcherBridge::BuildFetchImageDataParams(
          kUrl, "TestClient", /*traffic_annotation_hash=*/-1,
          /*expiration_interval_mins=*/0, /*is_trusted_source=*/false,
          /*block_local_requests=*/false, /*bound_download_size=*/false);
  EXPECT_FALSE(default_data_params.skip_disk_cache_read());

  ImageFetcherParams skip_data_params =
      ImageFetcherBridge::BuildFetchImageDataParams(
          kUrl, "TestClient", /*traffic_annotation_hash=*/-1,
          /*expiration_interval_mins=*/0, /*is_trusted_source=*/false,
          /*block_local_requests=*/false, /*bound_download_size=*/false,
          /*skip_disk_cache_read=*/true);
  EXPECT_TRUE(skip_data_params.skip_disk_cache_read());
}

TEST(ImageFetcherBridgeTest, ShouldSkipDiskCacheReadMatchesConfig) {
  EXPECT_FALSE(ImageFetcherBridge::ShouldSkipDiskCacheRead(
      ImageFetcherConfig::kNetworkOnly));
  EXPECT_TRUE(ImageFetcherBridge::ShouldSkipDiskCacheRead(
      ImageFetcherConfig::kDiskCacheOnly));
  EXPECT_FALSE(ImageFetcherBridge::ShouldSkipDiskCacheRead(
      ImageFetcherConfig::kInMemoryOnly));
  EXPECT_TRUE(ImageFetcherBridge::ShouldSkipDiskCacheRead(
      ImageFetcherConfig::kInMemoryWithDiskCache));
  EXPECT_FALSE(ImageFetcherBridge::ShouldSkipDiskCacheRead(
      ImageFetcherConfig::kReducedMode));
}

TEST(ImageFetcherBridgeTest, CanonicalizeUrlForCache) {
  EXPECT_EQ(ImageFetcherBridge::CanonicalizeUrlForCache("https://EXAMPLE.COM"),
            "https://example.com/");
  EXPECT_EQ(ImageFetcherBridge::CanonicalizeUrlForCache(
                "https://example.com/path/img.png"),
            "https://example.com/path/img.png");
  EXPECT_EQ(ImageFetcherBridge::CanonicalizeUrlForCache(""), std::nullopt);
  EXPECT_EQ(ImageFetcherBridge::CanonicalizeUrlForCache("not a url"),
            std::nullopt);
}

TEST(ImageFetcherBridgeTest, UpdateImageMetadataFlagDisabledByDefault) {
  EXPECT_FALSE(base::FeatureList::IsEnabled(kUpdateImageMetadataOnJavaDiskHit));
}

}  // namespace
}  // namespace image_fetcher
