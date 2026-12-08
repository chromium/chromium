// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/net/enterprise_network_auth_service_factory.h"

#include <memory>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/enterprise/identifiers/profile_id_service_factory.h"
#include "chrome/browser/enterprise/isolated_mode/isolated_mode_settings_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_selections.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/common/channel_info.h"
#include "components/enterprise/net/core/enterprise_network_auth_service.h"
#include "components/enterprise/net/core/features.h"
#include "content/public/browser/storage_partition.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"

// static
enterprise_net::EnterpriseNetworkAuthService*
EnterpriseNetworkAuthServiceFactory::GetForProfile(Profile* profile) {
  return static_cast<enterprise_net::EnterpriseNetworkAuthService*>(
      GetInstance()->GetServiceForBrowserContext(profile, true));
}

// static
EnterpriseNetworkAuthServiceFactory*
EnterpriseNetworkAuthServiceFactory::GetInstance() {
  static base::NoDestructor<EnterpriseNetworkAuthServiceFactory> instance;
  return instance.get();
}

EnterpriseNetworkAuthServiceFactory::EnterpriseNetworkAuthServiceFactory()
    : ProfileKeyedServiceFactory(
          "EnterpriseNetworkAuthService",
          ProfileSelections::Builder()
              .WithRegular(ProfileSelection::kOriginalOnly)
              .WithGuest(ProfileSelection::kNone)
              .WithSystem(ProfileSelection::kNone)
              .WithAshInternals(ProfileSelection::kNone)
              // Gated by enterprise_isolated_mode::
              // IsolatedModeMilestone2Enabled() in
              // BuildServiceInstanceForBrowserContext().
              .WithIsolatedMode(ProfileSelection::kOwnInstance)
              .Build()) {
  DependsOn(IdentityManagerFactory::GetInstance());
  DependsOn(enterprise::ProfileIdServiceFactory::GetInstance());
  DependsOn(enterprise_isolated_mode::IsolatedModeSettingsServiceFactory::
                GetInstance());
}

EnterpriseNetworkAuthServiceFactory::~EnterpriseNetworkAuthServiceFactory() =
    default;

bool EnterpriseNetworkAuthServiceFactory::ServiceIsNULLWhileTesting() const {
  return true;
}

std::unique_ptr<KeyedService>
EnterpriseNetworkAuthServiceFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  if (!enterprise_net::IsDynamicRouteFetchingEnabled()) {
    return nullptr;
  }
  Profile* profile = Profile::FromBrowserContext(context);
  Profile* original_profile = profile;
  const bool is_isolated_mode = profile->IsEnterpriseIsolatedModeProfile();
  if (is_isolated_mode) {
    if (!enterprise_isolated_mode::IsolatedModeMilestone2Enabled(profile)) {
      return nullptr;
    }
    // In Isolated mode, IdentityManager is taken from the original profile,
    // since the primary account and its tokens live there.
    original_profile = profile->GetOriginalProfile();
  }
  enterprise_net::EnterpriseNetworkAuthService::GetURLLoaderFactoryCallback
      url_loader_factory_callback = base::BindRepeating(
          [](base::WeakPtr<Profile> profile)
              -> scoped_refptr<network::SharedURLLoaderFactory> {
            if (!profile || profile->ShutdownStarted()) {
              return nullptr;
            }
            return profile->GetDefaultStoragePartition()
                ->GetURLLoaderFactoryForBrowserProcess();
          },
          original_profile->GetWeakPtr());
  return std::make_unique<enterprise_net::EnterpriseNetworkAuthService>(
      IdentityManagerFactory::GetForProfile(original_profile),
      profile->GetPrefs(),
      enterprise::ProfileIdServiceFactory::GetForProfile(profile),
      chrome::GetChannel(), std::move(url_loader_factory_callback),
      /*is_isolated_mode=*/is_isolated_mode);
}
