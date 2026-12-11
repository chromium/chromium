// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/accessibility/main_content_extraction/main_content_extraction_service_handler.h"

#include <utility>

#include "base/check.h"
#include "base/functional/callback.h"
#include "ui/accessibility/accessibility_features.h"

namespace {
// The name of the file that contains the list of files that are downloaded with
// the component and are required to initialize the library.
const base::FilePath::CharType kMainContentExtractionFilesList[] =
    FILE_PATH_LITERAL("files_list_main_content_extraction.txt");
}  // namespace

namespace screen_ai {

MainContentExtractionServiceHandler::MainContentExtractionServiceHandler(
    base::PassKey<MainContentExtractionServiceHandlerFactory>,
    ScreenAILibraryProvider* library_provider)
    : ScreenAIServiceHandlerBase(library_provider) {}
MainContentExtractionServiceHandler::~MainContentExtractionServiceHandler() =
    default;

std::string MainContentExtractionServiceHandler::GetServiceName() const {
  return "MainContentExtraction";
}

base::FilePath MainContentExtractionServiceHandler::GetFilesListFileName()
    const {
  return base::FilePath(kMainContentExtractionFilesList);
}

bool MainContentExtractionServiceHandler::IsConnectionBound() const {
  return service_.is_bound();
}
bool MainContentExtractionServiceHandler::IsServiceEnabled() const {
  return features::IsScreenAIMainContentExtractionEnabled();
}
mojo::GenericPendingReceiver
MainContentExtractionServiceHandler::BindConnection() {
  mojo::PendingReceiver<mojom::MainContentExtractionService> receiver =
      service_.BindNewPipeAndPassReceiver();
  service_.reset_on_disconnect();
  return receiver;
}
void MainContentExtractionServiceHandler::ResetConnection() {
  service_.reset();
}
void MainContentExtractionServiceHandler::BindService(
    mojo::PendingReceiver<mojom::Screen2xMainContentExtractor> receiver) {
  InitializeServiceIfNeeded();

  if (service_.is_bound()) {
    service_->BindMainContentExtractor(std::move(receiver));
  }
}

void MainContentExtractionServiceHandler::InitializeService(
    const base::FilePath& library_binary_path,
    base::flat_map<base::FilePath, base::File> model_files,
    mojo::GenericPendingReceiver service_receiver,
    base::OnceCallback<void(bool)> callback) {
  CHECK(features::IsScreenAIMainContentExtractionEnabled());
  screen_ai_service_factory()->InitializeMainContentExtraction(
      library_binary_path, std::move(model_files),
      service_receiver.As<mojom::MainContentExtractionService>(),
      std::move(callback));
}

}  // namespace screen_ai
