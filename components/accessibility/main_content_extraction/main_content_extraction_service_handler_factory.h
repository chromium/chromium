// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ACCESSIBILITY_MAIN_CONTENT_EXTRACTION_MAIN_CONTENT_EXTRACTION_SERVICE_HANDLER_FACTORY_H_
#define COMPONENTS_ACCESSIBILITY_MAIN_CONTENT_EXTRACTION_MAIN_CONTENT_EXTRACTION_SERVICE_HANDLER_FACTORY_H_

#include <memory>

#include "base/no_destructor.h"
#include "components/keyed_service/content/browser_context_keyed_service_factory.h"

class KeyedService;

namespace content {
class BrowserContext;
}

namespace screen_ai {

class MainContentExtractionServiceHandler;

// Factory to get or create an instance of
// `MainContentExtractionServiceHandler` for a `BrowserContext`.
class MainContentExtractionServiceHandlerFactory
    : public BrowserContextKeyedServiceFactory {
 public:
  // Returns the handler of `context`, and creates it if needed. Returns null
  // if `context` is null or if its profile has no handler, like the System
  // profile.
  static MainContentExtractionServiceHandler* GetForBrowserContext(
      content::BrowserContext* context);

  static void EnsureFactoryBuilt();

 private:
  friend class base::NoDestructor<MainContentExtractionServiceHandlerFactory>;
  static MainContentExtractionServiceHandlerFactory* GetInstance();

  MainContentExtractionServiceHandlerFactory();
  ~MainContentExtractionServiceHandlerFactory() override;

  // BrowserContextKeyedServiceFactory:
  content::BrowserContext* GetBrowserContextToUse(
      content::BrowserContext* context) const override;
  std::unique_ptr<KeyedService> BuildServiceInstanceForBrowserContext(
      content::BrowserContext* context) const override;
};

}  // namespace screen_ai

#endif  // COMPONENTS_ACCESSIBILITY_MAIN_CONTENT_EXTRACTION_MAIN_CONTENT_EXTRACTION_SERVICE_HANDLER_FACTORY_H_
