// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/signin/model/account_preview_service_factory.h"

#import <utility>

#import "components/pref_registry/pref_registry_syncable.h"
#import "components/signin/ios/browser/wait_for_network_callback_helper_ios.h"
#import "components/signin/public/browser/account_preview/account_preview_service.h"
#import "components/signin/public/browser/account_preview/account_preview_service_impl.h"
#import "ios/chrome/app/tests_hook.h"
#import "ios/chrome/browser/metrics/model/ios_profile_metrics_service_factory.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/signin_client_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/common/channel_info.h"
#import "services/network/public/cpp/shared_url_loader_factory.h"

AccountPreviewServiceFactory::AccountPreviewServiceFactory(PassKey key)
    : TypedProfileKeyedServiceFactoryIOS(std::move(key),
                                         "AccountPreviewService",
                                         ServiceCreation::kCreateWithProfile,
                                         TestingCreation::kNoServiceForTests) {
  DependsOn(SigninClientFactory::GetInstance());
  DependsOn(IdentityManagerFactory::GetInstance());
  DependsOn(IOSProfileMetricsServiceFactory::GetInstance());
  DependsOn(SyncServiceFactory::GetInstance());
}

std::unique_ptr<KeyedService>
AccountPreviewServiceFactory::BuildServiceInstanceFor(
    ProfileIOS& profile) const {
  std::unique_ptr<signin::AccountPreviewService> overridden_service =
      tests_hook::GetOverriddenAccountPreviewService();
  if (overridden_service) {
    return overridden_service;
  }

  metrics::ProfileMetricsService* profile_metrics_service =
      IOSProfileMetricsServiceFactory::GetForProfile(profile);

  return std::make_unique<signin::AccountPreviewServiceImpl>(
      SigninClientFactory::GetForProfile(profile),
      IdentityManagerFactory::GetForProfile(profile),
      SyncServiceFactory::GetForProfile(profile),
      GetApplicationContext()->GetLocalState(), profile.GetPrefs(),
      profile.GetSharedURLLoaderFactory(),
      std::make_unique<WaitForNetworkCallbackHelperIOS>(), ::GetChannel(),
      profile_metrics_service);
}

void AccountPreviewServiceFactory::RegisterProfilePrefs(
    user_prefs::PrefRegistrySyncable* registry) {
  signin::AccountPreviewService::RegisterProfilePrefs(registry);
}
