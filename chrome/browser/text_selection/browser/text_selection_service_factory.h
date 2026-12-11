// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TEXT_SELECTION_BROWSER_TEXT_SELECTION_SERVICE_FACTORY_H_
#define CHROME_BROWSER_TEXT_SELECTION_BROWSER_TEXT_SELECTION_SERVICE_FACTORY_H_

#include <memory>

#include "base/no_destructor.h"
#include "chrome/browser/profiles/profile_keyed_service_factory.h"

class Profile;

namespace text_selection {

class TextSelectionService;

class TextSelectionServiceFactory : public ProfileKeyedServiceFactory {
 public:
  static TextSelectionService* GetForProfile(Profile* profile);
  static TextSelectionServiceFactory* GetInstance();

  TextSelectionServiceFactory(const TextSelectionServiceFactory&) = delete;
  TextSelectionServiceFactory& operator=(const TextSelectionServiceFactory&) =
      delete;

 private:
  friend base::NoDestructor<TextSelectionServiceFactory>;

  TextSelectionServiceFactory();
  ~TextSelectionServiceFactory() override;

  // BrowserContextKeyedServiceFactory:
  std::unique_ptr<KeyedService> BuildServiceInstanceForBrowserContext(
      content::BrowserContext* context) const override;
};

}  // namespace text_selection

#endif  // CHROME_BROWSER_TEXT_SELECTION_BROWSER_TEXT_SELECTION_SERVICE_FACTORY_H_
