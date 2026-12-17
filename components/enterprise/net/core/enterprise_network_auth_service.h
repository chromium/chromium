// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ENTERPRISE_NET_CORE_ENTERPRISE_NETWORK_AUTH_SERVICE_H_
#define COMPONENTS_ENTERPRISE_NET_CORE_ENTERPRISE_NETWORK_AUTH_SERVICE_H_

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/id_map.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/types/expected.h"
#include "components/enterprise/net/core/types.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/signin/public/base/oauth_consumer_id.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/version_info/channel.h"
#include "google_apis/gaia/core_account_id.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "net/http/http_request_headers.h"
#include "url/gurl.h"

namespace network {
class SharedURLLoaderFactory;
}  // namespace network

namespace signin {
class AccessTokenFetcher;
struct AccessTokenInfo;
class AccountManagedStatusFinder;
}  // namespace signin

class PrefService;

namespace enterprise {
class ProfileIdService;
}  // namespace enterprise

namespace enterprise_net {

// LINT.IfChange(EnterpriseNetworkTokenFetchError)
// Result error states for access token fetching.
enum class TokenFetchError {
  // Reserved for histograms.
  // kNone = 0
  kNoPrimaryAccount = 1,
  kUnmanagedUser = 2,
  kUnsupportedScope = 3,
  kInvalidCredentials = 4,
  kTransientError = 5,
  kAuthError = 6,
  kCanceled = 7,
  kInapplicableServer = 8,
  kTimeout = 9,
  kMaxValue = kTimeout,
};
// LINT.ThenChange(//tools/metrics/histograms/enums.xml:EnterpriseNetworkTokenFetchError)

std::string_view TokenFetchErrorToString(TokenFetchError error);

inline constexpr TokenFetchError kNoErrorForMetrics =
    static_cast<TokenFetchError>(0);

using AccessTokenResult = base::expected<std::string, TokenFetchError>;

// KeyedService responsible for providing authentication for Enterprise Network
// features.
class EnterpriseNetworkAuthService : public KeyedService,
                                     public signin::IdentityManager::Observer {
 public:
  enum class AccountStateChangeReason {
    // The `kSignin` primary account itself was set, switched, or cleared.
    kPrimaryAccountChanged,
    // The `kSignin` primary account's refresh token entered a persistent auth
    // error state (e.g., Desktop sign-in pause or server-side revocation).
    kCredentialsInvalidated,
    // Refresh tokens were loaded/updated, a persistent token error recovered,
    // or extended account metadata updated without changing the primary
    // account or invalidating credentials.
    kCredentialsOrMetadataUpdated,
  };

  class Observer : public base::CheckedObserver {
   public:
    // Called when the sign-in/primary account or its refresh token/metadata
    // state changes.
    virtual void OnAccountStateChanged(AccountStateChangeReason reason) = 0;
  };

  using AccessTokenCallback =
      base::OnceCallback<void(AccessTokenResult result)>;
  using GetURLLoaderFactoryCallback =
      base::RepeatingCallback<scoped_refptr<network::SharedURLLoaderFactory>()>;

  EnterpriseNetworkAuthService(
      signin::IdentityManager* identity_manager,
      PrefService* pref_service,
      enterprise::ProfileIdService* profile_id_service,
      version_info::Channel channel,
      GetURLLoaderFactoryCallback url_loader_factory_callback =
          base::NullCallback(),
      bool is_isolated_mode = false);
  EnterpriseNetworkAuthService(const EnterpriseNetworkAuthService&) = delete;
  EnterpriseNetworkAuthService& operator=(const EnterpriseNetworkAuthService&) =
      delete;
  ~EnterpriseNetworkAuthService() override;

  virtual void AddObserver(Observer* observer);
  virtual void RemoveObserver(Observer* observer);

  // signin::IdentityManager::Observer:
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event_details) override;
  void OnRefreshTokenUpdatedForAccount(
      const CoreAccountInfo& account_info) override;
  void OnErrorStateOfRefreshTokenUpdatedForAccount(
      const CoreAccountInfo& account_info,
      const GoogleServiceAuthError& error,
      signin_metrics::SourceForRefreshTokenOperation token_operation_source)
      override;
  void OnRefreshTokensLoaded() override;
  void OnExtendedAccountInfoUpdated(const AccountInfo& info) override;
  void OnIdentityManagerShutdown(
      signin::IdentityManager* identity_manager) override;

  // KeyedService:
  void Shutdown() override;

  // Asynchronously requests an access token for the given auth `scope` to be
  // sent to `destination_url`.
  // Calls `callback` with the token string on success, or a TokenFetchError on
  // failure.
  virtual void FetchAccessToken(AuthScope scope,
                                const GURL& destination_url,
                                AccessTokenCallback callback);

  // Removes a previously fetched, rejected `access_token` for `scope` from the
  // IdentityManager token cache so the next fetch mints a fresh token.
  virtual void InvalidateAccessToken(AuthScope scope,
                                     const std::string& access_token);

