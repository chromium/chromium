// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/initial_webui/initial_webui_metrics_service_factory.h"

#include "base/types/pass_key.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/initial_webui/initial_webui_metrics_service.h"

// static
WaapUIMetricsService* WaapUIMetricsServiceFactory::GetForProfile(
    Profile* profile) {
  if (!profile || !GetInstance()) {
    return nullptr;
  }
  return static_cast<WaapUIMetricsService*>(
      GetInstance()->GetServiceForBrowserContext(profile, true));
}

// static
WaapUIMetricsServiceFactory* WaapUIMetricsServiceFactory::GetInstance() {
  static base::NoDestructor<WaapUIMetricsServiceFactory> instance;

  return instance.get();
}

WaapUIMetricsServiceFactory::WaapUIMetricsServiceFactory()
    : ProfileKeyedServiceFactory(
          "WaapUIMetricsService",
          ProfileSelections::Builder()
              // Regular & Incognito profiles.
              .WithRegular(ProfileSelection::kOwnInstance)
              // Guest profiles.
              .WithGuest(ProfileSelection::kOwnInstance)
              .Build()) {}

WaapUIMetricsServiceFactory::~WaapUIMetricsServiceFactory() = default;

std::unique_ptr<KeyedService>
WaapUIMetricsServiceFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  return std::make_unique<WaapUIMetricsService>(
      base::PassKey<WaapUIMetricsServiceFactory>());
}
