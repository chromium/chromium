// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/yield_screenshot_payload.h"

#include <stddef.h>

#include <string>
#include <string_view>
#include <utility>

#include "base/metrics/histogram_functions.h"
#include "base/numerics/safe_conversions.h"
#include "base/types/expected.h"
#include "chrome/browser/actor/transport/tab_context_item_uploader.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/actor/transport/proto/yield_screenshot_payload.pb.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"
#include "components/page_content_annotations/content/page_context_fetcher_metrics.h"

namespace actor {
namespace {

void RecordYieldScreenshotPayloadSize(size_t size_bytes) {
  static constexpr char kYieldScreenshotPayloadSizeHistogram[] =
      "Actor.YieldScreenshot.PayloadSizeBytes";
  static constexpr int kYieldScreenshotPayloadSizeHistogramMinBytes = 1024;
  static constexpr int kYieldScreenshotPayloadSizeHistogramMaxBytes =
      2 * 1024 * 1024;
  base::UmaHistogramCustomCounts(kYieldScreenshotPayloadSizeHistogram,
                                 base::saturated_cast<int>(size_bytes),
                                 kYieldScreenshotPayloadSizeHistogramMinBytes,
                                 kYieldScreenshotPayloadSizeHistogramMaxBytes,
                                 50);
}

proto::YieldScreenshot::ImageFormat ToYieldScreenshotImageFormat(
    std::string_view mime_type) {
  if (mime_type == "image/webp") {
    return proto::YieldScreenshot::IMAGE_FORMAT_WEBP;
  }
  if (mime_type == "image/jpeg") {
    return proto::YieldScreenshot::IMAGE_FORMAT_JPEG;
  }
  if (mime_type == "image/png") {
    return proto::YieldScreenshot::IMAGE_FORMAT_PNG;
  }
  return proto::YieldScreenshot::IMAGE_FORMAT_UNSPECIFIED;
}

proto::YieldScreenshotPayload::ImageFormat ToPayloadImageFormat(
    proto::YieldScreenshot::ImageFormat format) {
  switch (format) {
    case proto::YieldScreenshot::IMAGE_FORMAT_WEBP:
      return proto::YieldScreenshotPayload::IMAGE_FORMAT_WEBP;
    case proto::YieldScreenshot::IMAGE_FORMAT_JPEG:
      return proto::YieldScreenshotPayload::IMAGE_FORMAT_JPEG;
    case proto::YieldScreenshot::IMAGE_FORMAT_PNG:
      return proto::YieldScreenshotPayload::IMAGE_FORMAT_PNG;
    case proto::YieldScreenshot::IMAGE_FORMAT_UNSPECIFIED:
    default:
      return proto::YieldScreenshotPayload::IMAGE_FORMAT_UNSPECIFIED;
  }
}

}  // namespace

SerializedYieldScreenshotPayload::SerializedYieldScreenshotPayload() = default;
SerializedYieldScreenshotPayload::SerializedYieldScreenshotPayload(
    SerializedYieldScreenshotPayload&&) noexcept = default;
SerializedYieldScreenshotPayload& SerializedYieldScreenshotPayload::operator=(
    SerializedYieldScreenshotPayload&&) noexcept = default;
SerializedYieldScreenshotPayload::~SerializedYieldScreenshotPayload() = default;

proto::YieldScreenshot::Status ToYieldScreenshotStatus(
    page_content_annotations::FetchPageContextError error) {
  switch (error) {
    case page_content_annotations::FetchPageContextError::
        kPageContextNotEligible:
    case page_content_annotations::FetchPageContextError::kWebContentsWentAway:
      return proto::YieldScreenshot::STATUS_NOT_ELIGIBLE;
    case page_content_annotations::FetchPageContextError::kWebContentsChanged:
    case page_content_annotations::FetchPageContextError::kUnknown:
      return proto::YieldScreenshot::STATUS_CAPTURE_FAILED;
  }
}

proto::YieldScreenshot::Status ToYieldScreenshotStatus(
    page_content_annotations::ScreenshotCaptureStatus status) {
  switch (status) {
    case page_content_annotations::ScreenshotCaptureStatus::kTimeout:
      return proto::YieldScreenshot::STATUS_TIMED_OUT;
    case page_content_annotations::ScreenshotCaptureStatus::
        kBlockedByEnterprisePolicy:
    case page_content_annotations::ScreenshotCaptureStatus::kNoViewOrSurface:
      return proto::YieldScreenshot::STATUS_NOT_ELIGIBLE;
    case page_content_annotations::ScreenshotCaptureStatus::kUnknown:
    case page_content_annotations::ScreenshotCaptureStatus::kSuccess:
    case page_content_annotations::ScreenshotCaptureStatus::
        kCopyFromSurfaceError:
    case page_content_annotations::ScreenshotCaptureStatus::kPaintPreviewError:
    case page_content_annotations::ScreenshotCaptureStatus::kRedactionError:
    case page_content_annotations::ScreenshotCaptureStatus::kEncodingError:
      return proto::YieldScreenshot::STATUS_CAPTURE_FAILED;
  }
}

proto::YieldScreenshot::Status ToYieldScreenshotStatus(
    TabContextUploadError error) {
  switch (error) {
    case TabContextUploadError::kUnavailable:
      return proto::YieldScreenshot::STATUS_DISABLED;
    case TabContextUploadError::kTimedOut:
      return proto::YieldScreenshot::STATUS_TIMED_OUT;
    case TabContextUploadError::kEmptyPayload:
    case TabContextUploadError::kPayloadTooLarge:
      return proto::YieldScreenshot::STATUS_CAPTURE_FAILED;
    case TabContextUploadError::kContainerCreationFailed:
    case TabContextUploadError::kAccountChanged:
    case TabContextUploadError::kUploadFailed:
      return proto::YieldScreenshot::STATUS_UPLOAD_FAILED;
  }
}

base::expected<SerializedYieldScreenshotPayload, proto::YieldScreenshot::Status>
SerializeYieldScreenshotPayload(
    const page_content_annotations::FetchPageContextResultCallbackArg& result,
    size_t max_payload_bytes) {
  if (!result.has_value()) {
    return base::unexpected(ToYieldScreenshotStatus(result.error().error_code));
  }
  if (!result.value() || !result.value()->screenshot_result.has_value()) {
    return base::unexpected(
        result.value() ? ToYieldScreenshotStatus(
                             result.value()->screenshot_result.error().status)
                       : proto::YieldScreenshot::STATUS_CAPTURE_FAILED);
  }

  const page_content_annotations::ScreenshotResult& screenshot_result =
      *result.value()->screenshot_result;
  const proto::YieldScreenshot::ImageFormat format =
      ToYieldScreenshotImageFormat(screenshot_result.mime_type);
  if (screenshot_result.screenshot_data.empty() ||
      format == proto::YieldScreenshot::IMAGE_FORMAT_UNSPECIFIED ||
      screenshot_result.dimensions.IsEmpty()) {
    return base::unexpected(proto::YieldScreenshot::STATUS_CAPTURE_FAILED);
  }

  if (screenshot_result.screenshot_data.size() > max_payload_bytes) {
    RecordYieldScreenshotPayloadSize(screenshot_result.screenshot_data.size());
    return base::unexpected(proto::YieldScreenshot::STATUS_CAPTURE_FAILED);
  }

  // TODO(crbug.com/594878715): Populate `YieldScreenshotPayload.expire_time`
  // and `YieldScreenshot.expiration_timestamp_sec` when uploading into an
  // ephemeral fallback container once `Container::is_ephemeral()` is
  // available.
  proto::YieldScreenshotPayload payload_proto;
  payload_proto.set_image_data(screenshot_result.screenshot_data.data(),
                               screenshot_result.screenshot_data.size());
  payload_proto.set_format(ToPayloadImageFormat(format));
  payload_proto.set_width_px(screenshot_result.dimensions.width());
  payload_proto.set_height_px(screenshot_result.dimensions.height());
  std::string serialized;
  if (!payload_proto.SerializeToString(&serialized)) {
    return base::unexpected(proto::YieldScreenshot::STATUS_CAPTURE_FAILED);
  }

  RecordYieldScreenshotPayloadSize(serialized.size());
  if (serialized.size() > max_payload_bytes) {
    return base::unexpected(proto::YieldScreenshot::STATUS_CAPTURE_FAILED);
  }

  SerializedYieldScreenshotPayload output;
  output.bytes = std::move(serialized);
  output.format = format;
  output.dimensions = screenshot_result.dimensions;
  return output;
}

}  // namespace actor
