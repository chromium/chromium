// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/accessibility/main_content_extraction/main_content_extraction_service_handler_factory.h"

#include <memory>

#include "base/no_destructor.h"
#include "base/types/pass_key.h"
#include "components/accessibility/main_content_extraction/main_content_extraction_service_handler.h"
#include "components/accessibility/screen_ai/screen_ai_library_provider.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "content/public/browser/browser_context.h"

namespace screen_ai {

// static
MainContentExtractionServiceHandler*
MainContentExtractionServiceHandlerFactory::GetForBrowserContext(
    content::BrowserContext* context) {
  if (!context) {
    return nullptr;
  }
  return static_cast<MainContentExtractionServiceHandler*>(
      GetInstance()->GetServiceForBrowserContext(context, /*create=*/true));
}

// static
MainContentExtractionServiceHandlerFactory*
MainContentExtractionServiceHandlerFactory::GetInstance() {
  static base::NoDestructor<MainContentExtractionServiceHandlerFactory>
      instance;
  return instance.get();
}

MainContentExtractionServiceHandlerFactory::
    MainContentExtractionServiceHandlerFactory()
    : BrowserContextKeyedServiceFactory(
          "MainContentExtractionServiceHandler",
          BrowserContextDependencyManager::GetInstance()) {}

MainContentExtractionServiceHandlerFactory::
    ~MainContentExtractionServiceHandlerFactory() = default;

content::BrowserContext*
MainContentExtractionServiceHandlerFactory::GetBrowserContextToUse(
    content::BrowserContext* context) const {
  // Each browser context that has a library provider has its own handler, also
  // an off-the-record one. A browser context without a provider has none.
  return GetLibraryProviderForBrowserContext(context) ? context : nullptr;
}

std::unique_ptr<KeyedService> MainContentExtractionServiceHandlerFactory::
    BuildServiceInstanceForBrowserContext(
        content::BrowserContext* context) const {
  return std::make_unique<MainContentExtractionServiceHandler>(
      base::PassKey<MainContentExtractionServiceHandlerFactory>(),
      GetLibraryProviderForBrowserContext(context));
}

// static
void MainContentExtractionServiceHandlerFactory::EnsureFactoryBuilt() {
  GetInstance();
}

}  // namespace screen_ai
