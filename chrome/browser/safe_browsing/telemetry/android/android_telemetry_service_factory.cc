// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/safe_browsing/telemetry/android/android_telemetry_service_factory.h"

#include <memory>

#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_selections.h"
#include "chrome/browser/safe_browsing/navigation_observer/safe_browsing_navigation_observer_manager_factory.h"
#include "chrome/browser/safe_browsing/ping_manager/chrome_ping_manager_factory.h"
#include "chrome/browser/safe_browsing/telemetry/android/android_telemetry_service.h"
#include "content/public/browser/browser_context.h"

namespace safe_browsing {

AndroidTelemetryServiceFactory::~AndroidTelemetryServiceFactory() = default;

// static
AndroidTelemetryService* AndroidTelemetryServiceFactory::GetForProfile(
    Profile* profile) {
  return static_cast<AndroidTelemetryService*>(
      GetInstance()->GetServiceForBrowserContext(profile, /*create=*/true));
}

// static
AndroidTelemetryServiceFactory* AndroidTelemetryServiceFactory::GetInstance() {
  static base::NoDestructor<AndroidTelemetryServiceFactory> instance;
  return instance.get();
}

AndroidTelemetryServiceFactory::AndroidTelemetryServiceFactory()
    : ProfileKeyedServiceFactory("AndroidTelemetryService",
                                 ProfileSelections::BuildForRegularProfile()) {
  DependsOn(ChromePingManagerFactory::GetInstance());
  DependsOn(SafeBrowsingNavigationObserverManagerFactory::GetInstance());
  // `AndroidTelemetryService` also uses
  // `SimpleDownloadManagerCoordinatorFactory`, but no `DependsOn()` is declared
  // because it is a `SimpleKeyedServiceFactory` registered with
  // `SimpleDependencyManager`, not a `BrowserContextKeyedServiceFactory`.
}

std::unique_ptr<KeyedService>
AndroidTelemetryServiceFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  if (!g_browser_process || !g_browser_process->safe_browsing_service()) {
    return nullptr;
  }
  return std::make_unique<AndroidTelemetryService>(
      Profile::FromBrowserContext(context));
}

bool AndroidTelemetryServiceFactory::ServiceIsCreatedWithBrowserContext()
    const {
  // Create a telemetry service instance at profile creation so that it can
  // register as an observer for download creation events.
  return true;
}

}  // namespace safe_browsing
