// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TRANSPORT_YIELD_SCREENSHOT_PAYLOAD_H_
#define CHROME_BROWSER_ACTOR_TRANSPORT_YIELD_SCREENSHOT_PAYLOAD_H_

#include <stddef.h>

#include <string>

#include "base/types/expected.h"
#include "chrome/browser/actor/transport/tab_context_item_uploader.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"
#include "components/page_content_annotations/content/page_context_fetcher_metrics.h"
#include "ui/gfx/geometry/size.h"

namespace actor {

// Serialized `YieldScreenshotPayload` bytes paired with image metadata copied
// onto the transport `proto::YieldScreenshot` response after upload.
struct SerializedYieldScreenshotPayload {
  SerializedYieldScreenshotPayload();
  SerializedYieldScreenshotPayload(SerializedYieldScreenshotPayload&&) noexcept;
  SerializedYieldScreenshotPayload& operator=(
      SerializedYieldScreenshotPayload&&) noexcept;
  ~SerializedYieldScreenshotPayload();

  std::string bytes;
  proto::YieldScreenshot::ImageFormat format =
      proto::YieldScreenshot::IMAGE_FORMAT_UNSPECIFIED;
  gfx::Size dimensions;
};

// Maps a `FetchPageContextError` to the corresponding transport yield
// screenshot status (treating `kPageContextNotEligible` and
// `kWebContentsWentAway` as `STATUS_NOT_ELIGIBLE`, and other errors as
// `STATUS_CAPTURE_FAILED`).
proto::YieldScreenshot::Status ToYieldScreenshotStatus(
    page_content_annotations::FetchPageContextError error);

// Maps a `ScreenshotCaptureStatus` from an error result to the corresponding
// transport status (mapping `kTimeout` to `STATUS_TIMED_OUT`,
// `kBlockedByEnterprisePolicy` and `kNoViewOrSurface` to
// `STATUS_NOT_ELIGIBLE`, and remaining values—including an unexpected
// `kSuccess` in the error slot—to `STATUS_CAPTURE_FAILED`).
proto::YieldScreenshot::Status ToYieldScreenshotStatus(
    page_content_annotations::ScreenshotCaptureStatus status);

// Maps a `TabContextUploadError` to the corresponding transport yield
// screenshot status (`kUnavailable` to `STATUS_DISABLED`, `kTimedOut` to
// `STATUS_TIMED_OUT`, `kEmptyPayload` and `kPayloadTooLarge` to
// `STATUS_CAPTURE_FAILED`, and remaining upload errors to
// `STATUS_UPLOAD_FAILED`).
proto::YieldScreenshot::Status ToYieldScreenshotStatus(
    TabContextUploadError error);

// Validates a `FetchPageContext` screenshot result (non-empty bytes, allowed
// image format, and non-empty dimensions), wraps its encoded bytes in a
// serialized `YieldScreenshotPayload` proto, and ensures both the raw image
// bytes and serialized payload fit within `max_payload_bytes`.
base::expected<SerializedYieldScreenshotPayload, proto::YieldScreenshot::Status>
SerializeYieldScreenshotPayload(
    const page_content_annotations::FetchPageContextResultCallbackArg& result,
    size_t max_payload_bytes);

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TRANSPORT_YIELD_SCREENSHOT_PAYLOAD_H_
