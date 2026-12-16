// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TRANSPORT_YIELD_SCREENSHOT_CAPTURER_H_
#define CHROME_BROWSER_ACTOR_TRANSPORT_YIELD_SCREENSHOT_CAPTURER_H_

#include <memory>
#include <optional>

#include "base/containers/flat_map.h"
#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "chrome/browser/actor/transport/tab_context_item_uploader.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"

namespace content {
class WebContents;
}  // namespace content

namespace page_content_annotations {
struct FetchPageContextOptions;
}  // namespace page_content_annotations

namespace actor {

// Gates viewport screenshot capture and TabContext upload during actuation
// yields (browser-initiated `UserYield` responses and yield-reason
// `PauseTaskRequest`s).
BASE_DECLARE_FEATURE(kActorYieldScreenshotUpload);
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kYieldScreenshotTimeout);
BASE_DECLARE_FEATURE_PARAM(int, kYieldScreenshotMaxWidthPx);
BASE_DECLARE_FEATURE_PARAM(int, kYieldScreenshotMaxHeightPx);

// Captures viewport screenshots for actuation yields, serializes them into
// `YieldScreenshotPayload`, and uploads them via an injected
// `TabContextItemUploader`. All errors are non-fatal and reported through
// `proto::YieldScreenshot::Status`.
class YieldScreenshotCapturer {
 public:
  // UMA enum backing `Actor.YieldScreenshot.Status`. Values mirror
  // `proto::YieldScreenshot::Status` and must not be reordered or reused.
  // LINT.IfChange(ActorYieldScreenshotStatus)
  enum class YieldScreenshotStatusForMetrics {
    kUnspecified = 0,
    kOk = 1,
    kDisabled = 2,
    kCaptureFailed = 3,
    kUploadFailed = 4,
    kTimedOut = 5,
    kNotEligible = 6,
    kMaxValue = kNotEligible,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/actor/enums.xml:ActorYieldScreenshotStatus)

  // Non-zero identifier for an in-flight capture/upload request, used to
  // cancel a specific request via `Cancel()`. `kInvalidRequestId` (0)
  // indicates that the request already completed before `CaptureAndUpload()`
  // returned.
  using RequestId = int;
  static constexpr RequestId kInvalidRequestId = 0;

  using CaptureCallback = base::OnceCallback<void(proto::YieldScreenshot)>;
  using FetchScreenshotCallback = base::RepeatingCallback<void(
      content::WebContents&,
      const page_content_annotations::FetchPageContextOptions&,
      page_content_annotations::FetchPageContextResultCallback)>;

  // `uploader` may be null (for example, when TabContext upload features are
  // disabled), in which case captures immediately report `STATUS_DISABLED`.
  // When non-null, `uploader` must outlive this capturer.
  explicit YieldScreenshotCapturer(
      TabContextItemUploader* uploader,
      FetchScreenshotCallback fetch_screenshot = {});
  YieldScreenshotCapturer(const YieldScreenshotCapturer&) = delete;
  YieldScreenshotCapturer& operator=(const YieldScreenshotCapturer&) = delete;
  // Drops all pending requests without invoking callbacks and releases any
  // held capturer count locks.
  ~YieldScreenshotCapturer();

  // Captures a viewport screenshot of `web_contents`, validates eligibility
  // and payload size, wraps the encoded bytes in `YieldScreenshotPayload`, and
  // uploads it into TabContext storage.
  //
  // If `shared_container` is provided, uploads into that container (so items
  // within one yield share a container); otherwise mints a fresh per-yield
  // container after capture and size validation pass.
  //
  // `capture_count_lock`, if non-null, is held until capture completes, times
  // out, or is cancelled. If null, a capturer count lock is acquired on
  // `web_contents` before starting capture.
  //
  // Returns a non-zero `RequestId` while the request remains in flight, or
  // `kInvalidRequestId` if `callback` was already invoked synchronously.
  RequestId CaptureAndUpload(content::WebContents* web_contents,
                             CaptureCallback callback,
                             base::ScopedClosureRunner capture_count_lock = {},
                             std::optional<TabContextItemUploader::Container>
                                 shared_container = std::nullopt);

  // Cancels an in-flight request by ID, releasing its capturer count lock and
  // invoking its callback with `STATUS_NOT_ELIGIBLE`. No-op if `request_id` is
  // `kInvalidRequestId` or already finished.
  void Cancel(RequestId request_id);

 private:
  struct PendingRequest;

  void OnScreenshotFetched(
      RequestId request_id,
      base::TimeTicks capture_start,
      page_content_annotations::FetchPageContextResultCallbackArg result);
  void OnScreenshotUploaded(
      RequestId request_id,
      base::TimeTicks upload_start,
      base::expected<proto::TabContextItemRef, TabContextUploadError> result);
  void OnTimeout(RequestId request_id);
  void FinishRequest(RequestId request_id, proto::YieldScreenshot screenshot);

  raw_ptr<TabContextItemUploader> uploader_;
  FetchScreenshotCallback fetch_screenshot_;
  RequestId next_request_id_ = 1;
  base::flat_map<RequestId, std::unique_ptr<PendingRequest>> pending_requests_;
  base::WeakPtrFactory<YieldScreenshotCapturer> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TRANSPORT_YIELD_SCREENSHOT_CAPTURER_H_
