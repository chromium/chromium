// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_COMPONENTS_SECURITY_INTERSTITIALS_SAFE_BROWSING_FAKE_SAFE_BROWSING_CLIENT_H_
#define IOS_COMPONENTS_SECURITY_INTERSTITIALS_SAFE_BROWSING_FAKE_SAFE_BROWSING_CLIENT_H_

#import "base/functional/callback.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/scoped_refptr.h"
#import "base/run_loop.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_client.h"
#import "url/gurl.h"

class FakeSafeBrowsingService;

// Fake implementation of SafeBrowsingClient.
class FakeSafeBrowsingClient : public SafeBrowsingClient {
 public:
  explicit FakeSafeBrowsingClient(PrefService* pref_service);
  ~FakeSafeBrowsingClient() override;

  // SafeBrowsingClient implementation.
  base::WeakPtr<SafeBrowsingClient> AsWeakPtr() override;
  PrefService* GetPrefs() override;
  SafeBrowsingService* GetSafeBrowsingService() override;
  safe_browsing::RealTimeUrlLookupServiceBase* GetRealTimeUrlLookupService()
      override;
  safe_browsing::HashRealTimeService* GetHashRealTimeService() override;
  safe_browsing::V5GetHashProtocolManager* GetV5GetHashProtocolManager()
      override;
  variations::VariationsService* GetVariationsService() override;
  bool ShouldBlockUnsafeResource(
      const security_interstitials::UnsafeResource& resource) const override;
  bool OnMainFrameUrlQueryCancellationDecided(web::WebState* web_state,
                                              const GURL& url) override;
  bool ShouldForceSyncRealTimeUrlChecks() const override;
  void OnSecurityInterstitialShown(
      web::WebState* web_state,
      const security_interstitials::UnsafeResource& resource) override;
  std::unique_ptr<safe_browsing::ClientSideDetectionHostBase>
  CreateClientSideDetectionHost(web::WebState* web_state) override;
  void OnSuspiciousSiteWarningTriggered(
      const security_interstitials::UnsafeResource& resource) override;

  // Controls the return value of `ShouldBlockUnsafeResource`.
  void set_should_block_unsafe_resource(bool should_block_unsafe_resource) {
    should_block_unsafe_resource_ = should_block_unsafe_resource;
  }

  // Controls the return value of `OnMainFrameUrlQueryCancellationDecided`.
  void set_should_display_error_on_cancellation(
      bool should_display_error_on_cancellation) {
    should_display_error_on_cancellation_ =
        should_display_error_on_cancellation;
  }

  // Sets a callback invoked inside `OnMainFrameUrlQueryCancellationDecided`
  // before returning `should_display_error_on_cancellation_`.
  void set_on_main_frame_cancellation_decided_callback(
      base::OnceClosure callback) {
    on_main_frame_cancellation_decided_callback_ = std::move(callback);
  }

  // Controls the return value of `GetRealTimeUrlLookupService`.
  void set_real_time_url_lookup_service(
      safe_browsing::RealTimeUrlLookupServiceBase* lookup_service) {
    lookup_service_ = lookup_service;
  }

  // Controls the return value of `GetHashRealTimeService`.
  void set_hash_real_time_service(
      safe_browsing::HashRealTimeService* hash_real_time_service) {
    hash_real_time_service_ = hash_real_time_service;
  }

  // Controls the return value of `GetV5GetHashProtocolManager`.
  void set_v5_get_hash_protocol_manager(
      safe_browsing::V5GetHashProtocolManager* v5_get_hash_protocol_manager) {
    v5_get_hash_protocol_manager_ = v5_get_hash_protocol_manager;
  }

  // Controls the return value of `ShouldForceSyncRealTimeUrlChecks`.
  void set_should_force_sync_real_time_url_checks(
      bool should_force_sync_real_time_url_checks) {
    should_force_sync_real_time_url_checks_ =
        should_force_sync_real_time_url_checks;
  }

  // Whether `OnMainFrameUrlQueryCancellationDecided` was called.
  bool main_frame_cancellation_decided_called() {
    return main_frame_cancellation_decided_called_;
  }

  // Whether `OnSecurityInterstitialShown` was called.
  bool on_security_interstitial_shown_called() const {
    return on_security_interstitial_shown_called_;
  }

  // Whether `OnSuspiciousSiteWarningTriggered` was called.
  bool on_suspicious_site_warning_triggered_called() const {
    return on_suspicious_site_warning_triggered_called_;
  }

  // Returns the URL of the last `UnsafeResource` passed to
  // `OnSuspiciousSiteWarningTriggered`.
  const GURL& last_suspicious_site_url() const {
    return last_suspicious_site_url_;
  }

  // Stores a sync callback in `sync_completion_callbacks_` to be ran at a later
  // point.
  void store_sync_callback(
      base::OnceCallback<void()> sync_completion_callback) {
    sync_completion_callbacks_.push_back(std::move(sync_completion_callback));
  }

  // Runs all sync callbacks stored in `sync_completion_callbacks_`.
  void run_sync_callbacks() {
    for (auto& callback : sync_completion_callbacks_) {
      std::move(callback).Run();
    }
    sync_completion_callbacks_.clear();
  }

  // Stores a async callback in `async_completion_callbacks_` to be ran at a
  // later point.
  void store_async_callback(
      base::OnceCallback<void()> async_completion_callback) {
    async_completion_callbacks_.push_back(std::move(async_completion_callback));
  }

  // Runs all async callbacks stored in `async_completion_callbacks_`.
  void run_async_callbacks() {
    for (auto& callback : async_completion_callbacks_) {
      std::move(callback).Run();
    }
    async_completion_callbacks_.clear();
  }

  std::vector<base::OnceCallback<void()>> sync_completion_callbacks_;
  std::vector<base::OnceCallback<void()>> async_completion_callbacks_;

 private:
  scoped_refptr<FakeSafeBrowsingService> safe_browsing_service_;
  raw_ptr<PrefService> pref_service_;
  raw_ptr<safe_browsing::RealTimeUrlLookupServiceBase> lookup_service_;
  raw_ptr<safe_browsing::HashRealTimeService> hash_real_time_service_ = nullptr;
  raw_ptr<safe_browsing::V5GetHashProtocolManager>
      v5_get_hash_protocol_manager_ = nullptr;

  bool should_block_unsafe_resource_ = false;
  bool should_display_error_on_cancellation_ = true;
  base::OnceClosure on_main_frame_cancellation_decided_callback_;
  bool main_frame_cancellation_decided_called_ = false;
  bool should_force_sync_real_time_url_checks_ = false;
  bool on_security_interstitial_shown_called_ = false;
  bool on_suspicious_site_warning_triggered_called_ = false;
  GURL last_suspicious_site_url_;

  // Must be last.
  base::WeakPtrFactory<FakeSafeBrowsingClient> weak_factory_{this};
};

#endif  // IOS_COMPONENTS_SECURITY_INTERSTITIALS_SAFE_BROWSING_FAKE_SAFE_BROWSING_CLIENT_H_
