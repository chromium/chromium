// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/screen_ai/public/optical_character_recognizer.h"

#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/not_fatal_until.h"
#include "base/sequence_checker.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "components/accessibility/ocr/ocr_service_handler.h"
#include "content/public/browser/browser_thread.h"

namespace {

class SequenceBoundReceiver {
 public:
  SequenceBoundReceiver() = default;
  ~SequenceBoundReceiver() = default;

  void OnReceivedOCR(
      base::OnceCallback<void(screen_ai::mojom::VisualAnnotationPtr)> callback,
      screen_ai::mojom::VisualAnnotationPtr visual_annotation) {
    std::move(callback).Run(std::move(visual_annotation));
  }
};

void RunCallback(base::OnceCallback<void(bool)> callback, bool result) {
  if (callback.is_null()) {
    return;
  }
  std::move(callback).Run(result);
}

}  // namespace

namespace screen_ai {

// static
scoped_refptr<screen_ai::OpticalCharacterRecognizer>
OpticalCharacterRecognizer::Create(OcrServiceHandler* handler,
                                   mojom::OcrClientType client_type) {
  return CreateWithStatusCallback(handler, client_type,
                                  base::NullCallbackAs<void(bool)>());
}

// static
scoped_refptr<screen_ai::OpticalCharacterRecognizer>
OpticalCharacterRecognizer::CreateWithStatusCallback(
    OcrServiceHandler* handler,
    mojom::OcrClientType client_type,
    base::OnceCallback<void(bool)> status_callback) {
  auto ocr = base::MakeRefCounted<screen_ai::OpticalCharacterRecognizer>(
      handler, client_type);
  // Post a task to initialize the OCR asynchronously, so that `status_callback`
  // can be called only after `ocr` is created and returned.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&OpticalCharacterRecognizer::Initialize, ocr,
                                std::move(status_callback)));
  return ocr;
}

OpticalCharacterRecognizer::OpticalCharacterRecognizer(
    OcrServiceHandler* handler,
    mojom::OcrClientType client_type)
    : RefCountedDeleteOnSequence<OpticalCharacterRecognizer>(
          content::GetUIThreadTaskRunner()),
      handler_(handler),
      client_type_(client_type) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  if (handler_) {
    // `Unretained` is safe: the subscription is a member, so the handler
    // cannot run the callback after this object is destroyed.
    handler_shutdown_subscription_ = handler_->AddShutdownCallback(
        base::BindOnce(&OpticalCharacterRecognizer::OnHandlerShutdown,
                       base::Unretained(this)));
  }
}

void OpticalCharacterRecognizer::Initialize(
    base::OnceCallback<void(bool)> status_callback) {
  // There is no handler when it was never given, like for the Top Chrome
  // WebUI profile, or when it has already shut down.
  if (!handler_) {
    ready_ = false;
    RunCallback(std::move(status_callback), false);
    return;
  }

  // Trigger service initialization to get a feedback when it's ready.
  scoped_refptr<OpticalCharacterRecognizer> ref_ptr(this);
  handler_->GetServiceStateAsync(
      base::BindOnce(&OpticalCharacterRecognizer::OnOCRInitializationCallback,
                     ref_ptr, std::move(status_callback)));
}

void OpticalCharacterRecognizer::OnOCRInitializationCallback(
    base::OnceCallback<void(bool)> status_callback,
    bool successful) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // If the handler has already shut down, stop here.
  if (!handler_) {
    ready_ = false;
  } else {
    // This should be called only once.
    CHECK(!is_ready(), base::NotFatalUntil::M163);
    ready_ = successful;
  }

  RunCallback(std::move(status_callback), is_ready());
}

void OpticalCharacterRecognizer::OnOcrDisconnected() {
  screen_ai_annotator_.reset();
  // Triggers the on disconnection callback if set.
  if (!ocr_disconnected_callback_.is_null()) {
    ocr_disconnected_callback_.Run();
  }
}

void OpticalCharacterRecognizer::MaybeConnectToOcrService() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Without a handler there is no service to connect to. Such a recognizer is
  // never ready, and every request checks that first.
  if (!handler_) {
    CHECK(!is_ready());
    return;
  }
  if (is_connected()) {
    return;
  }

  if (!screen_ai_annotator_) {
    screen_ai_annotator_ =
        std::make_unique<mojo::Remote<mojom::ScreenAIAnnotator>>();
  }
  handler_->BindService(screen_ai_annotator_->BindNewPipeAndPassReceiver());
  (*screen_ai_annotator_)->SetClientType(client_type_);
  screen_ai_annotator_->set_disconnect_handler(
      base::BindOnce(&OpticalCharacterRecognizer::OnOcrDisconnected,
                     weak_ptr_factory_.GetWeakPtr()));
}

void OpticalCharacterRecognizer::OnHandlerShutdown() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Resetting the remote drops the requests that wait for an answer, and one
  // of them can hold the last reference to this object. So take the remote
  // out first, and reset it only at the end, when nothing here uses this
  // object any more.
  std::unique_ptr<mojo::Remote<mojom::ScreenAIAnnotator>> annotator =
      std::move(screen_ai_annotator_);
  handler_ = nullptr;
  ready_ = false;
  annotator.reset();
}

