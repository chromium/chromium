// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/page_capture_utils.h"

#include <stdint.h>

#include <memory>
#include <utility>
#include <vector>

#include "base/types/expected.h"
#include "chrome/browser/actor/tool_result_data.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"
#include "components/page_content_annotations/content/page_context_fetcher_options.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom.h"
#include "ui/gfx/geometry/size.h"

namespace actor {
namespace {

using page_content_annotations::FetchPageContextError;
using page_content_annotations::FetchPageContextErrorDetails;
using page_content_annotations::FetchPageContextOptions;
using page_content_annotations::FetchPageContextResult;
using page_content_annotations::PageContentResultWithEndTime;
using page_content_annotations::ScreenshotError;
using page_content_annotations::ScreenshotOptions;
using page_content_annotations::ScreenshotResult;
using testing::HasSubstr;
using testing::Optional;

TEST(PageCaptureUtilsTest,
     ConfigureViewportCaptureOptionsUsesNaturalUnscaledJpeg) {
  FetchPageContextOptions options;
  ConfigureViewportCaptureOptions(options);
  ASSERT_TRUE(options.screenshot_options.has_value());
  EXPECT_FALSE(options.screenshot_options->capture_full_page());
  EXPECT_FALSE(options.screenshot_options->use_paint_preview());
  ASSERT_TRUE(
      options.screenshot_options->screenshot_collection_options().has_value());
  const auto& collection =
      *options.screenshot_options->screenshot_collection_options();
  EXPECT_EQ(collection.max_width, 0);
  EXPECT_EQ(collection.max_height, 0);
  EXPECT_EQ(collection.screenshot_image_format,
            ScreenshotOptions::ScreenshotImageFormat::kJpeg);
  EXPECT_EQ(collection.screenshot_compression_quality,
            ScreenshotOptions::ScreenshotCompressionQuality::kNone);
  ASSERT_TRUE(options.annotated_page_content_options);
  EXPECT_EQ(options.annotated_page_content_options->mode,
            blink::mojom::AIPageContentMode::kActionableElements);
  EXPECT_TRUE(options.annotated_page_content_options->on_critical_path);
}

TEST(PageCaptureUtilsTest, ExtractCapturedViewportSucceedsWithScreenshotInfo) {
  auto fetched = std::make_unique<FetchPageContextResult>();
  ScreenshotResult screenshot(gfx::Size(10, 10));
  screenshot.screenshot_data = {1, 2, 3};
  fetched->screenshot_result = std::move(screenshot);
  optimization_guide::AIPageContentResult apc_result;
  apc_result.proto.mutable_main_frame_data()
      ->mutable_security_origin()
      ->set_value("https://example.test");
  fetched->annotated_page_content_result =
      PageContentResultWithEndTime(std::move(apc_result));
  fetched->screenshot_info.emplace();
  fetched->screenshot_info->add_iframe_info()
      ->mutable_security_origin()
      ->set_value("https://other.test");

  base::expected<CapturedViewport, ToolError> result =
      ExtractCapturedViewport(std::move(fetched));
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->screenshot, (std::vector<uint8_t>{1, 2, 3}));
  EXPECT_EQ(result->page_content.main_frame_data().security_origin().value(),
            "https://example.test");
  ASSERT_TRUE(result->screenshot_info.has_value());
  ASSERT_EQ(result->screenshot_info->iframe_info_size(), 1);
  EXPECT_EQ(result->screenshot_info->iframe_info(0).security_origin().value(),
            "https://other.test");
}

TEST(PageCaptureUtilsTest,
     ExtractCapturedViewportSucceedsWithoutScreenshotInfo) {
  auto fetched = std::make_unique<FetchPageContextResult>();
  ScreenshotResult screenshot(gfx::Size(10, 10));
  screenshot.screenshot_data = {4, 5, 6};
  fetched->screenshot_result = std::move(screenshot);
  optimization_guide::AIPageContentResult apc_result;
  apc_result.proto.mutable_main_frame_data()
      ->mutable_security_origin()
      ->set_value("https://example.test");
  fetched->annotated_page_content_result =
      PageContentResultWithEndTime(std::move(apc_result));

  base::expected<CapturedViewport, ToolError> result =
      ExtractCapturedViewport(std::move(fetched));
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->screenshot, (std::vector<uint8_t>{4, 5, 6}));
  EXPECT_EQ(result->page_content.main_frame_data().security_origin().value(),
            "https://example.test");
  EXPECT_FALSE(result->screenshot_info.has_value());
}

