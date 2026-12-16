// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SCREEN_AI_PUBLIC_OPTICAL_CHARACTER_RECOGNIZER_H_
#define CHROME_BROWSER_SCREEN_AI_PUBLIC_OPTICAL_CHARACTER_RECOGNIZER_H_

#include <atomic>
#include <optional>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/memory/ref_counted_delete_on_sequence.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/threading/sequence_bound.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/screen_ai/public/mojom/screen_ai_service.mojom.h"

namespace {
class SequenceBoundReceiver;
}

namespace screen_ai {

class OcrServiceHandler;

// A simple class to initialize and perform OCR service.
// See OCR section in `chrome/browser/screen_ai/README.md` for more info.
class OpticalCharacterRecognizer
    : public base::RefCountedDeleteOnSequence<OpticalCharacterRecognizer> {
 public:
  using OcrDisconnectedCallback = base::RepeatingCallback<void()>;

  // Creates OCR that uses the OCR service of `handler`. If needed, triggers
  // download and initialization of the component. Calls `status_callback`
  // asynchronously after the OCR has been created and the service
  // initialization status is known.
  //
  // `handler` is what `OcrServiceHandlerFactory::GetForBrowserContext()`
  // returns. It can be null, as some browser contexts have no handler. Then
  // the OCR is never ready. The OCR can outlive `handler`: it stops using it
  // when `handler` shuts down, and is not ready from then on.
  static scoped_refptr<screen_ai::OpticalCharacterRecognizer>
  CreateWithStatusCallback(OcrServiceHandler* handler,
                           mojom::OcrClientType client_type,
                           base::OnceCallback<void(bool)> status_callback);

  // Same as `CreateWithStatusCallback()`, without the callback.
  static scoped_refptr<screen_ai::OpticalCharacterRecognizer> Create(
      OcrServiceHandler* handler,
      mojom::OcrClientType client_type);

  // Creates OCR for testing. The object will not be connected to ScreenAI
  // service and always returns empty results.
  static scoped_refptr<screen_ai::OpticalCharacterRecognizer>
  CreateForTesting();

  OpticalCharacterRecognizer(const OpticalCharacterRecognizer&) = delete;
  OpticalCharacterRecognizer& operator=(const OpticalCharacterRecognizer&) =
      delete;

  // Returns true if OCR service is ready. This state will be preserved if the
  // connection to the OCR service is reset due to being idle or if the service
  // is shut down. It is expected that the connection would be revivable when
  // needed. Can be called on any sequence.
  bool is_ready() const { return ready_.load().value_or(false); }

  // Must be called on the UI thread.
  bool is_connected() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return screen_ai_annotator_ && screen_ai_annotator_->is_bound() &&
           screen_ai_annotator_->is_connected();
  }

  bool StatusAvailableForTesting() const { return ready_.load().has_value(); }

  // Connects to the OCR service if not already connected. Does nothing if the
  // OCR has no handler, or if its handler has shut down. Must be called on the
  // UI thread.
  void MaybeConnectToOcrService();

  // Performs OCR on the given image and returns the results as a
  // `VisualAnnotation` struct. Returns empty results in the callback if the
  // service is not ready yet.
  virtual void PerformOCR(
      const SkBitmap& image,
      base::OnceCallback<void(mojom::VisualAnnotationPtr)> callback);

#if BUILDFLAG(IS_CHROMEOS)
  // Performs OCR on the given image and returns the results as an accessibility
  // tree update. Returns empty results in the callback if the service is not
  // ready yet.
  virtual void PerformOCR(
      const SkBitmap& image,
      base::OnceCallback<void(const ui::AXTreeUpdate& tree_update)> callback);
#endif  // BUILDFLAG(IS_CHROMEOS)

  // Sets the OCR to light or normal mode.
  virtual void SetOCRLightMode(bool enabled);

  // Tells if OCR is busy (has another connected client) or not.
  virtual void IsOCRBusy(mojom::ScreenAIAnnotator::IsOCRBusyCallback callback);

  // Ensures all posted tasks are completed in tests.
  virtual void FlushForTesting() {}

  // Disconnects from ScreenAI service. This can also be used to simulate idle
  // timeout or service shutdown/crash for testing.
  void DisconnectAnnotator();

  // Sets the callback for the disconnection of `screen_ai_annotator_`. Can be
  // called on any sequence. The callback will be triggered from the UI thread,
  // and it's the responsibility of the client to execute it on the right
  // thread.
  void SetDisconnectedCallback(OcrDisconnectedCallback callback);

  // Returns the maximum dimension for which images are processed without
  // downsampling. This value is not expected to change after initialization of
  // the service and is expected to be non-zero. Returns 0 in the callback if
  // the service is not ready yet.
  void GetMaxImageDimension(base::OnceCallback<void(uint32_t)> callback);

 protected:
  // `handler` can be null, see `CreateWithStatusCallback()`.
  explicit OpticalCharacterRecognizer(OcrServiceHandler* handler,
                                      mojom::OcrClientType client_type);
  virtual ~OpticalCharacterRecognizer();

  // OCR Service is ready to use. The value is set after initialization has
  // finished successfully or with failure. It is set on the UI thread, and
  // atomic because clients on other sequences read it.
  std::atomic<std::optional<bool>> ready_;

 private:
  friend class base::RefCountedDeleteOnSequence<OpticalCharacterRecognizer>;
  friend class base::DeleteHelper<OpticalCharacterRecognizer>;
  template <typename T, typename... Args>
  friend scoped_refptr<T> base::MakeRefCounted(Args&&... args);

  void Initialize(base::OnceCallback<void(bool)> status_callback);

  // `status_callback` will receive a copy of `successful`.
  void OnOCRInitializationCallback(
      base::OnceCallback<void(bool)> status_callback,
      bool successful);

  void OnOcrDisconnected();

  // Called when `handler_` shuts down, which happens when its browser context
  // is destroyed.
  void OnHandlerShutdown();

  // The handler that gives access to the OCR service. Not owned: it is a
  // keyed service of its browser context. It is cleared when the handler
  // shuts down, so it never points to a destroyed handler. Null also if no
  // handler was given.
  raw_ptr<OcrServiceHandler> handler_;

  mojom::OcrClientType client_type_;

  // Called when the `screen_ai_annotator_` is disconnected.
  OcrDisconnectedCallback ocr_disconnected_callback_;

  // For calls from another sequence, this object keeps a pointer to the task
  // scheduler of the other sequence to return the result.
  // Each `OpticalCharacterRecognizer` object can be used for at most one other
  // sequence.
  std::unique_ptr<base::SequenceBound<SequenceBoundReceiver>>
      sequence_bound_receiver_;

  std::unique_ptr<mojo::Remote<mojom::ScreenAIAnnotator>> screen_ai_annotator_;

  // Keeps `OnHandlerShutdown()` registered in `handler_`.
  base::CallbackListSubscription handler_shutdown_subscription_;

  SEQUENCE_CHECKER(sequence_checker_);
  base::WeakPtrFactory<OpticalCharacterRecognizer> weak_ptr_factory_{this};
};

}  // namespace screen_ai

#endif  // CHROME_BROWSER_SCREEN_AI_PUBLIC_OPTICAL_CHARACTER_RECOGNIZER_H_
