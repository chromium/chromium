// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/accessibility/ocr/ocr_service_handler.h"

#include <utility>

#include "base/check.h"
#include "base/functional/callback.h"
#include "ui/accessibility/accessibility_features.h"

namespace {
// The name of the file that contains the list of files that are downloaded with
// the component and are required to initialize the library.
const base::FilePath::CharType kOcrFilesList[] =
    FILE_PATH_LITERAL("files_list_ocr.txt");
}  // namespace

namespace screen_ai {

OcrServiceHandler::OcrServiceHandler(base::PassKey<OcrServiceHandlerFactory>,
                                     ScreenAILibraryProvider* library_provider)
    : ScreenAIServiceHandlerBase(library_provider) {}
OcrServiceHandler::~OcrServiceHandler() = default;

std::string OcrServiceHandler::GetServiceName() const {
  return "OCR";
}

base::FilePath OcrServiceHandler::GetFilesListFileName() const {
  return base::FilePath(kOcrFilesList);
}

bool OcrServiceHandler::IsConnectionBound() const {
  return service_.is_bound();
}
bool OcrServiceHandler::IsServiceEnabled() const {
  return features::IsScreenAIOCREnabled();
}
mojo::GenericPendingReceiver OcrServiceHandler::BindConnection() {
  mojo::PendingReceiver<mojom::OCRService> receiver =
      service_.BindNewPipeAndPassReceiver();
  service_.reset_on_disconnect();
  return receiver;
}
void OcrServiceHandler::ResetConnection() {
  service_.reset();
}

void OcrServiceHandler::BindService(
    mojo::PendingReceiver<mojom::ScreenAIAnnotator> receiver) {
  CHECK(!has_shut_down_);
  InitializeServiceIfNeeded();

  if (service_.is_bound()) {
    service_->BindAnnotator(std::move(receiver));
  }
}

base::CallbackListSubscription OcrServiceHandler::AddShutdownCallback(
    base::OnceClosure callback) {
  if (has_shut_down_) {
    std::move(callback).Run();
    return {};
  }
  return shutdown_callbacks_.Add(std::move(callback));
}

void OcrServiceHandler::Shutdown() {
  has_shut_down_ = true;
  shutdown_callbacks_.Notify();
}

void OcrServiceHandler::InitializeService(
    const base::FilePath& library_binary_path,
    base::flat_map<base::FilePath, base::File> model_files,
    mojo::GenericPendingReceiver service_receiver,
    base::OnceCallback<void(bool)> callback) {
  CHECK(features::IsScreenAIOCREnabled());
  screen_ai_service_factory()->InitializeOCR(
      library_binary_path, std::move(model_files),
      service_receiver.As<mojom::OCRService>(), std::move(callback));
}

}  // namespace screen_ai
