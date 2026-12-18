// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/net/core/provisioning_domain_fetcher.h"

#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "components/enterprise/net/core/enterprise_network_auth_service.h"
#include "components/enterprise/net/core/provisioning_domain_client.h"
#include "components/enterprise/net/core/utils.h"
#include "net/base/net_errors.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_status_code.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "url/gurl.h"

namespace enterprise_net {

namespace {

constexpr char kWellKnownPvdPath[] = "/.well-known/pvd";

ProvisioningDomainUnauthorizedRetryOutcome GetUnauthorizedRetryOutcome(
    const ProvisioningDomainFetchResult& result,
    bool retry_returned_same_token) {
  if (retry_returned_same_token) {
    return ProvisioningDomainUnauthorizedRetryOutcome::kSameTokenReturned;
  }
  if (result.has_value()) {
    return ProvisioningDomainUnauthorizedRetryOutcome::kRecovered;
  }
  switch (result.error().status) {
    case ProvisioningDomainFetchResultStatus::kTokenFetchError:
      return ProvisioningDomainUnauthorizedRetryOutcome::kTokenFetchFailed;
    case ProvisioningDomainFetchResultStatus::kHttpError:
      return result.error().response_code == net::HTTP_UNAUTHORIZED
                 ? ProvisioningDomainUnauthorizedRetryOutcome::
                       kRejectedUnauthorized
                 : ProvisioningDomainUnauthorizedRetryOutcome::kOtherHttpError;
    case ProvisioningDomainFetchResultStatus::kParseError:
      return ProvisioningDomainUnauthorizedRetryOutcome::kParseError;
    case ProvisioningDomainFetchResultStatus::kSuccess:
    case ProvisioningDomainFetchResultStatus::kInvalidUrl:
      NOTREACHED();
  }
}

}  // namespace

ProvisioningDomainFetchError::ProvisioningDomainFetchError(
    ProvisioningDomainFetchResultStatus status)
    : status(status) {}
ProvisioningDomainFetchError::ProvisioningDomainFetchError(
    const ProvisioningDomainFetchError&) = default;
ProvisioningDomainFetchError::ProvisioningDomainFetchError(
    ProvisioningDomainFetchError&&) noexcept = default;
ProvisioningDomainFetchError& ProvisioningDomainFetchError::operator=(
    const ProvisioningDomainFetchError&) = default;
ProvisioningDomainFetchError& ProvisioningDomainFetchError::operator=(
    ProvisioningDomainFetchError&&) noexcept = default;
ProvisioningDomainFetchError::~ProvisioningDomainFetchError() = default;

ProvisioningDomainFetcher::ProvisioningDomainFetcher(
    const ProvisioningDomainConfig& policy_config,
    EnterpriseNetworkAuthService* auth_service,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory)
    : policy_config_(policy_config),
      auth_service_(auth_service),
      url_loader_factory_(std::move(url_loader_factory)) {
  CHECK(auth_service_);
  CHECK(url_loader_factory_);
}

ProvisioningDomainFetcher::~ProvisioningDomainFetcher() = default;

net::HttpRequestHeaders ProvisioningDomainFetcher::GetExtraHeaders() const {
  return auth_service_->ResolveExtraHeaders(policy_config_.extra_headers);
}

void ProvisioningDomainFetcher::Start(FetchCompleteCallback callback) {
  pending_callbacks_.push_back(std::move(callback));

  // If a fetch is already in-flight for this fetcher, queue the callback.
  if (pending_callbacks_.size() > 1) {
    return;
  }

  fetch_start_time_ = base::TimeTicks::Now();

  GURL url = GetPvdUrl();
  if (!url.is_valid()) {
    ProvisioningDomainFetchError error(
        ProvisioningDomainFetchResultStatus::kInvalidUrl);
    error.net_error = net::ERR_INVALID_URL;
    CompleteFetch(base::unexpected(std::move(error)));
    return;
  }

  // Unsupported `AuthType`s are not configurable by the policy, so we don't
  // need to handle it here.
  if (UsesBearerToken()) {
    RequestAccessToken(url);
    return;
  }

  // No OAuth authentication required; proceed directly to HTTP fetch.
  client_ = std::make_unique<ProvisioningDomainClient>(url, this,
                                                       url_loader_factory_);
  client_->Fetch(
      /*access_token=*/std::nullopt,
      base::BindOnce(&ProvisioningDomainFetcher::OnHttpFetchComplete,
                     weak_factory_.GetWeakPtr()));
}

void ProvisioningDomainFetcher::Cancel() {
  weak_factory_.InvalidateWeakPtrs();
  pending_callbacks_.clear();
  fetch_start_time_.reset();
  ResetRetryState();
  if (client_) {
    client_->Cancel();
  }
}

GURL ProvisioningDomainFetcher::GetPvdUrl() const {
  if (!IsValidProvisioningDomainId(policy_config_.pvd_id)) {
    return GURL();
  }
  return GURL(base::StrCat({"https://", policy_config_.pvd_id}))
      .Resolve(kWellKnownPvdPath);
}

bool ProvisioningDomainFetcher::UsesBearerToken() const {
  return policy_config_.auth_config.has_value() &&
         policy_config_.auth_config->type == AuthType::kProfileBearerToken;
}

void ProvisioningDomainFetcher::RequestAccessToken(const GURL& url) {
  CHECK(UsesBearerToken());
  auth_service_->FetchAccessToken(
      policy_config_.auth_config->scope, url,
      base::BindOnce(&ProvisioningDomainFetcher::OnAccessTokenFetched,
                     weak_factory_.GetWeakPtr()));
}

void ProvisioningDomainFetcher::ResetRetryState() {
  std::string().swap(last_access_token_);
  last_unauthorized_error_.reset();
}

void ProvisioningDomainFetcher::OnAccessTokenFetched(
    AccessTokenResult access_token_result) {
  if (!access_token_result.has_value()) {
    ProvisioningDomainFetchError error(
        ProvisioningDomainFetchResultStatus::kTokenFetchError);
    error.token_fetch_error = access_token_result.error();
    CompleteFetch(base::unexpected(std::move(error)));
    return;
  }

  if (last_unauthorized_error_.has_value()) {
    if (*access_token_result == last_access_token_) {
      // Underlying platform token caches (e.g. Android GMSCore's
      // fire-and-forget async invalidation in crbug.com/40637583) may
      // occasionally still return the old token on an immediate retry. Fail
      // immediately with the original 401 instead of sending a duplicate
      // request with the same rejected token.
      CompleteFetch(base::unexpected(*last_unauthorized_error_),
                    /*retry_returned_same_token=*/true);
      return;
    }
    // The replacement token won't be invalidated again, so release the stale
    // token immediately instead of retaining the fresh token.
    std::string().swap(last_access_token_);
  } else {
    last_access_token_ = *access_token_result;
  }

  client_ = std::make_unique<ProvisioningDomainClient>(GetPvdUrl(), this,
                                                       url_loader_factory_);
  client_->Fetch(*access_token_result,
                 base::BindOnce(&ProvisioningDomainFetcher::OnHttpFetchComplete,
                                weak_factory_.GetWeakPtr()));
}

void ProvisioningDomainFetcher::OnHttpFetchComplete(
    ProvisioningDomainClientResult client_result) {
  if (!client_result.has_value()) {
    ProvisioningDomainFetchError error(
        ProvisioningDomainFetchResultStatus::kHttpError);
    error.net_error = client_result.error().net_error;
    if (client_result.error().response_code > 0) {
      error.response_code = client_result.error().response_code;
    }
    // Evict a rejected OAuth token and retry once per fetch.
    //
    // If the retry also receives HTTP 401, surface `kHttpError` without
    // invalidating the replacement token: `ProxyProvisioningDomainManager`
    // keeps 401 as bounded `kFailedTransient`, so leaving the fresh token
    // cached avoids an extra mint once a transient gateway auth blip clears.
    if (client_result.error().response_code == net::HTTP_UNAUTHORIZED &&
        !last_unauthorized_error_.has_value() && !last_access_token_.empty() &&
        UsesBearerToken()) {
      last_unauthorized_error_ = std::move(error);
      client_.reset();
      auth_service_->InvalidateAccessToken(policy_config_.auth_config->scope,
                                           last_access_token_);
      RequestAccessToken(GetPvdUrl());
      return;
    }
    CompleteFetch(base::unexpected(std::move(error)));
    return;
  }

  std::optional<ProvisioningDomainProxyConfig> parsed_config =
      ParseProvisioningDomainConfig(*client_result);

  if (!parsed_config.has_value()) {
    CompleteFetch(base::unexpected(ProvisioningDomainFetchError(
        ProvisioningDomainFetchResultStatus::kParseError)));
    return;
  }

  CompleteFetch(std::move(*parsed_config));
}

void ProvisioningDomainFetcher::CompleteFetch(
    const ProvisioningDomainFetchResult& result,
    bool retry_returned_same_token) {
  if (!result.has_value()) {
    CHECK_NE(result.error().status,
             ProvisioningDomainFetchResultStatus::kSuccess)
        << "ProvisioningDomainFetchError status cannot be kSuccess";
    if (result.error().status ==
        ProvisioningDomainFetchResultStatus::kTokenFetchError) {
      CHECK(result.error().token_fetch_error.has_value())
          << "token_fetch_error must be populated for kTokenFetchError";
    }
  }

  ProvisioningDomainFetchResultStatus status =
      result.has_value() ? ProvisioningDomainFetchResultStatus::kSuccess
                         : result.error().status;

  base::UmaHistogramEnumeration("Enterprise.ProvisioningDomain.FetchResult",
                                status);
  if (last_unauthorized_error_.has_value()) {
    base::UmaHistogramEnumeration(
        "Enterprise.ProvisioningDomain.UnauthorizedRetryOutcome",
        GetUnauthorizedRetryOutcome(result, retry_returned_same_token));
  }
  CHECK(fetch_start_time_.has_value());
  base::UmaHistogramMediumTimes(
      result.has_value() ? "Enterprise.ProvisioningDomain.FetchLatency.Success"
                         : "Enterprise.ProvisioningDomain.FetchLatency.Failure",
      base::TimeTicks::Now() - *std::exchange(fetch_start_time_, std::nullopt));

  ResetRetryState();

  std::vector<FetchCompleteCallback> callbacks = std::move(pending_callbacks_);
  for (auto& cb : callbacks) {
    std::move(cb).Run(result);
  }
}

}  // namespace enterprise_net
