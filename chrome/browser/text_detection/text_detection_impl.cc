// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/text_detection/text_detection_impl.h"

#include <cmath>
#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/notreached.h"
#include "components/accessibility/ocr/ocr_service_handler_factory.h"
#include "components/accessibility/ocr/optical_character_recognizer.h"
#include "content/public/browser/execution_context_data.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "services/screen_ai/public/mojom/screen_ai_service.mojom.h"
#include "services/shape_detection/public/mojom/textdetection.mojom.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/transform.h"

namespace text_detection {

namespace {

constexpr char kTextDetectionImplUserDataKey[] = "TextDetectionImplUserDataKey";

}  // namespace

struct TextDetectionImpl::QueuedRequest {
  mojo::ReceiverId receiver_id;
  SkBitmap bitmap;
  DetectCallback callback;
};

// static
void TextDetectionImpl::Create(
    content::BrowserContext* browser_context,
    content::ExecutionContextData& context_data,
    mojo::PendingReceiver<shape_detection::mojom::TextDetection> receiver) {
  CHECK(browser_context);
  auto* ocr_service_handler =
      screen_ai::OcrServiceHandlerFactory::GetForBrowserContext(
          browser_context);
  if (!ocr_service_handler) {
    return;
  }
  auto* impl = static_cast<TextDetectionImpl*>(
      context_data.GetUserData(kTextDetectionImplUserDataKey));
  if (!impl) {
    auto new_impl =
        base::WrapUnique(new TextDetectionImpl(*ocr_service_handler));
    impl = new_impl.get();
    context_data.SetUserData(kTextDetectionImplUserDataKey,
                             std::move(new_impl));
  } else if (impl->ocr_status_ == OcrStatus::kFailed) {
    impl->InitializeOcr(*ocr_service_handler);
  }
  impl->AddReceiver(std::move(receiver));
}

// static
TextDetectionImpl* TextDetectionImpl::CreateForTesting(
    content::ExecutionContextData& context_data,
    scoped_refptr<screen_ai::OpticalCharacterRecognizer> ocr,
    mojo::PendingReceiver<shape_detection::mojom::TextDetection> receiver) {
  auto* impl = static_cast<TextDetectionImpl*>(
      context_data.GetUserData(kTextDetectionImplUserDataKey));
  if (!impl) {
    auto new_impl = base::WrapUnique(new TextDetectionImpl(std::move(ocr)));
    impl = new_impl.get();
    context_data.SetUserData(kTextDetectionImplUserDataKey,
                             std::move(new_impl));
  } else if (impl->ocr_status_ == OcrStatus::kFailed) {
    impl->SetOcrForTesting(std::move(ocr));  // IN-TEST
  } else {
    CHECK_EQ(impl->ocr_, ocr);
  }
  impl->AddReceiver(std::move(receiver));
  return impl;
}

TextDetectionImpl::TextDetectionImpl(
    screen_ai::OcrServiceHandler& ocr_service_handler) {
  receivers_.set_disconnect_handler(base::BindRepeating(
      &TextDetectionImpl::OnReceiverDisconnected, base::Unretained(this)));
  InitializeOcr(ocr_service_handler);
}

// Used only in tests via CreateForTesting().
TextDetectionImpl::TextDetectionImpl(
    scoped_refptr<screen_ai::OpticalCharacterRecognizer> ocr) {
  receivers_.set_disconnect_handler(base::BindRepeating(
      &TextDetectionImpl::OnReceiverDisconnected, base::Unretained(this)));
  SetOcrForTesting(std::move(ocr));  // IN-TEST
}

TextDetectionImpl::~TextDetectionImpl() = default;

void TextDetectionImpl::InitializeOcr(
    screen_ai::OcrServiceHandler& ocr_service_handler) {
  CHECK_NE(ocr_status_, OcrStatus::kReady);
  CHECK_EQ(pending_requests_, 0u);
  CHECK(queued_requests_.empty());
  CHECK(pending_ensure_ready_callbacks_.empty());
  ocr_status_ = OcrStatus::kPending;
  ocr_ = screen_ai::OpticalCharacterRecognizer::CreateWithStatusCallback(
      &ocr_service_handler, screen_ai::mojom::OcrClientType::kTextDetectionApi,
      base::BindOnce(&TextDetectionImpl::OnOcrInitialized,
                     weak_factory_.GetWeakPtr()));
}

void TextDetectionImpl::SetOcrForTesting(
    scoped_refptr<screen_ai::OpticalCharacterRecognizer> ocr) {
  CHECK(ocr);
  CHECK_NE(ocr_status_, OcrStatus::kReady);
  CHECK_EQ(pending_requests_, 0u);
  CHECK(queued_requests_.empty());
  CHECK(pending_ensure_ready_callbacks_.empty());
  ocr_ = std::move(ocr);
  if (ocr_->StatusAvailableForTesting()) {
    ocr_status_ = ocr_->is_ready() ? OcrStatus::kReady : OcrStatus::kFailed;
  } else {
    ocr_status_ = OcrStatus::kPending;
  }
}

void TextDetectionImpl::AddReceiver(
    mojo::PendingReceiver<shape_detection::mojom::TextDetection> receiver) {
  receivers_.Add(this, std::move(receiver), /*context=*/false);
}

void TextDetectionImpl::OnReceiverDisconnected() {
  CleanupReceiverState(receivers_.current_receiver());
}

void TextDetectionImpl::CleanupReceiverState(mojo::ReceiverId receiver_id) {
  pending_ensure_ready_callbacks_.erase(receiver_id);
  const size_t removed = std::erase_if(
      queued_requests_, [receiver_id](const QueuedRequest& request) {
        return request.receiver_id == receiver_id;
      });
  CHECK_GE(pending_requests_, removed);
  pending_requests_ -= removed;
  // TODO(crbug.com/599791561): Clean up `this` (or disconnect the OCR
  // annotator) when `receivers_.empty() && pending_requests_ == 0` so idle
  // contexts do not keep the annotator active.
}

void TextDetectionImpl::SimulateOcrInitializationForTesting(bool successful) {
  OnOcrInitialized(successful);
}

void TextDetectionImpl::OnOcrInitialized(bool successful) {
  ocr_status_ = successful ? OcrStatus::kReady : OcrStatus::kFailed;

  auto ensure_ready_callbacks =
      std::exchange(pending_ensure_ready_callbacks_, {});
  for (auto& [receiver_id, callback] : ensure_ready_callbacks) {
    std::move(callback).Run(successful);
  }

  auto requests = std::exchange(queued_requests_, {});
  for (auto& request : requests) {
    if (!successful) {
      CHECK_GT(pending_requests_, 0u);
      --pending_requests_;
      // TODO(crbug.com/570081637): The Detect() error handling spec is not
      // finalized yet, so we currently return empty results. Revisit this once
      // the spec defines the expected error type.
      std::move(request.callback)
          .Run(std::vector<shape_detection::mojom::TextDetectionResultPtr>());
      continue;
    }
    DispatchOcrRequest(request.bitmap, std::move(request.callback));
  }
}

void TextDetectionImpl::EnsureReady(EnsureReadyCallback callback) {
  bool& ensure_ready_called = receivers_.current_context();
  if (ensure_ready_called) {
    // Each `TextDetector.create()` call in Blink binds a dedicated
    // `TextDetection` pipe and invokes `EnsureReady()` at most once. Receiving
    // more than one `EnsureReady()` call on the same receiver indicates a
    // compromised renderer.
    const mojo::ReceiverId receiver_id = receivers_.current_receiver();
    receivers_.ReportBadMessage("Unexpected duplicate EnsureReady() request.");
    // `ReportBadMessage()` removes the receiver without running the disconnect
    // handler, so clean up any pending state for this receiver explicitly after
    // its pipe is closed.
    CleanupReceiverState(receiver_id);
    return;
  }
  ensure_ready_called = true;

  auto safe_callback =
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(std::move(callback), false);
  switch (ocr_status_) {
    case OcrStatus::kPending:
      pending_ensure_ready_callbacks_.emplace(receivers_.current_receiver(),
                                              std::move(safe_callback));
      return;
    case OcrStatus::kReady:
      std::move(safe_callback).Run(true);
      return;
    case OcrStatus::kFailed:
      std::move(safe_callback).Run(false);
      return;
  }
  NOTREACHED();
}

void TextDetectionImpl::Detect(const SkBitmap& bitmap,
                               DetectCallback callback) {
  auto safe_callback = mojo::WrapCallbackWithDefaultInvokeIfNotRun(
      std::move(callback),
      std::vector<shape_detection::mojom::TextDetectionResultPtr>());
  // TODO(crbug.com/570081637): Add a maximum bitmap dimension check
  // (`screen_ai::GetMaxDimensionForOCR()`) in follow-up CL
  // https://crrev.com/c/8535947 once Blink downsamples oversized images.
  if (bitmap.drawsNothing()) {
    std::move(safe_callback)
        .Run(std::vector<shape_detection::mojom::TextDetectionResultPtr>());
    return;
  }

  if (ocr_status_ == OcrStatus::kFailed) {
    // OCR failed to initialize or device is not compatible.
    // TODO(crbug.com/570081637): The Detect() error handling spec is not
    // finalized yet, so we currently return empty results. Revisit this once
    // the spec defines the expected error type.
    std::move(safe_callback)
        .Run(std::vector<shape_detection::mojom::TextDetectionResultPtr>());
    return;
  }

  if (pending_requests_ >= kMaxPendingRequests) {
    // TODO(crbug.com/570081637): The Detect() error handling spec is not
    // finalized yet, so we currently return empty results. Revisit this once
    // the spec defines the expected error type.
    std::move(safe_callback)
        .Run(std::vector<shape_detection::mojom::TextDetectionResultPtr>());
    return;
  }

  ++pending_requests_;
  if (ocr_status_ == OcrStatus::kPending) {
    // OCR initialization or component download is still in progress.
    queued_requests_.emplace_back(receivers_.current_receiver(), bitmap,
                                  std::move(safe_callback));
    return;
  }

  CHECK_EQ(ocr_status_, OcrStatus::kReady);
  DispatchOcrRequest(bitmap, std::move(safe_callback));
}

void TextDetectionImpl::DispatchOcrRequest(const SkBitmap& bitmap,
                                           DetectCallback callback) {
  CHECK(ocr_);
  ocr_->PerformOCR(bitmap, mojo::WrapCallbackWithDefaultInvokeIfNotRun(
                               base::BindOnce(&TextDetectionImpl::OnOcrResults,
                                              weak_factory_.GetWeakPtr(),
                                              std::move(callback)),
                               screen_ai::mojom::VisualAnnotationPtr()));
}

void TextDetectionImpl::OnOcrResults(
    DetectCallback callback,
    screen_ai::mojom::VisualAnnotationPtr visual_annotation) {
  CHECK_GT(pending_requests_, 0u);
  --pending_requests_;

  std::vector<shape_detection::mojom::TextDetectionResultPtr> results;
  if (!visual_annotation) {
    std::move(callback).Run(std::move(results));
    // TODO(crbug.com/599791561): Also run idle cleanup here when
    // `receivers_.empty() && pending_requests_ == 0`.
    return;
  }

  results.reserve(visual_annotation->lines.size());
  for (const auto& line : visual_annotation->lines) {
    if (line->text_line.empty()) {
      continue;
    }

    auto result = shape_detection::mojom::TextDetectionResult::New();
    result->raw_value = line->text_line;

    // The OCR service provides an unrotated bounding box along with a clockwise
    // rotation angle around the top-left corner (x, y). Apply this rotation
    // to obtain the actual oriented polygon corner points and the enclosing
    // axis-aligned bounding box required by the Web API.
    gfx::RectF box(line->bounding_box);
    gfx::Transform transform;
    if (std::isfinite(line->bounding_box_angle) &&
        line->bounding_box_angle != 0.0f) {
      transform.Rotate(line->bounding_box_angle);
      transform.ApplyTransformOrigin(box.x(), box.y(), 0);
    }

    // Per
    // https://wicg.github.io/shape-detection-api/text.html#detectedtext-section:
    // Enumerate corner points clockwise starting from top-left.
    result->corner_points.push_back(transform.MapPoint(box.origin()));
    result->corner_points.push_back(transform.MapPoint(box.top_right()));
    result->corner_points.push_back(transform.MapPoint(box.bottom_right()));
    result->corner_points.push_back(transform.MapPoint(box.bottom_left()));
    result->bounding_box = transform.MapRect(box);
    results.push_back(std::move(result));
  }

  std::move(callback).Run(std::move(results));
  // TODO(crbug.com/599791561): Also run idle cleanup here when
  // `receivers_.empty() && pending_requests_ == 0`.
}

}  // namespace text_detection
