// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ACCESSIBILITY_OCR_OCR_SERVICE_HANDLER_H_
#define COMPONENTS_ACCESSIBILITY_OCR_OCR_SERVICE_HANDLER_H_

#include <string>

#include "base/callback_list.h"
#include "base/containers/flat_map.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/functional/callback_forward.h"
#include "base/types/pass_key.h"
#include "components/accessibility/screen_ai/screen_ai_service_handler_base.h"
#include "mojo/public/cpp/bindings/generic_pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/screen_ai/public/mojom/screen_ai_service.mojom.h"

namespace screen_ai {

class OcrServiceHandlerFactory;

// Starts the OCR service when it is needed and connects its clients to it.
// There is one instance per browser context, see `OcrServiceHandlerFactory`.
class OcrServiceHandler : public ScreenAIServiceHandlerBase {
 public:
  // Only `OcrServiceHandlerFactory` can create a handler. This keeps one
  // handler per browser context, and nothing else can choose the library that
  // the service loads before the sandbox is set up. `library_provider` must
  // not be null and must outlive this object.
  OcrServiceHandler(base::PassKey<OcrServiceHandlerFactory>,
                    ScreenAILibraryProvider* library_provider);
  OcrServiceHandler(const OcrServiceHandler&) = delete;
  OcrServiceHandler& operator=(const OcrServiceHandler&) = delete;
  ~OcrServiceHandler() override;

  // Must not be called after `Shutdown()`.
  void BindService(mojo::PendingReceiver<mojom::ScreenAIAnnotator> receiver);

  // Registers `callback` to run when this handler shuts down, which happens
  // when its browser context is destroyed. From then on the caller must not
  // use the handler. If the handler has already shut down, `callback` runs
  // before this function returns. The callback stays registered as long as
  // the returned subscription lives.
  [[nodiscard]] base::CallbackListSubscription AddShutdownCallback(
      base::OnceClosure callback);

  // KeyedService:
  void Shutdown() override;

 private:
  // ScreenAIServiceHandlerBase:
  std::string GetServiceName() const override;
  base::FilePath GetFilesListFileName() const override;
  bool IsConnectionBound() const override;
  bool IsServiceEnabled() const override;
  mojo::GenericPendingReceiver BindConnection() override;
  void ResetConnection() override;
  void InitializeService(const base::FilePath& library_binary_path,
                         base::flat_map<base::FilePath, base::File> model_files,
                         mojo::GenericPendingReceiver service_receiver,
                         base::OnceCallback<void(bool)> callback) override;

  mojo::Remote<mojom::OCRService> service_;

  base::OnceClosureList shutdown_callbacks_;

  // True from the start of `Shutdown()`.
  bool has_shut_down_ = false;
};

}  // namespace screen_ai

#endif  // COMPONENTS_ACCESSIBILITY_OCR_OCR_SERVICE_HANDLER_H_