  // Resolves extra headers specified by `extra_headers` using identity and user
  // preferences. Supported variable placeholders: `${profile_id}`,
  // `${accept_language}`, and `${is_isolated_mode}`. Unsupported `kVariable`
  // headers are dropped.
  virtual net::HttpRequestHeaders ResolveExtraHeaders(
      const std::vector<ProxyExtraHeader>& extra_headers) const;

  // Returns whether this service belongs to an enterprise isolated mode
  // profile.
  bool is_isolated_mode() const { return is_isolated_mode_; }

  // Returns the number of currently active in-flight token fetch requests.
  size_t GetPendingTokenFetchCountForTesting() const {
    return access_token_fetchers_.size() + pending_status_checks_.size();
  }

  // Struct used for tracking in-flight account managed status checks, which
  // can be either synchronous or asynchronous.
  struct PendingManagedStatusCheck {
    PendingManagedStatusCheck();
    PendingManagedStatusCheck(
        std::unique_ptr<signin::AccountManagedStatusFinder> finder,
        signin::OAuthConsumerId consumer_id,
        AccessTokenCallback callback,
        base::TimeTicks start_time);
    PendingManagedStatusCheck(PendingManagedStatusCheck&&) noexcept;
    PendingManagedStatusCheck& operator=(PendingManagedStatusCheck&&) noexcept;
    ~PendingManagedStatusCheck();

    std::unique_ptr<signin::AccountManagedStatusFinder> finder;
    signin::OAuthConsumerId consumer_id;
    AccessTokenCallback callback;
    base::TimeTicks start_time;
  };

  struct PendingTokenFetch {
    PendingTokenFetch();
    PendingTokenFetch(std::unique_ptr<signin::AccessTokenFetcher> fetcher,
                      CoreAccountId account_id,
                      AccessTokenCallback callback,
                      base::TimeTicks start_time);
    PendingTokenFetch(const PendingTokenFetch&) = delete;
    PendingTokenFetch& operator=(const PendingTokenFetch&) = delete;
    ~PendingTokenFetch();

    std::unique_ptr<signin::AccessTokenFetcher> fetcher;
    CoreAccountId account_id;
    AccessTokenCallback callback;
    base::TimeTicks start_time;
    base::OneShotTimer timeout_timer;
  };

  // Cancels all pending access token requests and responds to their
  // callbacks with TokenFetchError::kCanceled.
  void ClearPendingTokenFetches();

 protected:
  // Protected constructor for test doubles (e.g.
  // MockEnterpriseNetworkAuthService).
  EnterpriseNetworkAuthService();

 private:
  using PendingTokenFetchCallbacks =
      std::vector<std::pair<AccessTokenCallback, base::TimeTicks>>;

  // Detaches and destroys all in-flight status checks and token fetchers and
  // returns their callbacks so callers can invoke them after observer state
  // transitions complete.
  PendingTokenFetchCallbacks TakePendingTokenFetchCallbacks();

  void StartAccessTokenFetch(signin::OAuthConsumerId consumer_id,
                             AccessTokenCallback callback,
                             base::TimeTicks start_time);

  void OnManagedStatusChecked(int check_id);

  void OnAccessTokenFetched(int fetch_id,
                            GoogleServiceAuthError error,
                            signin::AccessTokenInfo access_token_info);

  void OnAccessTokenFetchTimeout(int fetch_id);

  bool HasPrimaryAccountPersistentError() const;

  const raw_ptr<signin::IdentityManager> identity_manager_;
  const raw_ptr<PrefService> pref_service_;
  const raw_ptr<enterprise::ProfileIdService> profile_id_service_;
  const version_info::Channel channel_;
  GetURLLoaderFactoryCallback url_loader_factory_callback_;
  const bool is_isolated_mode_ = false;

  // Tracks whether the current primary account is already known to be in a
  // persistent refresh-token error state so `kCredentialsInvalidated` is
  // edge-triggered and does not fire on cold-start DB loads or repeated token
  // announcements.
  bool primary_account_in_persistent_error_ = false;

  // Set when an account managed-status check timed out transiently so
  // `OnExtendedAccountInfoUpdated()` can trigger a single immediate refresh
  // once managed status finishes loading (without firing on unrelated metadata
  // updates).
  std::optional<CoreAccountId> managed_status_timed_out_account_id_;

  // In-flight account managed status checks.
  base::IDMap<std::unique_ptr<PendingManagedStatusCheck>>
      pending_status_checks_;

  // In-flight access token fetchers.
  base::IDMap<std::unique_ptr<PendingTokenFetch>> access_token_fetchers_;

  base::ObserverList<Observer> observers_;
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_{this};

  base::WeakPtrFactory<EnterpriseNetworkAuthService> weak_factory_{this};
};

}  // namespace enterprise_net

#endif  // COMPONENTS_ENTERPRISE_NET_CORE_ENTERPRISE_NETWORK_AUTH_SERVICE_H_
