// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SIGNIN_INTERNAL_IDENTITY_MANAGER_ACCOUNT_FETCHER_SERVICE_H_
#define COMPONENTS_SIGNIN_INTERNAL_IDENTITY_MANAGER_ACCOUNT_FETCHER_SERVICE_H_

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/signin/internal/identity_manager/profile_oauth2_token_service_observer.h"
#include "components/signin/public/base/persistent_repeating_timer.h"
#include "google_apis/gaia/core_account_id.h"

class AccountCapabilities;
class AccountCapabilitiesFetcher;
class AccountFetcherFactory;
class AccountInfoFetcher;
class AccountTrackerService;
class ProfileOAuth2TokenService;
class PrefRegistrySimple;
class SigninClient;
struct CoreAccountInfo;

namespace gfx {
class Image;
}

namespace image_fetcher {
struct RequestMetadata;
class ImageDecoder;
class ImageFetcherImpl;
}  // namespace image_fetcher

namespace signin {
enum class Tribool;
}

class AccountFetcherService : public ProfileOAuth2TokenServiceObserver {
 public:
  // Name of the preference that tracks the int64_t representation of the last
  // time the AccountTrackerService was updated.
  static const char kLastUpdatePref[];

  AccountFetcherService();

  AccountFetcherService(const AccountFetcherService&) = delete;
  AccountFetcherService& operator=(const AccountFetcherService&) = delete;

  ~AccountFetcherService() override;

  // Registers the preferences used by AccountFetcherService.
  static void RegisterPrefs(PrefRegistrySimple* user_prefs);

  void Initialize(
      SigninClient* signin_client,
      ProfileOAuth2TokenService* token_service,
      AccountTrackerService* account_tracker_service,
      std::unique_ptr<image_fetcher::ImageDecoder> image_decoder,
      std::unique_ptr<AccountFetcherFactory> account_fetcher_factory);

  // Indicates if all user information has been fetched. If the result is false,
  // there are still unfininshed fetchers.
  virtual bool IsAllUserInfoFetched() const;
  virtual bool AreAllAccountCapabilitiesFetched() const;

  AccountTrackerService* account_tracker_service() const {
    return account_tracker_service_;
  }

  // It is important that network fetches are not enabled until the network is
  // initialized. See http://crbug.com/441399 for more context.
  void OnNetworkInitialized();

  // Force-enables network fetches. For use in testing contexts. Use this only
  // if also controlling the URLLoaderFactory used to make network requests
  // (via |signin_client|).
  void EnableNetworkFetchesForTest();

  // Force-enables account removals in response to refresh token revocations.
  // For use in testing contexts. Safer to use than
  // EnableNetworkFetchesForTest(), as invoking this method does not result in
  // network requests.
  void EnableAccountRemovalForTest();

  // Returns the AccountFetcherFactory, for use in tests only.
  AccountFetcherFactory* GetAccountFetcherFactoryForTest();

  // Calling this method provides a hint that Account Capabilities may be
  // fetched in the near future, and front-loads some processing to speed
  // up future fetches. This is purely a latency optimization; calling this
  // method is optional.
  void PrepareForFetchingAccountCapabilities();

  // Refetches user info (and the account image if its URL changed) for
  // `account_id`, even if cached info is still valid. No-op if network fetches
  // are not yet enabled. Does not refetch capabilities.
  void ForceRefreshUserInfo(const CoreAccountId& account_id);

  // Destroy any fetchers created for the specified account.
  void DestroyFetchers(const CoreAccountId& account_id);

  // ProfileOAuth2TokenServiceObserver implementation.
  void OnRefreshTokenAvailable(const CoreAccountId& account_id) override;
  void OnRefreshTokenRevoked(const CoreAccountId& account_id) override;
  void OnRefreshTokensLoaded() override;
#if BUILDFLAG(IS_IOS)
  void OnAccountsOnDeviceChanged() override;
#endif

 private:
  class AccountImageRequest;

  // Returns the accounts whose info and capabilities should be fetched.
  std::vector<CoreAccountId> GetAccountsToFetch() const;

  void RefreshAllAccountInfo(bool only_fetch_if_invalid);

  // Unconditionally fetches the Account Capabilities (but not the UserInfo) of
  // all accounts with a refresh token.
  void RefreshAllAccountCapabilities();

  void MaybeEnableNetworkFetches();

  // Virtual so that tests can override the network fetching behaviour.
  // Further the two fetches are managed by a different refresh logic and
  // thus, can not be combined.
  void StartFetchingUserInfo(const CoreAccountId& account_id);

  void StartFetchingAccountCapabilities(
      const CoreAccountInfo& core_account_info);

  // Refreshes the AccountInfo associated with |account_id|.
  void RefreshAccountInfo(const CoreAccountId& account_id,
                          bool only_fetch_if_invalid);

  // Called by AccountInfoFetcher callback.
  void OnUserInfoFetchCompleted(const CoreAccountId& account_id,
                                std::optional<AccountInfo> account_info);

  // Called by AccountCapabilitiesFetcher on_some_capabilities_fetched_callback.
  void OnSomeAccountCapabilitiesFetched(
      const CoreAccountId& account_id,
      const AccountCapabilities& account_capabilities);

  // Called by AccountCapabilitiesFetcher on_all_fetches_complete_callback.
  void OnAccountCapabilitiesFetchComplete(const CoreAccountId& account_id);

  image_fetcher::ImageFetcherImpl* GetOrCreateImageFetcher();

  // Called in |OnUserInfoFetchSuccess| after the account info has been fetched.
  void FetchAccountImage(const CoreAccountId& account_id);

  void OnImageFetched(const CoreAccountId& account_id,
                      const std::string& image_url_with_size,
                      const gfx::Image& image,
                      const image_fetcher::RequestMetadata& image_metadata);

  raw_ptr<AccountTrackerService> account_tracker_service_ =
      nullptr;                                                  // Not owned.
  raw_ptr<ProfileOAuth2TokenService> token_service_ = nullptr;  // Not owned.
  raw_ptr<SigninClient> signin_client_ = nullptr;               // Not owned.
  bool network_fetches_enabled_ = false;
  bool network_initialized_ = false;
  bool refresh_tokens_loaded_ = false;
  bool enable_account_removal_for_test_ = false;
  std::unique_ptr<signin::PersistentRepeatingTimer> persistent_repeating_timer_;

  struct AccountFetchState {
    AccountFetchState();
    AccountFetchState(AccountFetchState&&);
    AccountFetchState& operator=(AccountFetchState&&);
    ~AccountFetchState();

    std::unique_ptr<AccountInfoFetcher> user_info_request;
    std::unique_ptr<AccountCapabilitiesFetcher> capabilities_request;
    std::unique_ptr<AccountImageRequest> image_request;
    base::TimeTicks user_info_fetch_start_time;
  };

  std::unique_ptr<AccountFetcherFactory> account_fetcher_factory_;

  // Holds per-account info/capabilities fetchers and user info fetch start
  // time keyed by account_id.
  base::flat_map<CoreAccountId, AccountFetchState> account_fetches_;

  // Used for fetching the account images.
  std::unique_ptr<image_fetcher::ImageFetcherImpl> image_fetcher_;
  std::unique_ptr<image_fetcher::ImageDecoder> image_decoder_;

  base::ScopedObservation<ProfileOAuth2TokenService,
                          ProfileOAuth2TokenServiceObserver>
      token_service_observation_{this};

  SEQUENCE_CHECKER(sequence_checker_);
};

#endif  // COMPONENTS_SIGNIN_INTERNAL_IDENTITY_MANAGER_ACCOUNT_FETCHER_SERVICE_H_
