// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/download/content/public/context_menu_download.h"

#include <memory>
#include <string>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "components/download/public/common/download_url_parameters.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/context_menu_params.h"
#include "content/public/test/mock_download_manager.h"
#include "content/public/test/test_renderer_host.h"
#include "net/url_request/referrer_policy.h"
#include "services/network/public/mojom/referrer_policy.mojom-shared.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace download {
namespace {

using ::testing::_;
using ::testing::NiceMock;

class ContextMenuDownloadTest : public content::RenderViewHostTestHarness {
 public:
  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();
    auto mock_manager =
        std::make_unique<NiceMock<content::MockDownloadManager>>();
    mock_download_manager_ = mock_manager.get();
    browser_context()->SetDownloadManagerForTesting(std::move(mock_manager));
  }

  void TearDown() override {
    mock_download_manager_ = nullptr;
    content::RenderViewHostTestHarness::TearDown();
  }

 protected:
  struct CapturedDownloadReferrer {
    GURL referrer{"https://unexpected.example/"};
    net::ReferrerPolicy policy = net::ReferrerPolicy::NO_REFERRER;
  };

  void StartDownloadAndCaptureReferrer(const GURL& download_url,
                                       const content::ContextMenuParams& params,
                                       bool is_media,
                                       CapturedDownloadReferrer& out) {
    bool download_started = false;
    EXPECT_CALL(*mock_download_manager_, DownloadUrlMock(_))
        .WillOnce([&](DownloadUrlParameters* dl_params) {
          ASSERT_NE(dl_params, nullptr);
          download_started = true;
          out.referrer = dl_params->referrer();
          out.policy = dl_params->referrer_policy();
        });

    CreateContextMenuDownload(download_url, web_contents(), params,
                              /*origin=*/std::string(), is_media);

    ASSERT_TRUE(download_started);
  }

 private:
  raw_ptr<NiceMock<content::MockDownloadManager>> mock_download_manager_ =
      nullptr;
};

TEST_F(ContextMenuDownloadTest, EmptyFrameUrlSubframeDoesNotFallbackToPageUrl) {
  content::ContextMenuParams params;
  params.page_url = GURL("https://top.example/path?param=value");
  params.frame_url = GURL();
  params.is_subframe = true;
  params.referrer_policy = network::mojom::ReferrerPolicy::kAlways;

  CapturedDownloadReferrer captured;
  ASSERT_NO_FATAL_FAILURE(
      StartDownloadAndCaptureReferrer(GURL("https://dest.example/file.bin"),
                                      params, /*is_media=*/false, captured));
  EXPECT_TRUE(captured.referrer.is_empty());
  EXPECT_EQ(captured.policy, net::ReferrerPolicy::NEVER_CLEAR);
}

TEST_F(ContextMenuDownloadTest,
       EmptyFrameUrlMainFrameDoesNotFallbackToPageUrl) {
  content::ContextMenuParams params;
  params.page_url = GURL("https://top.example/path?param=value");
  params.frame_url = GURL();
  params.is_subframe = false;
  params.referrer_policy = network::mojom::ReferrerPolicy::kAlways;

  CapturedDownloadReferrer captured;
  ASSERT_NO_FATAL_FAILURE(
      StartDownloadAndCaptureReferrer(GURL("https://dest.example/file.bin"),
                                      params, /*is_media=*/false, captured));
  EXPECT_TRUE(captured.referrer.is_empty());
  EXPECT_EQ(captured.policy, net::ReferrerPolicy::NEVER_CLEAR);
}

TEST_F(ContextMenuDownloadTest,
       CommittedMainFrameUsesSanitizedFrameUrlAsReferrer) {
  content::ContextMenuParams params;
  params.page_url = GURL("https://user:pass@top.example/article?q=1#section");
  params.frame_url = params.page_url;
  params.is_subframe = false;
  params.referrer_policy = network::mojom::ReferrerPolicy::kAlways;

  CapturedDownloadReferrer captured;
  ASSERT_NO_FATAL_FAILURE(
      StartDownloadAndCaptureReferrer(GURL("https://dest.example/image.png"),
                                      params, /*is_media=*/true, captured));
  EXPECT_EQ(captured.referrer, GURL("https://top.example/article?q=1"));
  EXPECT_EQ(captured.policy, net::ReferrerPolicy::NEVER_CLEAR);
}

TEST_F(ContextMenuDownloadTest, CommittedSubframeUsesFrameUrlNotPageUrl) {
  content::ContextMenuParams params;
  params.page_url = GURL("https://top.example/path?param=value");
  params.frame_url = GURL("https://user:pass@sub.example/frame?q=sub#frag");
  params.is_subframe = true;
  params.referrer_policy =
      network::mojom::ReferrerPolicy::kStrictOriginWhenCrossOrigin;

  CapturedDownloadReferrer captured;
  ASSERT_NO_FATAL_FAILURE(
      StartDownloadAndCaptureReferrer(GURL("https://dest.example/file.bin"),
                                      params, /*is_media=*/false, captured));
  EXPECT_EQ(captured.referrer, GURL("https://sub.example/"));
  EXPECT_EQ(captured.policy,
            net::ReferrerPolicy::REDUCE_GRANULARITY_ON_TRANSITION_CROSS_ORIGIN);
}

TEST_F(ContextMenuDownloadTest,
       NonReferrerSchemeFrameUrlProducesEmptyReferrer) {
  content::ContextMenuParams params;
  params.page_url = GURL("https://top.example/path?param=value");
  params.frame_url = GURL("about:blank");
  params.is_subframe = true;
  params.referrer_policy = network::mojom::ReferrerPolicy::kAlways;

  CapturedDownloadReferrer captured;
  ASSERT_NO_FATAL_FAILURE(
      StartDownloadAndCaptureReferrer(GURL("https://dest.example/file.bin"),
                                      params, /*is_media=*/false, captured));
  EXPECT_TRUE(captured.referrer.is_empty());
  EXPECT_EQ(captured.policy, net::ReferrerPolicy::NEVER_CLEAR);
}

}  // namespace
}  // namespace download
