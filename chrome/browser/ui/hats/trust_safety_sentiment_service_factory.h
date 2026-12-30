// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_HATS_TRUST_SAFETY_SENTIMENT_SERVICE_FACTORY_H_
#define CHROME_BROWSER_UI_HATS_TRUST_SAFETY_SENTIMENT_SERVICE_FACTORY_H_

#include <memory>

#include "chrome/browser/profiles/profile_keyed_service_factory.h"

class Profile;
class TrustSafetySentimentService;

namespace base {
template <typename T>
class NoDestructor;
}

class TrustSafetySentimentServiceFactory : public ProfileKeyedServiceFactory {
 public:
  static TrustSafetySentimentServiceFactory* GetInstance();
  static void ShutDownForTesting(content::BrowserContext* context);
  static TrustSafetySentimentService* GetForProfile(Profile* profile);

 private:
  friend base::NoDestructor<TrustSafetySentimentServiceFactory>;

  TrustSafetySentimentServiceFactory();
  ~TrustSafetySentimentServiceFactory() override = default;

  // BrowserContextKeyedServiceFactory:
  std::unique_ptr<KeyedService> BuildServiceInstanceForBrowserContext(
      content::BrowserContext* context) const override;
};

#endif  // CHROME_BROWSER_UI_HATS_TRUST_SAFETY_SENTIMENT_SERVICE_FACTORY_H_
