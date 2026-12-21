// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/initial_webui/initial_webui_metrics_service_factory.h"

#include "base/types/pass_key.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/initial_webui/initial_webui_metrics_service.h"

// static
InitialWebUIMetricsService* InitialWebUIMetricsServiceFactory::GetForProfile(
    Profile* profile) {
  if (!profile || !GetInstance()) {
    return nullptr;
  }
  return static_cast<InitialWebUIMetricsService*>(
      GetInstance()->GetServiceForBrowserContext(profile, true));
}

// static
InitialWebUIMetricsServiceFactory*
InitialWebUIMetricsServiceFactory::GetInstance() {
  static base::NoDestructor<InitialWebUIMetricsServiceFactory> instance;

  return instance.get();
}

InitialWebUIMetricsServiceFactory::InitialWebUIMetricsServiceFactory()
    : ProfileKeyedServiceFactory(
          "InitialWebUIMetricsService",
          ProfileSelections::Builder()
              // Regular & Incognito profiles.
              .WithRegular(ProfileSelection::kOwnInstance)
              // Guest profiles.
              .WithGuest(ProfileSelection::kOwnInstance)
              .Build()) {}

InitialWebUIMetricsServiceFactory::~InitialWebUIMetricsServiceFactory() =
    default;

std::unique_ptr<KeyedService>
InitialWebUIMetricsServiceFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  return std::make_unique<InitialWebUIMetricsService>(
      base::PassKey<InitialWebUIMetricsServiceFactory>());
}