OpticalCharacterRecognizer::~OpticalCharacterRecognizer() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void OpticalCharacterRecognizer::PerformOCR(
    const ::SkBitmap& image,
    base::OnceCallback<void(screen_ai::mojom::VisualAnnotationPtr)> callback) {
  if (!is_ready()) {
    VLOG(0)
        << "PerformOCR called before the service is ready, returning empty.";
    std::move(callback).Run(mojom::VisualAnnotation::New());
    return;
  }

  if (::content::BrowserThread::CurrentlyOn(content::BrowserThread::UI)) {
    MaybeConnectToOcrService();
    (*screen_ai_annotator_)
        ->PerformOcrAndReturnAnnotation(image, std::move(callback));
    return;
  }

  // This function can be called on a different sequence, but only on one
  // sequence other than the UI thread.
  if (!sequence_bound_receiver_) {
    sequence_bound_receiver_ =
        std::make_unique<base::SequenceBound<SequenceBoundReceiver>>(
            base::SequencedTaskRunner::GetCurrentDefault());
  }

  scoped_refptr<OpticalCharacterRecognizer> ref_ptr(this);
  content::GetUIThreadTaskRunner()->PostTask(
      FROM_HERE,
      base::BindOnce(base::BindOnce(
          [](scoped_refptr<OpticalCharacterRecognizer> ocr,
             const SkBitmap& image,
             base::OnceCallback<void(mojom::VisualAnnotationPtr)> callback) {
            // The handler can shut down between the check on the calling
            // sequence and this task.
            if (!ocr->is_ready()) {
              std::move(callback).Run(mojom::VisualAnnotation::New());
              return;
            }
            ocr->MaybeConnectToOcrService();
            (*ocr->screen_ai_annotator_)
                ->PerformOcrAndReturnAnnotation(image, std::move(callback));
          },
          ref_ptr, std::move(image),
          base::BindOnce(
              [](scoped_refptr<OpticalCharacterRecognizer> ocr,
                 base::OnceCallback<void(mojom::VisualAnnotationPtr)> callback,
                 screen_ai::mojom::VisualAnnotationPtr visual_annotation) {
                ocr->sequence_bound_receiver_
                    ->AsyncCall(&SequenceBoundReceiver::OnReceivedOCR)
                    .WithArgs(std::move(callback),
                              std::move(visual_annotation));
              },
              ref_ptr, std::move(callback)))));
}

#if BUILDFLAG(IS_CHROMEOS)
void OpticalCharacterRecognizer::PerformOCR(
    const SkBitmap& image,
    base::OnceCallback<void(const ui::AXTreeUpdate&)> callback) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);

  if (!is_ready()) {
    VLOG(0)
        << "PerformOCR called before the service is ready, returning empty.";
    std::move(callback).Run(ui::AXTreeUpdate());
    return;
  }

  MaybeConnectToOcrService();
  (*screen_ai_annotator_)
      ->PerformOcrAndReturnAXTreeUpdate(image, std::move(callback));
}
#endif  // BUILDFLAG(IS_CHROMEOS)

void OpticalCharacterRecognizer::SetOCRLightMode(bool enabled) {
  // This should be executed in UI thread only. Re-post this request to UI
  // thread if it's called from the other threads.
  if (!::content::BrowserThread::CurrentlyOn(content::BrowserThread::UI)) {
    content::GetUIThreadTaskRunner()->PostTask(
        FROM_HERE, base::BindOnce(&OpticalCharacterRecognizer::SetOCRLightMode,
                                  base::WrapRefCounted(this), enabled));
    return;
  }

  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  if (!is_ready()) {
    return;
  }

  MaybeConnectToOcrService();
  (*screen_ai_annotator_)->SetOCRLightMode(enabled);
}

void OpticalCharacterRecognizer::IsOCRBusy(
    mojom::ScreenAIAnnotator::IsOCRBusyCallback callback) {
  // This should be executed in UI thread only. Re-post this request to UI
  // thread if it's called from the other threads.
  if (!::content::BrowserThread::CurrentlyOn(content::BrowserThread::UI)) {
    content::GetUIThreadTaskRunner()->PostTask(
        FROM_HERE,
        base::BindOnce(&OpticalCharacterRecognizer::IsOCRBusy,
                       base::WrapRefCounted(this), std::move(callback)));
    return;
  }

  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  if (!is_ready()) {
    std::move(callback).Run(false);
    return;
  }

  MaybeConnectToOcrService();
  (*screen_ai_annotator_)->IsOCRBusy(std::move(callback));
}

void OpticalCharacterRecognizer::DisconnectAnnotator() {
  // This should be executed in UI thread only. Re-post this request to UI
  // thread if it's called from the other threads.
  if (!::content::BrowserThread::CurrentlyOn(content::BrowserThread::UI)) {
    content::GetUIThreadTaskRunner()->PostTask(
        FROM_HERE,
        base::BindOnce(&OpticalCharacterRecognizer::DisconnectAnnotator,
                       base::WrapRefCounted(this)));
    return;
  }

  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  if (screen_ai_annotator_) {
    screen_ai_annotator_->reset();
  }
}

void OpticalCharacterRecognizer::SetDisconnectedCallback(
    OcrDisconnectedCallback callback) {
  // This should be executed in UI thread only. Re-post this request to UI
  // thread if it's called from the other threads.
  if (!::content::BrowserThread::CurrentlyOn(content::BrowserThread::UI)) {
    content::GetUIThreadTaskRunner()->PostTask(
        FROM_HERE,
        base::BindOnce(&OpticalCharacterRecognizer::SetDisconnectedCallback,
                       base::WrapRefCounted(this), std::move(callback)));
    return;
  }

  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  ocr_disconnected_callback_ = std::move(callback);
}

void OpticalCharacterRecognizer::GetMaxImageDimension(
    base::OnceCallback<void(uint32_t)> callback) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  if (!is_ready()) {
    std::move(callback).Run(0);
    return;
  }

  MaybeConnectToOcrService();
  (*screen_ai_annotator_)->GetMaxImageDimension(std::move(callback));
}

}  // namespace screen_ai
