// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/signin/account_preview_service_factory.h"

#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_selections.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "components/signin/public/browser/account_preview/account_preview_service.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/browser_process.h"
#include "chrome/browser/metrics/profile_metrics_service_factory.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/wait_for_network_callback_helper_chrome.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/common/channel_info.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/browser/account_preview/account_preview_service_impl.h"
#include "content/public/browser/storage_partition.h"
#endif

AccountPreviewServiceFactory::AccountPreviewServiceFactory()
    : ProfileKeyedServiceFactory(
          "AccountPreviewService",
#if BUILDFLAG(IS_CHROMEOS)
          // Account preview data has no consumers on ChromeOS.
          ProfileSelections::BuildNoProfilesSelected()
#else
          ProfileSelections::BuildForRegularProfile()
#endif
      ) {
#if !BUILDFLAG(IS_CHROMEOS)
  DependsOn(ChromeSigninClientFactory::GetInstance());
  DependsOn(IdentityManagerFactory::GetInstance());
  DependsOn(ProfileMetricsServiceFactory::GetInstance());
  DependsOn(SyncServiceFactory::GetInstance());
#endif
}

AccountPreviewServiceFactory::~AccountPreviewServiceFactory() = default;

// static
signin::AccountPreviewService* AccountPreviewServiceFactory::GetForProfile(
    Profile* profile) {
  return static_cast<signin::AccountPreviewService*>(
      GetInstance()->GetServiceForBrowserContext(profile, true));
}

// static
AccountPreviewServiceFactory* AccountPreviewServiceFactory::GetInstance() {
  static base::NoDestructor<AccountPreviewServiceFactory> instance;
  return instance.get();
}

std::unique_ptr<KeyedService>
AccountPreviewServiceFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
#if BUILDFLAG(IS_CHROMEOS)
  return nullptr;
#else
  Profile* profile = Profile::FromBrowserContext(context);
  auto network_delay_helper =
      std::make_unique<WaitForNetworkCallbackHelperChrome>(
          /*should_disable_metrics_for_testing=*/profile->AsTestingProfile());
  metrics::ProfileMetricsService* profile_metrics_service =
      ProfileMetricsServiceFactory::GetForProfile(profile);

  return std::make_unique<signin::AccountPreviewServiceImpl>(
      ChromeSigninClientFactory::GetForProfile(profile),
      IdentityManagerFactory::GetForProfile(profile),
      SyncServiceFactory::GetForProfile(profile),
      g_browser_process->local_state(), profile->GetPrefs(),
      profile->GetDefaultStoragePartition()
          ->GetURLLoaderFactoryForBrowserProcess(),
      std::move(network_delay_helper), chrome::GetChannel(),
      profile_metrics_service);
#endif
}

void AccountPreviewServiceFactory::RegisterProfilePrefs(
    user_prefs::PrefRegistrySyncable* registry) {
#if !BUILDFLAG(IS_CHROMEOS)
  signin::AccountPreviewService::RegisterProfilePrefs(registry);
#endif
}

bool AccountPreviewServiceFactory::ServiceIsCreatedWithBrowserContext() const {
  return true;
}

bool AccountPreviewServiceFactory::ServiceIsNULLWhileTesting() const {
  return true;
}
