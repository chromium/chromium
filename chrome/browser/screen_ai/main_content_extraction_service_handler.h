// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SCREEN_AI_MAIN_CONTENT_EXTRACTION_SERVICE_HANDLER_H_
#define CHROME_BROWSER_SCREEN_AI_MAIN_CONTENT_EXTRACTION_SERVICE_HANDLER_H_

#include <optional>
#include <set>

#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/types/pass_key.h"
#include "chrome/browser/screen_ai/screen_ai_service_handler_base.h"
#include "components/keyed_service/core/keyed_service.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/screen_ai/public/mojom/screen_ai_service.mojom.h"

namespace screen_ai {

class MainContentExtractionServiceHandlerFactory;

// Starts the main content extraction service when it is needed and connects
// its clients to it. There is one instance per profile, see
// `MainContentExtractionServiceHandlerFactory`.
class MainContentExtractionServiceHandler : public ScreenAIServiceHandlerBase,
                                            public KeyedService {
 public:
  // Only `MainContentExtractionServiceHandlerFactory` can create a handler.
  // This keeps one handler per profile, and nothing else can choose the
  // library that the service loads before the sandbox is set up.
  // `library_provider` must not be null and must outlive this object.
  MainContentExtractionServiceHandler(
      base::PassKey<MainContentExtractionServiceHandlerFactory>,
      ScreenAILibraryProvider* library_provider);
  MainContentExtractionServiceHandler(
      const MainContentExtractionServiceHandler&) = delete;
  MainContentExtractionServiceHandler& operator=(
      const MainContentExtractionServiceHandler&) = delete;
  ~MainContentExtractionServiceHandler() override;

  void BindService(
      mojo::PendingReceiver<mojom::Screen2xMainContentExtractor> receiver);

 private:
  void LoadModelFilesAndInitialize(const base::FilePath& library_binary_path,
                                   base::TimeTicks request_start_time) override;

  std::string GetServiceName() const override;
  bool IsConnectionBound() const override;
  bool IsServiceEnabled() const override;
  void ResetConnection() override;

  void InitializeService(
      base::TimeTicks request_start_time,
      mojo::PendingReceiver<mojom::MainContentExtractionService> receiver,
      std::unique_ptr<ComponentFiles> model_files);

  mojo::Remote<mojom::MainContentExtractionService> service_;

  base::WeakPtrFactory<MainContentExtractionServiceHandler> weak_ptr_factory_{
      this};
};

}  // namespace screen_ai

#endif  // CHROME_BROWSER_SCREEN_AI_MAIN_CONTENT_EXTRACTION_SERVICE_HANDLER_H_
