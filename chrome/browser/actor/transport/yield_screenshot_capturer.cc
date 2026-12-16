// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/yield_screenshot_capturer.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/field_trial_params.h"
#include "base/metrics/histogram_functions.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/types/expected.h"
#include "chrome/browser/actor/transport/tab_context_item_uploader.h"
#include "chrome/browser/actor/transport/yield_screenshot_payload.h"
// TODO(crbug.com/584863288): Relocate `glic::IsTabValidForSharing()` and
// `glic::IsScreenshotBlockedByEnterprisePolicy()` to shared non-Glic helpers
// so `actor/transport/` does not depend on `chrome/browser/glic/`.
#include "chrome/browser/glic/host/context/glic_sharing_utils.h"
#include "chrome/browser/page_content_annotations/multi_source_page_context_fetcher.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"
#include "components/page_content_annotations/content/page_context_fetcher_options.h"
#include "content/public/browser/web_contents.h"
#include "ui/gfx/geometry/size.h"

namespace actor {

BASE_FEATURE(kActorYieldScreenshotUpload, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(base::TimeDelta,
                   kYieldScreenshotTimeout,
                   &kActorYieldScreenshotUpload,
                   base::Milliseconds(2000));

BASE_FEATURE_PARAM(int,
                   kYieldScreenshotMaxWidthPx,
                   &kActorYieldScreenshotUpload,
                   1280);

BASE_FEATURE_PARAM(int,
                   kYieldScreenshotMaxHeightPx,
                   &kActorYieldScreenshotUpload,
                   1280);

namespace {

constexpr int kDefaultYieldScreenshotMaxDimensionPx = 1280;

base::TimeDelta GetYieldScreenshotTimeout() {
  static constexpr base::TimeDelta kDefaultYieldScreenshotTimeout =
      base::Milliseconds(2000);
  const base::TimeDelta configured = kYieldScreenshotTimeout.Get();
  return configured.is_positive() && !configured.is_inf()
             ? configured
             : kDefaultYieldScreenshotTimeout;
}

int GetYieldScreenshotMaxWidthPx() {
  const int configured = kYieldScreenshotMaxWidthPx.Get();
  return configured > 0 ? configured : kDefaultYieldScreenshotMaxDimensionPx;
}

int GetYieldScreenshotMaxHeightPx() {
  const int configured = kYieldScreenshotMaxHeightPx.Get();
  return configured > 0 ? configured : kDefaultYieldScreenshotMaxDimensionPx;
}

YieldScreenshotCapturer::YieldScreenshotStatusForMetrics
ToYieldScreenshotStatusForMetrics(proto::YieldScreenshot::Status status) {
  using MetricsStatus =
      YieldScreenshotCapturer::YieldScreenshotStatusForMetrics;
  switch (status) {
    case proto::YieldScreenshot::STATUS_OK:
      return MetricsStatus::kOk;
    case proto::YieldScreenshot::STATUS_DISABLED:
      return MetricsStatus::kDisabled;
    case proto::YieldScreenshot::STATUS_CAPTURE_FAILED:
      return MetricsStatus::kCaptureFailed;
    case proto::YieldScreenshot::STATUS_UPLOAD_FAILED:
      return MetricsStatus::kUploadFailed;
    case proto::YieldScreenshot::STATUS_TIMED_OUT:
      return MetricsStatus::kTimedOut;
    case proto::YieldScreenshot::STATUS_NOT_ELIGIBLE:
      return MetricsStatus::kNotEligible;
    case proto::YieldScreenshot::STATUS_UNSPECIFIED:
    default:
      return MetricsStatus::kUnspecified;
  }
}

void RecordYieldScreenshotStatus(proto::YieldScreenshot::Status status) {
  static constexpr char kYieldScreenshotStatusHistogram[] =
      "Actor.YieldScreenshot.Status";
  base::UmaHistogramEnumeration(kYieldScreenshotStatusHistogram,
                                ToYieldScreenshotStatusForMetrics(status));
}

proto::YieldScreenshot MakeStatusScreenshot(
    proto::YieldScreenshot::Status status) {
  proto::YieldScreenshot screenshot;
  screenshot.set_status(status);
  return screenshot;
}

void FinishImmediately(YieldScreenshotCapturer::CaptureCallback callback,
                       proto::YieldScreenshot::Status status) {
  RecordYieldScreenshotStatus(status);
  std::move(callback).Run(MakeStatusScreenshot(status));
}

page_content_annotations::ScreenshotOptions BuildScreenshotOptions() {
  page_content_annotations::ScreenshotOptions::ScreenshotCollectionOptions
      collection_options;
  collection_options.max_width = GetYieldScreenshotMaxWidthPx();
  collection_options.max_height = GetYieldScreenshotMaxHeightPx();
  collection_options.screenshot_image_format =
      page_content_annotations::ScreenshotOptions::ScreenshotImageFormat::kWebp;
  collection_options.screenshot_compression_quality = page_content_annotations::
      ScreenshotOptions::ScreenshotCompressionQuality::kHigh;

  page_content_annotations::ScreenshotOptions options =
      page_content_annotations::ScreenshotOptions::ViewportOnly(
          /*paint_preview_options=*/std::nullopt, collection_options);
  options.set_is_screenshot_allowed_callback(
      base::BindRepeating([](content::WebContents* contents) {
        return glic::IsTabValidForSharing(contents) &&
               !glic::IsScreenshotBlockedByEnterprisePolicy(contents);
      }));
  return options;
}

}  // namespace

struct YieldScreenshotCapturer::PendingRequest {
  std::optional<TabContextItemUploader::Container> shared_container;
  base::ScopedClosureRunner capture_count_lock;
  CaptureCallback callback;
  base::OneShotTimer timeout_timer;
  base::TimeTicks start_time;
  proto::YieldScreenshot::ImageFormat format =
      proto::YieldScreenshot::IMAGE_FORMAT_UNSPECIFIED;
  int width_px = 0;
  int height_px = 0;
};

YieldScreenshotCapturer::YieldScreenshotCapturer(
    TabContextItemUploader* uploader,
    FetchScreenshotCallback fetch_screenshot)
    : uploader_(uploader),
      fetch_screenshot_(
          fetch_screenshot
              ? std::move(fetch_screenshot)
              : base::BindRepeating(
                    [](content::WebContents& web_contents,
                       const page_content_annotations::FetchPageContextOptions&
                           options,
                       page_content_annotations::FetchPageContextResultCallback
                           callback) {
                      page_content_annotations::FetchPageContext(
                          web_contents, options,
                          /*progress_listener=*/nullptr, std::move(callback));
                    })) {}

YieldScreenshotCapturer::~YieldScreenshotCapturer() = default;

YieldScreenshotCapturer::RequestId YieldScreenshotCapturer::CaptureAndUpload(
    content::WebContents* web_contents,
    CaptureCallback callback,
    base::ScopedClosureRunner capture_count_lock,
    std::optional<TabContextItemUploader::Container> shared_container) {
  CHECK(callback);
  if (!base::FeatureList::IsEnabled(kActorYieldScreenshotUpload) ||
      !uploader_ || !uploader_->CanUpload()) {
    capture_count_lock.RunAndReset();
    FinishImmediately(std::move(callback),
                      proto::YieldScreenshot::STATUS_DISABLED);
    return kInvalidRequestId;
  }

  if (!web_contents || web_contents->IsCrashed() ||
      web_contents->IsBeingDestroyed() ||
      !glic::IsTabValidForSharing(web_contents) ||
      glic::IsScreenshotBlockedByEnterprisePolicy(web_contents)) {
    capture_count_lock.RunAndReset();
    FinishImmediately(std::move(callback),
                      proto::YieldScreenshot::STATUS_NOT_ELIGIBLE);
    return kInvalidRequestId;
  }

  if (!capture_count_lock) {
    capture_count_lock = web_contents->IncrementCapturerCount(
        gfx::Size(), /*stay_hidden=*/false, /*stay_awake=*/false,
        /*is_activity=*/false);
  }

  const base::TimeTicks capture_start = base::TimeTicks::Now();
  const RequestId request_id = next_request_id_++;
  auto request = std::make_unique<PendingRequest>();
  request->shared_container = std::move(shared_container);
  request->capture_count_lock = std::move(capture_count_lock);
  request->callback = std::move(callback);
  request->start_time = capture_start;
  request->timeout_timer.Start(
      FROM_HERE, GetYieldScreenshotTimeout(),
      base::BindOnce(&YieldScreenshotCapturer::OnTimeout,
                     weak_ptr_factory_.GetWeakPtr(), request_id));
  pending_requests_.emplace(request_id, std::move(request));

  page_content_annotations::FetchPageContextOptions options;
  options.screenshot_options = BuildScreenshotOptions();
  base::WeakPtr<YieldScreenshotCapturer> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  fetch_screenshot_.Run(
      *web_contents, options,
      base::BindOnce(&YieldScreenshotCapturer::OnScreenshotFetched, weak_this,
                     request_id, capture_start));
  return weak_this && pending_requests_.contains(request_id)
             ? request_id
             : kInvalidRequestId;
}

void YieldScreenshotCapturer::Cancel(RequestId request_id) {
  if (request_id == kInvalidRequestId ||
      !pending_requests_.contains(request_id)) {
    return;
  }
  FinishRequest(request_id, MakeStatusScreenshot(
                                proto::YieldScreenshot::STATUS_NOT_ELIGIBLE));
}

void YieldScreenshotCapturer::OnScreenshotFetched(
    RequestId request_id,
    base::TimeTicks capture_start,
    page_content_annotations::FetchPageContextResultCallbackArg result) {
  static constexpr char kYieldScreenshotCaptureDurationHistogram[] =
      "Actor.YieldScreenshot.CaptureDuration";
  base::UmaHistogramMediumTimes(kYieldScreenshotCaptureDurationHistogram,
                                base::TimeTicks::Now() - capture_start);
  auto it = pending_requests_.find(request_id);
  if (it == pending_requests_.end()) {
    return;
  }
  PendingRequest& request = *it->second;
  request.capture_count_lock.RunAndReset();

  base::expected<SerializedYieldScreenshotPayload,
                 proto::YieldScreenshot::Status>
      payload = SerializeYieldScreenshotPayload(
          result, TabContextItemUploader::GetMaxPayloadBytes());
  if (!payload.has_value()) {
    FinishRequest(request_id, MakeStatusScreenshot(payload.error()));
    return;
  }

  // Scope TabContext containers per yield rather than per task across yields,
  // so a later screenshot decryption token cannot decrypt an earlier yield's
  // items (such as a credential picker).
  base::expected<TabContextItemUploader::Container, TabContextUploadError>
      container = request.shared_container ? base::ok(*request.shared_container)
                                           : uploader_->CreateContainer();
  if (!container.has_value()) {
    FinishRequest(request_id, MakeStatusScreenshot(
                                  ToYieldScreenshotStatus(container.error())));
    return;
  }

  request.format = payload->format;
  request.width_px = payload->dimensions.width();
  request.height_px = payload->dimensions.height();

  uploader_->Upload(
      *container, std::move(payload->bytes),
      base::BindOnce(&YieldScreenshotCapturer::OnScreenshotUploaded,
                     weak_ptr_factory_.GetWeakPtr(), request_id,
                     base::TimeTicks::Now()));
}

void YieldScreenshotCapturer::OnScreenshotUploaded(
    RequestId request_id,
    base::TimeTicks upload_start,
    base::expected<proto::TabContextItemRef, TabContextUploadError> result) {
  static constexpr char kYieldScreenshotUploadDurationHistogram[] =
      "Actor.YieldScreenshot.UploadDuration";
  base::UmaHistogramMediumTimes(kYieldScreenshotUploadDurationHistogram,
                                base::TimeTicks::Now() - upload_start);
  auto it = pending_requests_.find(request_id);
  if (it == pending_requests_.end()) {
    return;
  }
  PendingRequest& request = *it->second;

  if (!result.has_value()) {
    FinishRequest(request_id, MakeStatusScreenshot(
                                  ToYieldScreenshotStatus(result.error())));
    return;
  }

  proto::YieldScreenshot screenshot =
      MakeStatusScreenshot(proto::YieldScreenshot::STATUS_OK);
  *screenshot.mutable_tab_context_item() = std::move(*result);
  screenshot.set_format(request.format);
  screenshot.set_width_px(request.width_px);
  screenshot.set_height_px(request.height_px);
  FinishRequest(request_id, std::move(screenshot));
}

void YieldScreenshotCapturer::OnTimeout(RequestId request_id) {
  FinishRequest(request_id,
                MakeStatusScreenshot(proto::YieldScreenshot::STATUS_TIMED_OUT));
}

void YieldScreenshotCapturer::FinishRequest(RequestId request_id,
                                            proto::YieldScreenshot screenshot) {
  auto it = pending_requests_.find(request_id);
  if (it == pending_requests_.end()) {
    return;
  }
  std::unique_ptr<PendingRequest> request = std::move(it->second);
  pending_requests_.erase(it);
  request->timeout_timer.Stop();
  request->capture_count_lock.RunAndReset();
  RecordYieldScreenshotStatus(screenshot.status());
  static constexpr char kYieldScreenshotTotalDurationHistogram[] =
      "Actor.YieldScreenshot.TotalDuration";
  base::UmaHistogramMediumTimes(kYieldScreenshotTotalDurationHistogram,
                                base::TimeTicks::Now() - request->start_time);
  std::move(request->callback).Run(std::move(screenshot));
}

}  // namespace actor
