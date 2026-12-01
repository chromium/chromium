// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/screen_ai/main_content_extraction_service_handler_factory.h"

#include <memory>

#include "base/no_destructor.h"
#include "base/types/pass_key.h"
#include "chrome/browser/profiles/profile_selections.h"
#include "chrome/browser/screen_ai/main_content_extraction_service_handler.h"
#include "chrome/browser/screen_ai/screen_ai_library_provider_impl.h"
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
    : ProfileKeyedServiceFactory(
          "MainContentExtractionServiceHandler",
          ProfileSelections::Builder()
              .WithRegular(ProfileSelection::kOwnInstance)
              // TODO(crbug.com/40257657): Check if this service is needed in
              // Guest mode.
              .WithGuest(ProfileSelection::kOwnInstance)
              // TODO(crbug.com/41488885): Check if this service is needed for
              // Ash Internals.
              .WithAshInternals(ProfileSelection::kOwnInstance)
              .Build()) {}

MainContentExtractionServiceHandlerFactory::
    ~MainContentExtractionServiceHandlerFactory() = default;

std::unique_ptr<KeyedService> MainContentExtractionServiceHandlerFactory::
    BuildServiceInstanceForBrowserContext(
        content::BrowserContext* context) const {
  return std::make_unique<MainContentExtractionServiceHandler>(
      base::PassKey<MainContentExtractionServiceHandlerFactory>(),
      ScreenAILibraryProviderImpl::GetForBrowserContext(context));
}

// static
void MainContentExtractionServiceHandlerFactory::EnsureFactoryBuilt() {
  GetInstance();
}

}  // namespace screen_ai
