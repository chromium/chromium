// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SAFE_BROWSING_TELEMETRY_ANDROID_ANDROID_TELEMETRY_SERVICE_FACTORY_H_
#define CHROME_BROWSER_SAFE_BROWSING_TELEMETRY_ANDROID_ANDROID_TELEMETRY_SERVICE_FACTORY_H_

#include <memory>

#include "base/no_destructor.h"
#include "chrome/browser/profiles/profile_keyed_service_factory.h"

class KeyedService;
class Profile;

namespace content {
class BrowserContext;
}

namespace safe_browsing {

class AndroidTelemetryService;

// Singleton that owns `AndroidTelemetryService` objects, one for each active
// regular `Profile`. It listens to profile destroy events and destroys its
// associated service. It returns `nullptr` for off-the-record and non-regular
// profiles.
class AndroidTelemetryServiceFactory : public ProfileKeyedServiceFactory {
 public:
  // Creates the service if it doesn't exist already for the given `profile`.
  // If the service already exists, returns its pointer.
  static AndroidTelemetryService* GetForProfile(Profile* profile);

  // Returns the singleton instance of the factory.
  static AndroidTelemetryServiceFactory* GetInstance();

  AndroidTelemetryServiceFactory(const AndroidTelemetryServiceFactory&) =
      delete;
  AndroidTelemetryServiceFactory& operator=(
      const AndroidTelemetryServiceFactory&) = delete;

 private:
  friend base::NoDestructor<AndroidTelemetryServiceFactory>;

  AndroidTelemetryServiceFactory();
  ~AndroidTelemetryServiceFactory() override;

  // BrowserContextKeyedServiceFactory:
  std::unique_ptr<KeyedService> BuildServiceInstanceForBrowserContext(
      content::BrowserContext* context) const override;
  bool ServiceIsCreatedWithBrowserContext() const override;
};

}  // namespace safe_browsing

#endif  // CHROME_BROWSER_SAFE_BROWSING_TELEMETRY_ANDROID_ANDROID_TELEMETRY_SERVICE_FACTORY_H_
