// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ENTERPRISE_NET_CORE_PROVISIONING_DOMAIN_FETCHER_H_
#define COMPONENTS_ENTERPRISE_NET_CORE_PROVISIONING_DOMAIN_FETCHER_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "components/enterprise/net/core/enterprise_network_auth_service.h"
#include "components/enterprise/net/core/provisioning_domain_client.h"
#include "components/enterprise/net/core/types.h"
#include "net/http/http_request_headers.h"

class GURL;

namespace network {
class SharedURLLoaderFactory;
}  // namespace network

namespace enterprise_net {

class EnterpriseNetworkAuthService;
class ProvisioningDomainClient;

// LINT.IfChange(EnterpriseProvisioningDomainFetchResult)
enum class ProvisioningDomainFetchResultStatus {
  kSuccess = 0,
  kInvalidUrl = 1,
  kTokenFetchError = 2,
  kHttpError = 3,
  kParseError = 4,
  kMaxValue = kParseError,
};
// LINT.ThenChange(//tools/metrics/histograms/enums.xml:EnterpriseProvisioningDomainFetchResult)

// Outcome of the single token-invalidation retry triggered when an
// OAuth-authenticated PvD fetch receives HTTP 401.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(EnterpriseProvisioningDomainUnauthorizedRetryOutcome)
enum class ProvisioningDomainUnauthorizedRetryOutcome {
  kRecovered = 0,
  kRejectedUnauthorized = 1,
  kSameTokenReturned = 2,
  kTokenFetchFailed = 3,
  kOtherHttpError = 4,
  kParseError = 5,
  kMaxValue = kParseError,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/enterprise/enums.xml:EnterpriseProvisioningDomainUnauthorizedRetryOutcome)

// Detailed error state returned when a Provisioning Domain configuration fetch
// fails.
struct ProvisioningDomainFetchError {
  explicit ProvisioningDomainFetchError(
      ProvisioningDomainFetchResultStatus status);
  ProvisioningDomainFetchError(const ProvisioningDomainFetchError&);
  ProvisioningDomainFetchError(ProvisioningDomainFetchError&&) noexcept;
  ProvisioningDomainFetchError& operator=(const ProvisioningDomainFetchError&);
  ProvisioningDomainFetchError& operator=(
      ProvisioningDomainFetchError&&) noexcept;
  ~ProvisioningDomainFetchError();

  ProvisioningDomainFetchResultStatus status;

  // Populated for TokenFetchError.
  std::optional<TokenFetchError> token_fetch_error;

  // Populated for:
  // - InvalidUrl (in particular, net::ERR_INVALID_URL), and
  // - HttpError (net error code from network stack).
  int net_error = 0;

  // Populated for HttpError (HTTP status code, e.g. 404, 500).
  std::optional<int> response_code;

  bool operator==(const ProvisioningDomainFetchError&) const = default;
};

using ProvisioningDomainFetchResult =
    base::expected<ProvisioningDomainProxyConfig, ProvisioningDomainFetchError>;

// Dedicated fetch orchestrator that executes a Provisioning Domain (PvD)
// fetch lifecycle, from PvD authentication, to PvD GET call and finally
// JSON response parsing. Also provides detailed error information should one
// occur.
class ProvisioningDomainFetcher : public ProvisioningDomainClient::Delegate {
 public:
  using FetchCompleteCallback =
      base::OnceCallback<void(ProvisioningDomainFetchResult result)>;

  ProvisioningDomainFetcher(
      const ProvisioningDomainConfig& policy_config,
      EnterpriseNetworkAuthService* auth_service,
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory);
  ProvisioningDomainFetcher(const ProvisioningDomainFetcher&) = delete;
  ProvisioningDomainFetcher& operator=(const ProvisioningDomainFetcher&) =
      delete;
  ~ProvisioningDomainFetcher() override;

  // ProvisioningDomainClient::Delegate:
  net::HttpRequestHeaders GetExtraHeaders() const override;

  // Initiates the fetch workflow for `policy_config_`.
  // If a fetch is already in-flight, queues `callback` to receive the result
  // when complete.
  void Start(FetchCompleteCallback callback);

  // Cancels any active fetch workflow.
  void Cancel();

  // Returns true if a fetch is currently in-flight.
  bool is_fetching() const { return !pending_callbacks_.empty(); }

  const ProvisioningDomainConfig& policy_config() const {
    return policy_config_;
  }

 private:
  // Builds `https://<pvd_id>/.well-known/pvd`, or an invalid GURL if
  // `policy_config_.pvd_id` fails validation.
  GURL GetPvdUrl() const;
  // Returns true if `policy_config_` requires a profile OAuth bearer token.
  bool UsesBearerToken() const;
  // Requests an OAuth access token from `auth_service_` for `url`.
  void RequestAccessToken(const GURL& url);
  // Clears per-fetch HTTP 401 retry state and frees `last_access_token_`.
  void ResetRetryState();
  // Handles OAuth token acquisition results and dispatches the HTTP fetch.
  void OnAccessTokenFetched(AccessTokenResult access_token_result);
  // Handles HTTP completion, triggering a single 401 token-refresh retry when
  // eligible, or parsing the JSON payload on success.
  void OnHttpFetchComplete(ProvisioningDomainClientResult client_result);
  // Records fetch metrics, clears retry state, and notifies queued callbacks.
  void CompleteFetch(const ProvisioningDomainFetchResult& result,
                     bool retry_returned_same_token = false);

  const ProvisioningDomainConfig policy_config_;
  const raw_ptr<EnterpriseNetworkAuthService> auth_service_;
  scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory_;
  std::unique_ptr<ProvisioningDomainClient> client_;

  std::vector<FetchCompleteCallback> pending_callbacks_;
  std::optional<base::TimeTicks> fetch_start_time_;
  // In-memory copy of the initial attempt's bearer token, needed to pass the
  // exact token to `InvalidateAccessToken()` on HTTP 401 and detect if the
  // cache hands back the identical token on retry. Never logged or persisted,
  // and immediately released once the retry HTTP request starts or the fetch
  // completes/cancels.
  std::string last_access_token_;
  // Original HTTP 401 error saved before the single token-invalidation retry.
  // Non-empty iff a 401 retry has already been initiated for the active fetch.
  std::optional<ProvisioningDomainFetchError> last_unauthorized_error_;

  base::WeakPtrFactory<ProvisioningDomainFetcher> weak_factory_{this};
};

}  // namespace enterprise_net

#endif  // COMPONENTS_ENTERPRISE_NET_CORE_PROVISIONING_DOMAIN_FETCHER_H_
