// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/components/security_interstitials/safe_browsing/fake_safe_browsing_client.h"

#import "components/security_interstitials/core/unsafe_resource.h"
#import "ios/components/security_interstitials/safe_browsing/fake_safe_browsing_service.h"
#import "ios/web/public/web_state.h"

FakeSafeBrowsingClient::FakeSafeBrowsingClient(PrefService* pref_service)
    : safe_browsing_service_(base::MakeRefCounted<FakeSafeBrowsingService>()),
      pref_service_(pref_service) {}

FakeSafeBrowsingClient::~FakeSafeBrowsingClient() = default;

base::WeakPtr<SafeBrowsingClient> FakeSafeBrowsingClient::AsWeakPtr() {
  return weak_factory_.GetWeakPtr();
}

PrefService* FakeSafeBrowsingClient::GetPrefs() {
  return pref_service_;
}

SafeBrowsingService* FakeSafeBrowsingClient::GetSafeBrowsingService() {
  return safe_browsing_service_.get();
}

safe_browsing::RealTimeUrlLookupServiceBase*
FakeSafeBrowsingClient::GetRealTimeUrlLookupService() {
  return lookup_service_;
}

safe_browsing::HashRealTimeService*
FakeSafeBrowsingClient::GetHashRealTimeService() {
  return hash_real_time_service_;
}

safe_browsing::V5GetHashProtocolManager*
FakeSafeBrowsingClient::GetV5GetHashProtocolManager() {
  return v5_get_hash_protocol_manager_;
}

variations::VariationsService* FakeSafeBrowsingClient::GetVariationsService() {
  return nullptr;
}

bool FakeSafeBrowsingClient::ShouldBlockUnsafeResource(
    const security_interstitials::UnsafeResource& resource) const {
  return should_block_unsafe_resource_;
}

bool FakeSafeBrowsingClient::OnMainFrameUrlQueryCancellationDecided(
    web::WebState* web_state,
    const GURL& url) {
  main_frame_cancellation_decided_called_ = true;
  if (on_main_frame_cancellation_decided_callback_) {
    std::move(on_main_frame_cancellation_decided_callback_).Run();
  }
  return should_display_error_on_cancellation_;
}

bool FakeSafeBrowsingClient::ShouldForceSyncRealTimeUrlChecks() const {
  return should_force_sync_real_time_url_checks_;
}

void FakeSafeBrowsingClient::OnSecurityInterstitialShown(
    web::WebState* web_state,
    const security_interstitials::UnsafeResource& resource) {
  on_security_interstitial_shown_called_ = true;
}

std::unique_ptr<safe_browsing::ClientSideDetectionHostBase>
FakeSafeBrowsingClient::CreateClientSideDetectionHost(
    web::WebState* web_state) {
  return nullptr;
}

void FakeSafeBrowsingClient::OnSuspiciousSiteWarningTriggered(
    const security_interstitials::UnsafeResource& resource) {
  on_suspicious_site_warning_triggered_called_ = true;
  last_suspicious_site_url_ = resource.url;
}
