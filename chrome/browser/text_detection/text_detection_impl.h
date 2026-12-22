// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TEXT_DETECTION_TEXT_DETECTION_IMPL_H_
#define CHROME_BROWSER_TEXT_DETECTION_TEXT_DETECTION_IMPL_H_

#include <cstddef>
#include <vector>

#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/supports_user_data.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "services/screen_ai/public/mojom/screen_ai_service.mojom-forward.h"
#include "services/shape_detection/public/mojom/textdetection.mojom.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"

class SkBitmap;

namespace content {
class BrowserContext;
class ExecutionContextData;
}  // namespace content

namespace screen_ai {
class OcrServiceHandler;
class OpticalCharacterRecognizer;
}

namespace text_detection {

// Implements `shape_detection::mojom::TextDetection` using the browser OCR
// engine on desktop platforms across `Window`, `DedicatedWorker`,
// `SharedWorker`, and `ServiceWorker` execution contexts.
//
// A single instance is stored as user data on the requesting execution
// context's `content::ExecutionContextData` and owns a `mojo::ReceiverSet` for
// all bound pipes in that context, ensuring pipes are closed and pending OCR
// callbacks are cancelled when the execution context is torn down.
class TextDetectionImpl : public shape_detection::mojom::TextDetection,
                          public base::SupportsUserData::Data {
 public:
  // Temporary cap on total pending and in-flight Detect() requests per
  // execution context (both during and after OCR initialization) to avoid
  // unbounded memory growth / overflow attacks.
  static constexpr size_t kMaxPendingRequests = 10;

  // Gets or creates the `TextDetectionImpl` owned by `context_data` and binds
  // `receiver` to it. `browser_context` must be non-null and is not retained;
  // `receiver` is dropped if `browser_context` has no `OcrServiceHandler` (for
  // example, system profiles). If a previous OCR initialization failed, binding
  // a new receiver retries initialization in place.
  static void Create(
      content::BrowserContext* browser_context,
      content::ExecutionContextData& context_data,
      mojo::PendingReceiver<shape_detection::mojom::TextDetection> receiver);

  // Gets or creates the `TextDetectionImpl` owned by `context_data` backed by
  // `ocr` (must be non-null) and binds `receiver` to it. Returns a non-owning
  // pointer to the instance owned by `context_data`.
  static TextDetectionImpl* CreateForTesting(
      content::ExecutionContextData& context_data,
      scoped_refptr<screen_ai::OpticalCharacterRecognizer> ocr,
      mojo::PendingReceiver<shape_detection::mojom::TextDetection> receiver);

  TextDetectionImpl(const TextDetectionImpl&) = delete;
  TextDetectionImpl& operator=(const TextDetectionImpl&) = delete;
  ~TextDetectionImpl() override;

  // shape_detection::mojom::TextDetection:
  void Detect(const SkBitmap& bitmap, DetectCallback callback) override;
  void EnsureReady(EnsureReadyCallback callback) override;

  void SimulateOcrInitializationForTesting(bool successful);
  size_t GetReceiverCountForTesting() const { return receivers_.size(); }

 private:
  enum class OcrStatus {
    kPending,
    kReady,
    kFailed,
  };

  struct QueuedRequest;

  // `ocr_service_handler` is not retained.
  explicit TextDetectionImpl(screen_ai::OcrServiceHandler& ocr_service_handler);

  // Used only in tests via CreateForTesting() to inject a fake
  // OpticalCharacterRecognizer.
  explicit TextDetectionImpl(
      scoped_refptr<screen_ai::OpticalCharacterRecognizer> ocr);

  void InitializeOcr(screen_ai::OcrServiceHandler& ocr_service_handler);
  void SetOcrForTesting(
      scoped_refptr<screen_ai::OpticalCharacterRecognizer> ocr);
  void AddReceiver(
      mojo::PendingReceiver<shape_detection::mojom::TextDetection> receiver);
  void OnReceiverDisconnected();
  void CleanupReceiverState(mojo::ReceiverId receiver_id);
  void DispatchOcrRequest(const SkBitmap& bitmap, DetectCallback callback);
  void OnOcrInitialized(bool successful);
  void OnOcrResults(DetectCallback callback,
                    screen_ai::mojom::VisualAnnotationPtr visual_annotation);

  scoped_refptr<screen_ai::OpticalCharacterRecognizer> ocr_;
  OcrStatus ocr_status_ = OcrStatus::kPending;

  // Total number of unfinished Detect() requests across all receivers in this
  // execution context (including both those queued in `queued_requests_`
  // waiting for OCR initialization and those actively in flight in
  // `ocr_->PerformOCR()`).
  size_t pending_requests_ = 0;

  // Declared before `receivers_` so `~TextDetectionImpl()` closes all Mojo
  // pipes before destroying wrapped callbacks, preventing spurious default
  // replies during execution context teardown.
  std::vector<QueuedRequest> queued_requests_;
  absl::flat_hash_map<mojo::ReceiverId, EnsureReadyCallback>
      pending_ensure_ready_callbacks_;

  // Per-receiver boolean tracks whether `EnsureReady()` has already been called
  // on that pipe.
  mojo::ReceiverSet<shape_detection::mojom::TextDetection, bool> receivers_;

  base::WeakPtrFactory<TextDetectionImpl> weak_factory_{this};
};

}  // namespace text_detection

#endif  // CHROME_BROWSER_TEXT_DETECTION_TEXT_DETECTION_IMPL_H_
