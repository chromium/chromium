// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/yield_screenshot_payload.h"

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/test/metrics/histogram_tester.h"
#include "base/types/expected.h"
#include "chrome/browser/actor/transport/tab_context_item_uploader.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/actor/transport/proto/yield_screenshot_payload.pb.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"
#include "components/page_content_annotations/content/page_context_fetcher_metrics.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/size.h"

namespace actor {
namespace {

constexpr size_t kMaxPayloadBytes = 1024;

page_content_annotations::FetchPageContextResultCallbackArg
MakeScreenshotFetchResult(std::vector<uint8_t> bytes,
                          std::string mime_type = "image/webp",
                          gfx::Size dimensions = gfx::Size(1280, 720)) {
  auto result =
      std::make_unique<page_content_annotations::FetchPageContextResult>();
  page_content_annotations::ScreenshotResult screenshot(dimensions);
  screenshot.screenshot_data = std::move(bytes);
  screenshot.mime_type = std::move(mime_type);
  result->screenshot_result = std::move(screenshot);
  return base::ok(std::move(result));
}

TEST(YieldScreenshotPayloadTest, SerializesAllowedImageFormats) {
  constexpr struct {
    const char* mime_type;
    proto::YieldScreenshot::ImageFormat expected_format;
    proto::YieldScreenshotPayload::ImageFormat expected_payload_format;
  } kCases[] = {
      {"image/webp", proto::YieldScreenshot::IMAGE_FORMAT_WEBP,
       proto::YieldScreenshotPayload::IMAGE_FORMAT_WEBP},
      {"image/jpeg", proto::YieldScreenshot::IMAGE_FORMAT_JPEG,
       proto::YieldScreenshotPayload::IMAGE_FORMAT_JPEG},
      {"image/png", proto::YieldScreenshot::IMAGE_FORMAT_PNG,
       proto::YieldScreenshotPayload::IMAGE_FORMAT_PNG},
  };

  for (const auto& test_case : kCases) {
    base::expected<SerializedYieldScreenshotPayload,
                   proto::YieldScreenshot::Status>
        serialized = SerializeYieldScreenshotPayload(
            MakeScreenshotFetchResult({'R', 'I', 'F', 'F'}, test_case.mime_type,
                                      gfx::Size(1280, 720)),
            kMaxPayloadBytes);
    ASSERT_TRUE(serialized.has_value());
    EXPECT_EQ(serialized->format, test_case.expected_format);
    EXPECT_EQ(serialized->dimensions, gfx::Size(1280, 720));

    proto::YieldScreenshotPayload payload;
    ASSERT_TRUE(payload.ParseFromString(serialized->bytes));
    EXPECT_EQ(payload.image_data(), "RIFF");
    EXPECT_EQ(payload.format(), test_case.expected_payload_format);
    EXPECT_EQ(payload.width_px(), 1280);
    EXPECT_EQ(payload.height_px(), 720);
    EXPECT_FALSE(payload.has_expire_time());
  }
}

TEST(YieldScreenshotPayloadTest, MapsFetchScreenshotAndPayloadErrors) {
  using page_content_annotations::FetchPageContextError;
  using page_content_annotations::FetchPageContextErrorDetails;
  using page_content_annotations::FetchPageContextResult;
  using page_content_annotations::ScreenshotCaptureStatus;
  using page_content_annotations::ScreenshotError;

  auto make_screenshot_error = [](ScreenshotCaptureStatus status) {
    auto result = std::make_unique<FetchPageContextResult>();
    result->screenshot_result =
        base::unexpected(ScreenshotError{status, "error"});
    return base::ok(std::move(result));
  };

  EXPECT_EQ(
      SerializeYieldScreenshotPayload(
          base::unexpected(FetchPageContextErrorDetails{
              FetchPageContextError::kPageContextNotEligible, "ineligible"}),
          kMaxPayloadBytes)
          .error(),
      proto::YieldScreenshot::STATUS_NOT_ELIGIBLE);
  EXPECT_EQ(SerializeYieldScreenshotPayload(
                base::unexpected(FetchPageContextErrorDetails{
                    FetchPageContextError::kWebContentsWentAway, "closed"}),
                kMaxPayloadBytes)
                .error(),
            proto::YieldScreenshot::STATUS_NOT_ELIGIBLE);
  EXPECT_EQ(SerializeYieldScreenshotPayload(
                base::unexpected(FetchPageContextErrorDetails{
                    FetchPageContextError::kWebContentsChanged, "navigated"}),
                kMaxPayloadBytes)
                .error(),
            proto::YieldScreenshot::STATUS_CAPTURE_FAILED);
  EXPECT_EQ(
      SerializeYieldScreenshotPayload(
          base::ok(std::unique_ptr<FetchPageContextResult>()), kMaxPayloadBytes)
          .error(),
      proto::YieldScreenshot::STATUS_CAPTURE_FAILED);
  EXPECT_EQ(SerializeYieldScreenshotPayload(
                make_screenshot_error(
                    ScreenshotCaptureStatus::kBlockedByEnterprisePolicy),
                kMaxPayloadBytes)
                .error(),
            proto::YieldScreenshot::STATUS_NOT_ELIGIBLE);
  EXPECT_EQ(
      SerializeYieldScreenshotPayload(
          make_screenshot_error(ScreenshotCaptureStatus::kNoViewOrSurface),
          kMaxPayloadBytes)
          .error(),
      proto::YieldScreenshot::STATUS_NOT_ELIGIBLE);
  EXPECT_EQ(SerializeYieldScreenshotPayload(
                make_screenshot_error(ScreenshotCaptureStatus::kTimeout),
                kMaxPayloadBytes)
                .error(),
            proto::YieldScreenshot::STATUS_TIMED_OUT);
  EXPECT_EQ(
      SerializeYieldScreenshotPayload(
          make_screenshot_error(ScreenshotCaptureStatus::kCopyFromSurfaceError),
          kMaxPayloadBytes)
          .error(),
      proto::YieldScreenshot::STATUS_CAPTURE_FAILED);
  EXPECT_EQ(SerializeYieldScreenshotPayload(
                make_screenshot_error(ScreenshotCaptureStatus::kSuccess),
                kMaxPayloadBytes)
                .error(),
            proto::YieldScreenshot::STATUS_CAPTURE_FAILED);
  EXPECT_EQ(SerializeYieldScreenshotPayload(
                MakeScreenshotFetchResult(/*bytes=*/{}), kMaxPayloadBytes)
                .error(),
            proto::YieldScreenshot::STATUS_CAPTURE_FAILED);
  EXPECT_EQ(
      SerializeYieldScreenshotPayload(
          MakeScreenshotFetchResult({'<', 's', 'v', 'g'}, "image/svg+xml"),
          kMaxPayloadBytes)
          .error(),
      proto::YieldScreenshot::STATUS_CAPTURE_FAILED);
  EXPECT_EQ(SerializeYieldScreenshotPayload(
                MakeScreenshotFetchResult({'R', 'I', 'F', 'F'}, "image/webp",
                                          gfx::Size(0, 0)),
                kMaxPayloadBytes)
                .error(),
            proto::YieldScreenshot::STATUS_CAPTURE_FAILED);
  EXPECT_EQ(SerializeYieldScreenshotPayload(
                MakeScreenshotFetchResult({'R', 'I', 'F', 'F'}, "image/webp",
                                          gfx::Size(0, 720)),
                kMaxPayloadBytes)
                .error(),
            proto::YieldScreenshot::STATUS_CAPTURE_FAILED);
  EXPECT_EQ(SerializeYieldScreenshotPayload(
                MakeScreenshotFetchResult({'R', 'I', 'F', 'F'}, "image/webp",
                                          gfx::Size(1280, 0)),
                kMaxPayloadBytes)
                .error(),
            proto::YieldScreenshot::STATUS_CAPTURE_FAILED);
}

TEST(YieldScreenshotPayloadTest, MapsTabContextUploadErrors) {
  EXPECT_EQ(ToYieldScreenshotStatus(TabContextUploadError::kUnavailable),
            proto::YieldScreenshot::STATUS_DISABLED);
  EXPECT_EQ(ToYieldScreenshotStatus(TabContextUploadError::kTimedOut),
            proto::YieldScreenshot::STATUS_TIMED_OUT);
  EXPECT_EQ(ToYieldScreenshotStatus(TabContextUploadError::kEmptyPayload),
            proto::YieldScreenshot::STATUS_CAPTURE_FAILED);
  EXPECT_EQ(ToYieldScreenshotStatus(TabContextUploadError::kPayloadTooLarge),
            proto::YieldScreenshot::STATUS_CAPTURE_FAILED);
  EXPECT_EQ(
      ToYieldScreenshotStatus(TabContextUploadError::kContainerCreationFailed),
      proto::YieldScreenshot::STATUS_UPLOAD_FAILED);
  EXPECT_EQ(ToYieldScreenshotStatus(TabContextUploadError::kAccountChanged),
            proto::YieldScreenshot::STATUS_UPLOAD_FAILED);
  EXPECT_EQ(ToYieldScreenshotStatus(TabContextUploadError::kUploadFailed),
            proto::YieldScreenshot::STATUS_UPLOAD_FAILED);
}

TEST(YieldScreenshotPayloadTest, RejectsPayloadOverLimit) {
  base::HistogramTester histograms;

  // Raw image bytes already over the limit are rejected before serialization.
  std::vector<uint8_t> oversized_raw(kMaxPayloadBytes + 1, 0x42);
  EXPECT_EQ(SerializeYieldScreenshotPayload(
                MakeScreenshotFetchResult(oversized_raw), kMaxPayloadBytes)
                .error(),
            proto::YieldScreenshot::STATUS_CAPTURE_FAILED);

  // Raw image bytes equal to the limit exceed it once proto framing is added.
  std::vector<uint8_t> oversized_serialized(kMaxPayloadBytes, 0x42);
  EXPECT_EQ(
      SerializeYieldScreenshotPayload(
          MakeScreenshotFetchResult(oversized_serialized), kMaxPayloadBytes)
          .error(),
      proto::YieldScreenshot::STATUS_CAPTURE_FAILED);
  histograms.ExpectTotalCount("Actor.YieldScreenshot.PayloadSizeBytes", 2);
}

}  // namespace
}  // namespace actor