TEST(PageCaptureUtilsTest, ExtractCapturedViewportFailsClosedWhenApcMissing) {
  auto fetched = std::make_unique<FetchPageContextResult>();
  ScreenshotResult screenshot(gfx::Size(10, 10));
  screenshot.screenshot_data = {1, 2, 3};
  fetched->screenshot_result = std::move(screenshot);
  fetched->annotated_page_content_result =
      base::unexpected(optimization_guide::AIPageContentError{
          .message = "main frame disconnected"});

  base::expected<CapturedViewport, ToolError> result =
      ExtractCapturedViewport(std::move(fetched));
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().code,
            mojom::ActionResultCode::kScreenshotCaptureFailed);
  EXPECT_THAT(result.error().message,
              Optional(HasSubstr("main frame disconnected")));
}

TEST(PageCaptureUtilsTest, ExtractCapturedViewportFailsWhenScreenshotEmpty) {
  auto fetched = std::make_unique<FetchPageContextResult>();
  fetched->screenshot_result = ScreenshotResult(gfx::Size(10, 10));
  fetched->annotated_page_content_result =
      PageContentResultWithEndTime(optimization_guide::AIPageContentResult());

  base::expected<CapturedViewport, ToolError> result =
      ExtractCapturedViewport(std::move(fetched));
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().code,
            mojom::ActionResultCode::kScreenshotCaptureFailed);
}

TEST(PageCaptureUtilsTest, ExtractCapturedViewportPropagatesFetchError) {
  static constexpr struct {
    FetchPageContextError fetch_error;
    mojom::ActionResultCode expected_code;
    const char* message;
  } kCases[] = {
      {FetchPageContextError::kWebContentsWentAway,
       mojom::ActionResultCode::kTabWentAway, "tab closed"},
      {FetchPageContextError::kWebContentsChanged,
       mojom::ActionResultCode::kScreenshotCapturePageChanged, "navigated"},
      {FetchPageContextError::kPageContextNotEligible,
       mojom::ActionResultCode::kScreenshotCapturePageNotEligible,
       "ineligible"},
      {FetchPageContextError::kUnknown,
       mojom::ActionResultCode::kScreenshotCaptureFailed, "unknown"},
  };
  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.message);
    base::expected<CapturedViewport, ToolError> result =
        ExtractCapturedViewport(base::unexpected(
            FetchPageContextErrorDetails{.error_code = test_case.fetch_error,
                                         .message = test_case.message}));
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, test_case.expected_code);
    EXPECT_EQ(result.error().message, test_case.message);
  }
}

TEST(PageCaptureUtilsTest, ExtractCapturedViewportPropagatesScreenshotError) {
  auto fetched = std::make_unique<FetchPageContextResult>();
  fetched->screenshot_result =
      base::unexpected(ScreenshotError{.message = "capture timed out"});
  fetched->annotated_page_content_result =
      PageContentResultWithEndTime(optimization_guide::AIPageContentResult());
  base::expected<CapturedViewport, ToolError> result =
      ExtractCapturedViewport(std::move(fetched));
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().code,
            mojom::ActionResultCode::kScreenshotCaptureFailed);
  EXPECT_EQ(result.error().message, "capture timed out");
}

}  // namespace
}  // namespace actor
