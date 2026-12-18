// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/safe_browsing/model/real_time_url_lookup_service_factory.h"

#import <utility>

#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "components/safe_browsing/core/browser/realtime/url_lookup_service.h"
#import "components/safe_browsing/core/browser/sync/safe_browsing_primary_account_token_fetcher.h"
#import "components/safe_browsing/core/browser/sync/sync_utils.h"
#import "components/safe_browsing/core/browser/verdict_cache_manager.h"
#import "components/safe_browsing/core/common/utils.h"
#import "components/safe_browsing/ios/browser/web_ui/web_ui_ios_info_singleton.h"
#import "ios/chrome/browser/safe_browsing/model/client_side_detection/intelligent_scan_delegate/client_side_detection_intelligent_scan_delegate_factory.h"
#import "ios/chrome/browser/safe_browsing/model/user_population_helper.h"
#import "ios/chrome/browser/safe_browsing/model/verdict_cache_manager_factory.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_service.h"
#import "services/network/public/cpp/shared_url_loader_factory.h"

namespace {

// Returns the application global variation service.
variations::VariationsService* GetVariationsService() {
  return GetApplicationContext()->GetVariationsService();
}

}  // namespace

RealTimeUrlLookupServiceFactory::RealTimeUrlLookupServiceFactory(PassKey key)
    : TypedProfileKeyedServiceFactoryIOS(std::move(key),
                                         "RealTimeUrlLookupService") {
  DependsOn(IdentityManagerFactory::GetInstance());
  DependsOn(SyncServiceFactory::GetInstance());
  DependsOn(VerdictCacheManagerFactory::GetInstance());
  DependsOn(ClientSideDetectionIntelligentScanDelegateFactory::GetInstance());
}

std::unique_ptr<KeyedService>
RealTimeUrlLookupServiceFactory::BuildServiceInstanceFor(
    ProfileIOS& profile) const {
  SafeBrowsingService* safe_browsing_service =
      GetApplicationContext()->GetSafeBrowsingService();
  if (!safe_browsing_service) {
    return nullptr;
  }

  // If referrer chains become supported, this callback will need to change
  // to provide the minimum allowed timestamp instead.
  base::RepeatingCallback<base::Time()>
      min_allowed_timestamp_for_referrer_chains_getter = base::NullCallback();

  // Referrer chain provider is currently not available on iOS. Once it
  // is implemented, inject it to enable referrer chain in real time
  // requests.
  safe_browsing::ReferrerChainProvider* referrer_chain_provider = nullptr;

  return std::make_unique<safe_browsing::RealTimeUrlLookupService>(
      safe_browsing_service->GetURLLoaderFactory(),
      VerdictCacheManagerFactory::GetForProfile(profile),
      base::BindRepeating(&GetUserPopulationForProfile,
                          base::Unretained(&profile)),
      profile.GetPrefs(),
      std::make_unique<safe_browsing::SafeBrowsingPrimaryAccountTokenFetcher>(
          IdentityManagerFactory::GetForProfile(profile)),
      base::BindRepeating(&safe_browsing::SyncUtils::
                              AreSigninAndSyncSetUpForSafeBrowsingTokenFetches,
                          SyncServiceFactory::GetForProfile(profile),
                          IdentityManagerFactory::GetForProfile(profile)),
      profile.IsOffTheRecord(), base::BindRepeating(&GetVariationsService),
      min_allowed_timestamp_for_referrer_chains_getter, referrer_chain_provider,
      /*webui_delegate=*/safe_browsing::WebUIIOSInfoSingleton::GetInstance(),
      ClientSideDetectionIntelligentScanDelegateFactory::GetForProfile(profile),
      // iOS doesn't support referrer chains yet.
      /*network_context_getter=*/base::NullCallback());
}
