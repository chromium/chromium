// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_INITIAL_WEBUI_INITIAL_WEBUI_METRICS_SERVICE_FACTORY_H_
#define CHROME_BROWSER_UI_INITIAL_WEBUI_INITIAL_WEBUI_METRICS_SERVICE_FACTORY_H_

#include "base/no_destructor.h"
#include "chrome/browser/profiles/profile_keyed_service_factory.h"

class InitialWebUIMetricsService;
class Profile;

// The factory is a singleton that owns all InitialWebUIMetricsService and
// associates them with Profiles. It cleans up the associated
// InitialWebUIMetricsService when the corresponding Profile is destroyed.
class InitialWebUIMetricsServiceFactory : public ProfileKeyedServiceFactory {
 public:
  // Returns the instance of InitialWebUIMetricsService associated with this
  // profile (creating one if none exists).
  // This should return non-nullptr for all kinds of profile as this service is
  // needed for reporting metrics in any conditions.
  static InitialWebUIMetricsService* GetForProfile(Profile* profile);

  // Returns the instance of InitialWebUIMetricsServiceFactory.
  static InitialWebUIMetricsServiceFactory* GetInstance();

  InitialWebUIMetricsServiceFactory(const InitialWebUIMetricsServiceFactory&) =
      delete;
  InitialWebUIMetricsServiceFactory& operator=(
      const InitialWebUIMetricsServiceFactory&) = delete;

 private:
  friend base::NoDestructor<InitialWebUIMetricsServiceFactory>;

  InitialWebUIMetricsServiceFactory();
  ~InitialWebUIMetricsServiceFactory() override;

  // BrowserContextKeyedServiceFactory:
  std::unique_ptr<KeyedService> BuildServiceInstanceForBrowserContext(
      content::BrowserContext* context) const override;
};

#endif  // CHROME_BROWSER_UI_INITIAL_WEBUI_INITIAL_WEBUI_METRICS_SERVICE_FACTORY_H_
