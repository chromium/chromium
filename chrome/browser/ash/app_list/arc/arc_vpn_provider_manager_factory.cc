// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/app_list/arc/arc_vpn_provider_manager_factory.h"

#include "chrome/browser/ash/app_list/arc/arc_app_list_prefs.h"
#include "chrome/browser/ash/app_list/arc/arc_app_list_prefs_factory.h"
#include "chrome/browser/ash/app_list/arc/arc_vpn_provider_manager.h"
#include "content/public/browser/browser_context.h"

namespace app_list {

// static
ArcVpnProviderManager* ArcVpnProviderManagerFactory::GetForBrowserContext(
    content::BrowserContext* context) {
  return static_cast<ArcVpnProviderManager*>(
      GetInstance()->GetServiceForBrowserContext(context, true));
}

// static
ArcVpnProviderManagerFactory* ArcVpnProviderManagerFactory::GetInstance() {
  static base::NoDestructor<ArcVpnProviderManagerFactory> instance;
  return instance.get();
}

ArcVpnProviderManagerFactory::ArcVpnProviderManagerFactory()
    : ProfileKeyedServiceFactory(
          "ArcVpnProviderManager",
          // This matches the logic in ExtensionSyncServiceFactory, which uses
          // the original browser context.
          ProfileSelections::Builder()
              .WithRegular(ProfileSelection::kRedirectedToOriginal)
              .WithGuest(ProfileSelection::kNone)
              .WithAshInternals(ProfileSelection::kNone)
              .Build()) {
  DependsOn(ArcAppListPrefsFactory::GetInstance());
}

ArcVpnProviderManagerFactory::~ArcVpnProviderManagerFactory() = default;

std::unique_ptr<KeyedService>
ArcVpnProviderManagerFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  ArcAppListPrefs* arc_app_list_prefs = ArcAppListPrefs::Get(context);
  if (!arc_app_list_prefs) {
    return nullptr;
  }

  return std::make_unique<ArcVpnProviderManager>(arc_app_list_prefs);
}

}  // namespace app_list
