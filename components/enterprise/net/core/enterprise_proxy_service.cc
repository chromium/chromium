// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/net/core/enterprise_proxy_service.h"

#include <algorithm>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/values.h"
#include "components/enterprise/net/core/enterprise_network_auth_service.h"
#include "components/enterprise/net/core/features.h"
#include "components/enterprise/net/core/prefs.h"
#include "components/enterprise/net/core/proxy_provisioning_domain_manager.h"
#include "components/enterprise/net/core/utils.h"
#include "components/policy/core/common/policy_logger.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/proxy_config/dynamic_routing_overlay_provider.h"
#include "net/base/auth.h"
#include "net/base/proxy_chain.h"
#include "net/base/proxy_server.h"
#include "net/http/http_util.h"
#include "net/log/net_log.h"
#include "net/log/net_log_event_type.h"
#include "net/log/net_log_source_type.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

namespace enterprise_net {

namespace {

constexpr std::string_view kDisguisedErrorCodes[] = {
    "403", "500", "502", "503", "504",
};

// Basic auth username key carrying the browser user agent. Secure Gateway
// ignores standard headers such as `user-agent` when they are encoded in the
// credentials, and reads this key when the CONNECT request has no User-Agent
// header.
constexpr char kUserAgentCredentialKey[] = "x-user-agent";

std::string_view DecisionToString(
    EnterpriseProxyService::ProxyAuthChallengeMatch::Decision decision) {
  using Decision = EnterpriseProxyService::ProxyAuthChallengeMatch::Decision;
  switch (decision) {
    case Decision::kNotApplicable:
      return "not_applicable";
    case Decision::kNoCredentialsNeeded:
      return "no_credentials_needed";
    case Decision::kDisguisedError:
      return "disguised_error";
    case Decision::kNeedsCredentials:
      return "needs_credentials";
  }
}

std::string_view OutcomeToString(
    EnterpriseProxyService::CredentialFetchOutcome outcome) {
  using Outcome = EnterpriseProxyService::CredentialFetchOutcome;
  switch (outcome) {
    case Outcome::kSuccess:
      return "token_acquired";
    case Outcome::kFailure:
      return "failed";
    case Outcome::kSignInRequired:
      return "sign_in_required";
  }
}

std::string_view OutcomeToHistogramSuffix(
    EnterpriseProxyService::CredentialFetchOutcome outcome) {
  using Outcome = EnterpriseProxyService::CredentialFetchOutcome;
  switch (outcome) {
    case Outcome::kSuccess:
      return "Success";
    case Outcome::kFailure:
      return "Failure";
    case Outcome::kSignInRequired:
      return "SignInRequired";
  }
}

// Checks whether `realm` header value represents a disguised proxy error.
// Currently, only supported error codes are 403, 500, 502, 503, 504.
bool IsDisguisedErrorRealm(std::string_view realm) {
  for (std::string_view code : kDisguisedErrorCodes) {
    if (realm == code) {
      return true;
    }
  }
  return false;
}

const base::DictValue* FindMatchingCachedConfig(
    const base::Value& policy_val,
    const base::DictValue* cached_configs_dict) {
  if (!cached_configs_dict || !policy_val.is_dict()) {
    return nullptr;
  }
  std::optional<ProvisioningDomainConfig> policy =
      ParseProxyProvisioningDomainPolicy(policy_val.GetDict());
  if (!policy.has_value()) {
    return nullptr;
  }

  std::string policy_hash = ComputePolicyHash(*policy);
  if (policy_hash.empty()) {
    return nullptr;
  }
  return cached_configs_dict->FindDict(policy_hash);
}

// Extracts unique HTTP/HTTPS proxy origins from `proxy_chains` for use in
// `HttpAuthCache` clear filters. Non-HTTP proxies (e.g. SOCKS5) are skipped
// because they do not store entries in `net::HttpAuthCache`.
std::vector<url::Origin> ExtractProxyOrigins(
    const base::flat_set<net::ProxyChain>& proxy_chains) {
  base::flat_set<url::Origin> origins;
  for (const net::ProxyChain& chain : proxy_chains) {
    if (!chain.IsValid() || chain.is_direct()) {
      continue;
    }
    for (const net::ProxyServer& server : chain.proxy_servers()) {
      if (!server.is_http_like()) {
        // Non-HTTP proxies (e.g. SOCKS5) do not store entries in
        // net::HttpAuthCache.
        continue;
      }
      const std::string_view scheme =
          server.is_secure_http_like() ? url::kHttpsScheme : url::kHttpScheme;
      GURL proxy_url(
          base::StrCat({scheme, "://", server.host_port_pair().ToString()}));
      url::Origin origin = url::Origin::Create(proxy_url);
      if (!origin.opaque()) {
        origins.insert(std::move(origin));
      }
    }
  }
  return std::vector<url::Origin>(origins.begin(), origins.end());
}

// Resolves `proxy_id` within `config` to its endpoint if it maps to a valid,
// non-direct proxy chain; returns nullptr for "DIRECT", unknown IDs, or
// invalid/direct chains.
const ProvisioningDomainProxyConfig::ProxyEndpoint* FindActiveProxyEndpoint(
    const ProvisioningDomainProxyConfig& config,
    const std::string& proxy_id) {
  if (proxy_id == "DIRECT") {
    return nullptr;
  }
  auto it = config.proxy_endpoints.find(proxy_id);
  if (it == config.proxy_endpoints.end() || !it->second.proxy_chain.IsValid() ||
      it->second.proxy_chain.is_direct()) {
    return nullptr;
  }
  return &it->second;
}

// Emits the NetLog event that closes out a challenge. Only terminal states do
// this: `kNeedsCredentials` is still in flight, and the fetch closes it later.
void RecordResolved(std::string_view decision,
                    const std::optional<net::AuthCredentials>& credentials,
                    const net::NetLogWithSource& challenge_net_log,
                    std::optional<std::string_view> failure_reason) {
  challenge_net_log.AddEvent(
      net::NetLogEventType::ENTERPRISE_PROXY_AUTH_CHALLENGE_RESOLVED, [&] {
        base::DictValue dict;
        dict.Set("decision", decision);
        dict.Set("has_credentials", credentials.has_value());
        if (failure_reason.has_value()) {
          dict.Set("failure_reason", *failure_reason);
        }
        return dict;
      });
}

// Records the classification stage. Every decision is recorded, including
// `kNeedsCredentials`, so this histogram is the denominator for the fetch
// histogram below and the two together read as a funnel.
void RecordDecision(
    EnterpriseProxyService::ProxyAuthChallengeMatch::Decision decision) {
  base::UmaHistogramEnumeration(
      "Enterprise.SecureGateway.ProxyAuthChallengeDecision", decision);
}

// Records the fetch stage and closes the NetLog source, then runs `callback`.
// Recording happens first so the event is emitted even if the callback tears
// down state.
void RecordOutcomeAndRun(
    EnterpriseProxyService::ProxyAuthChallengeCallback callback,
    EnterpriseProxyService::CredentialFetchOutcome outcome,
    const std::optional<net::AuthCredentials>& credentials,
    const net::NetLogWithSource& challenge_net_log,
    base::TimeTicks start_time,
    std::optional<std::string_view> failure_reason = std::nullopt) {
  base::UmaHistogramEnumeration(
      "Enterprise.SecureGateway.ProxyAuthCredentialFetchOutcome", outcome);
  base::UmaHistogramMediumTimes(
      base::StrCat({"Enterprise.SecureGateway.ProxyAuthCredentialFetchLatency.",
                    OutcomeToHistogramSuffix(outcome)}),
      base::TimeTicks::Now() - start_time);
  RecordResolved(OutcomeToString(outcome), credentials, challenge_net_log,
                 failure_reason);
  std::move(callback).Run(outcome, credentials, challenge_net_log);
}

EnterpriseProxyService::CredentialFetchOutcome TokenFetchErrorToOutcome(
    TokenFetchError error) {
  return (error == TokenFetchError::kNoPrimaryAccount ||
          error == TokenFetchError::kInvalidCredentials)
             ? EnterpriseProxyService::CredentialFetchOutcome::kSignInRequired
             : EnterpriseProxyService::CredentialFetchOutcome::kFailure;
}

bool ShouldFlushProxyStateForAccountChange(
    EnterpriseNetworkAuthService::AccountStateChangeReason reason) {
  using Reason = EnterpriseNetworkAuthService::AccountStateChangeReason;
  return reason == Reason::kPrimaryAccountChanged ||
         reason == Reason::kCredentialsInvalidated;
}

}  // namespace

EnterpriseProxyService::ProxyAuthChallengeMatch::ProxyAuthChallengeMatch() =
    default;
EnterpriseProxyService::ProxyAuthChallengeMatch::ProxyAuthChallengeMatch(
    const ProxyAuthChallengeMatch&) = default;
EnterpriseProxyService::ProxyAuthChallengeMatch&
EnterpriseProxyService::ProxyAuthChallengeMatch::operator=(
    const ProxyAuthChallengeMatch&) = default;
EnterpriseProxyService::ProxyAuthChallengeMatch::ProxyAuthChallengeMatch(
    ProxyAuthChallengeMatch&&) = default;
EnterpriseProxyService::ProxyAuthChallengeMatch&
EnterpriseProxyService::ProxyAuthChallengeMatch::operator=(
    ProxyAuthChallengeMatch&&) = default;
EnterpriseProxyService::ProxyAuthChallengeMatch::~ProxyAuthChallengeMatch() =
    default;

struct EnterpriseProxyService::EndpointAuthSnapshot {
  std::optional<ProxyAuthConfig> auth;
  std::string resolved_extra_headers;

  bool operator==(const EndpointAuthSnapshot&) const = default;
};

struct EnterpriseProxyService::PendingAuthRequest {
  struct CallbackWithNetLog {
    ProxyAuthChallengeCallback callback;
    net::NetLogWithSource net_log;
    base::TimeTicks start_time;
  };

  PendingAuthRequest(
      ProxyAuthChallengeCallback callback,
      net::NetLogWithSource net_log,
      base::TimeTicks start_time,
      const ProvisioningDomainProxyConfig::ProxyEndpoint& proxy_endpoint,
      bool is_invalidation_retry,
      std::string invalidated_token,
      uint64_t invalidation_generation)
      : proxy_endpoint(proxy_endpoint),
        is_invalidation_retry(is_invalidation_retry),
        invalidated_token(std::move(invalidated_token)),
        invalidation_generation(invalidation_generation) {
    callbacks.push_back({std::move(callback), std::move(net_log), start_time});
  }

  // Guarantees that every callback this request owns runs exactly once. A
  // request that is resolved normally has already moved its callbacks out, so
  // this only fires for requests destroyed with a fetch still in flight (i.e.
  // Shutdown(), or destruction of the service without Shutdown()).
  ~PendingAuthRequest() {
    ResolveAll(CredentialFetchOutcome::kFailure, std::nullopt,
               destruction_failure_reason);
  }

  bool MatchesInvalidatedToken(std::string_view access_token) const {
    return is_invalidation_retry && !invalidated_token.empty() &&
           access_token == invalidated_token;
  }

  void ResolveAll(
      CredentialFetchOutcome outcome,
      const std::optional<net::AuthCredentials>& credentials,
      std::optional<std::string_view> failure_reason = std::nullopt) {
    for (auto& [callback, net_log, start_time] : callbacks) {
      if (!callback) {
        continue;
      }
      RecordOutcomeAndRun(std::move(callback), outcome, credentials, net_log,
                          start_time, failure_reason);
    }
  }

  std::vector<CallbackWithNetLog> callbacks;
  ProvisioningDomainProxyConfig::ProxyEndpoint proxy_endpoint;
  bool is_invalidation_retry = false;
  std::string invalidated_token;
  uint64_t invalidation_generation = 0;

  // NetLog `failure_reason` reported if this request is destroyed before it
  // resolves. Overridden by Shutdown() to distinguish orderly teardown.
  std::string_view destruction_failure_reason = "request_destroyed";
};

EnterpriseProxyService::EnterpriseProxyService() = default;

EnterpriseProxyService::EnterpriseProxyService(
    PrefService* pref_service,
    EnterpriseNetworkAuthService* auth_service,
    GetURLLoaderFactoryCallback url_loader_factory_callback,
    net::NetLog* net_log,
    std::optional<std::string> user_agent,
    FlushProxyStateCallback flush_proxy_state_callback)
    : pref_service_(pref_service),
      auth_service_(auth_service),
      url_loader_factory_callback_(std::move(url_loader_factory_callback)),
      user_agent_(std::move(user_agent)),
      flush_proxy_state_callback_(std::move(flush_proxy_state_callback)),
      net_log_(net::NetLogWithSource::Make(
          net_log,
          net::NetLogSourceType::ENTERPRISE_PROXY_SERVICE)) {
  CHECK(pref_service_);
  CHECK(auth_service_);
  CHECK(url_loader_factory_callback_);
  CHECK(!user_agent_.has_value() ||
        net::HttpUtil::IsValidHeaderValue(*user_agent_));
  net::NetworkChangeNotifier::AddNetworkChangeObserver(this);
  auth_service_observation_.Observe(auth_service_);
  pref_change_registrar_.Init(pref_service_);
  pref_change_registrar_.Add(
      kProxyProvisioningDomains,
      base::BindRepeating(&EnterpriseProxyService::OnPolicyPrefChanged,
                          base::Unretained(this)));
  OnPolicyPrefChanged();
}

EnterpriseProxyService::~EnterpriseProxyService() {
  net::NetworkChangeNotifier::RemoveNetworkChangeObserver(this);
  NotifyObserversOfDestruction();
}

void EnterpriseProxyService::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void EnterpriseProxyService::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

void EnterpriseProxyService::AddDynamicRoutingOverlayObserver(
    proxy_config::DynamicRoutingOverlayProvider::Observer* observer) {
  dynamic_routing_overlay_observers_.AddObserver(observer);
}

void EnterpriseProxyService::RemoveDynamicRoutingOverlayObserver(
    proxy_config::DynamicRoutingOverlayProvider::Observer* observer) {
  dynamic_routing_overlay_observers_.RemoveObserver(observer);
}

std::vector<ProvisioningDomainProxyConfig>
EnterpriseProxyService::GetProvisioningDomainConfigs() const {
  std::vector<ProvisioningDomainProxyConfig> configs;
  configs.reserve(provisioning_domain_managers_.size());
  for (const auto& manager : provisioning_domain_managers_) {
    configs.push_back(manager->fetched_config());
  }
  return configs;
}

bool EnterpriseProxyService::IsRefreshInProgress() const {
  return !refreshing_managers_.empty() || active_flush_reason_.has_value() ||
         is_batch_refresh_starting_;
}

bool EnterpriseProxyService::HasManagedProvisioningDomains() const {
  return !provisioning_domain_managers_.empty();
}

bool EnterpriseProxyService::HasDomainsPendingInitialRules() const {
  return std::ranges::any_of(
      provisioning_domain_managers_,
      [](const std::unique_ptr<ProxyProvisioningDomainManager>& manager) {
        return manager->fetched_config().routing_rules.empty() &&
               (manager->is_refresh_in_progress() ||
                manager->state() ==
                    ProvisioningDomainProxyConfig::State::kFailedTransient);
      });
}

std::optional<ProvisioningDomainProxyConfig::ProxyEndpoint>
EnterpriseProxyService::FindMatchingProxyEndpoint(
    const GURL& destination_url,
    const net::ProxyChain& proxy_chain) const {
  for (const auto& domain_manager : provisioning_domain_managers_) {
    if (domain_manager->state() ==
        ProvisioningDomainProxyConfig::State::kFailedPermanent) {
      continue;
    }
    const auto* endpoint = enterprise_net::FindMatchingProxyEndpoint(
        domain_manager->fetched_config(), destination_url, proxy_chain);
    if (endpoint) {
      return *endpoint;
    }
  }
  return std::nullopt;
}

net::ProxyConfig::DynamicRoutingConfig
EnterpriseProxyService::GetDynamicRoutingConfig() const {
  net::ProxyConfig::DynamicRoutingConfig merged_config;
  merged_config.is_update_in_progress = IsRefreshInProgress();
  for (const auto& domain_manager : provisioning_domain_managers_) {
    net::ProxyConfig::DynamicRoutingConfig domain_config =
        domain_manager->fetched_config().ToDynamicRoutingConfig();
    merged_config.routing_rules.insert(
        merged_config.routing_rules.end(),
        std::make_move_iterator(domain_config.routing_rules.begin()),
        std::make_move_iterator(domain_config.routing_rules.end()));
  }
  return merged_config;
}

EnterpriseProxyService::ProxyAuthChallengeMatch
EnterpriseProxyService::ClassifyProxyAuthChallenge(
    const net::AuthChallengeInfo& auth_info,
    const GURL& destination_url,
    const scoped_refptr<net::HttpResponseHeaders>& response_headers,
    bool first_auth_attempt) {
  using Decision = ProxyAuthChallengeMatch::Decision;

  ProxyAuthChallengeMatch match;
  match.net_log = net::NetLogWithSource::Make(
      net_log_.net_log(), net::NetLogSourceType::ENTERPRISE_PROXY_SERVICE);
  match.net_log.AddEvent(
      net::NetLogEventType::ENTERPRISE_PROXY_AUTH_CHALLENGE_RECEIVED, [&] {
        return base::DictValue()
            .Set("proxy_url", auth_info.challenger.Serialize())
            .Set("destination_url", destination_url.possibly_invalid_spec())
            .Set("auth_scheme", auth_info.scheme)
            .Set("realm", auth_info.realm)
            .Set("is_proxy", auth_info.is_proxy)
            .Set("first_auth_attempt", first_auth_attempt);
      });

  // Records a terminal decision on `match`. `kNeedsCredentials` records its
  // histogram sample separately below, but must not emit RESOLVED: the
  // challenge is still in flight until FetchProxyAuthCredentials() closes it.
  auto terminal = [&match](Decision decision,
                           std::optional<std::string_view> failure_reason =
                               std::nullopt) {
    match.decision = decision;
    RecordDecision(decision);
    RecordResolved(DecisionToString(decision), std::nullopt, match.net_log,
                   failure_reason);
    return std::move(match);
  };

  if (!auth_info.is_proxy) {
    return terminal(Decision::kNotApplicable);
  }

  // Enterprise proxy authentication and disguised error handling only apply to
  // TLS-protected HTTPS proxies. Never attach bearer tokens or honor disguised
  // error realms over an unencrypted proxy connection.
  if (auth_info.challenger.scheme() != url::kHttpsScheme) {
    return terminal(Decision::kNotApplicable, "non_https_challenger");
  }

  net::ProxyChain proxy_chain = net::ProxyChain::FromSchemeHostAndPort(
      net::ProxyServer::SCHEME_HTTPS, auth_info.challenger.host(),
      auth_info.challenger.port());

  std::optional<ProvisioningDomainProxyConfig::ProxyEndpoint> matched_proxy =
      FindMatchingProxyEndpoint(destination_url, proxy_chain);

  if (!matched_proxy.has_value()) {
    return terminal(Decision::kNotApplicable);
  }

  // A matching route exists, so the challenge is ours, but the route gives us
  // no usable way to authenticate. Both sub-cases below are reported as
  // `kNoCredentialsNeeded` and fail closed identically; they differ only in the
  // NetLog reason, because they point at different misconfigurations.
  if (!matched_proxy->auth.has_value()) {
    // The PvD response advertised no auth block for this proxy at all, yet the
    // proxy issued a challenge. The proxy and its own PvD config disagree.
    return terminal(Decision::kNoCredentialsNeeded,
                    "no_auth_config_advertised");
  }

  if (matched_proxy->auth->type != AuthType::kProfileBearerToken) {
    // An auth block exists but does not ask for a bearer token, so there is
    // nothing for us to fetch.
    //
    // TODO(crbug.com/542666426): This cannot currently distinguish an explicit
    // "none" from a type string this client failed to recognize, because
    // ParseAuthType() maps every unrecognized value to AuthType::kNone. Telling
    // a deliberate no-auth route apart from a policy typo requires preserving
    // the parse failure in ProxyAuthConfig first.
    return terminal(Decision::kNoCredentialsNeeded,
                    "auth_type_not_bearer_token");
  }

  if (GetForcedDisguisedErrorCode().has_value() ||
      IsDisguisedErrorRealm(auth_info.realm)) {
    return terminal(Decision::kDisguisedError);
  }

  match.decision = Decision::kNeedsCredentials;
  RecordDecision(Decision::kNeedsCredentials);
  match.endpoint = std::move(matched_proxy);
  match.first_auth_attempt = first_auth_attempt;
  return match;
}

void EnterpriseProxyService::FetchProxyAuthCredentials(
    ProxyAuthChallengeMatch match,
    ProxyAuthChallengeCallback callback) {
  CHECK(match.decision == ProxyAuthChallengeMatch::Decision::kNeedsCredentials);
  CHECK(match.endpoint.has_value());

  // With no callback there is nobody to deliver a result to, so there is no
  // work worth starting. This leaves `match` exactly as if the caller had
  // dropped it: one missing histogram sample and an unterminated NetLog source,
  // which ClassifyProxyAuthChallenge() already documents as safe.
  if (!callback) {
    return;
  }

  const base::TimeTicks start_time = base::TimeTicks::Now();

  // Simulate the identity layer reporting an unusable account. This sits here,
  // after the null-callback check, rather than in ClassifyProxyAuthChallenge(),
  // so that a forced sign-in travels the same path as a real one: there is no
  // way to know before the fetch that an account is missing or rejected, so a
  // synchronous verdict would exercise code that production never reaches.
  if (ShouldForceSignInRequired()) {
    RecordOutcomeAndRun(std::move(callback),
                        CredentialFetchOutcome::kSignInRequired, std::nullopt,
                        match.net_log, start_time, "forced_sign_in_required");
    return;
  }

  // `ClassifyProxyAuthChallenge()` only emits `kNeedsCredentials` for HTTPS
  // proxies; enforce that invariant here so `proxy_url` below never fabricates
  // an `https://` scheme for a non-HTTPS proxy endpoint.
  CHECK(match.endpoint->proxy_chain.First().is_https());
  const ProxyAuthEndpointKey key = MakeAuthEndpointKey(*match.endpoint);
  bool is_invalidation_retry = false;

  if (!match.first_auth_attempt) {
    if (PendingAuthRequest* coalesced_request =
            FindCoalesceableAuthRequest(key, /*is_retry=*/true)) {
      coalesced_request->callbacks.push_back(
          {std::move(callback), match.net_log, start_time});
      return;
    }
    if (IsInvalidationCooldownActive(key, start_time)) {
      RecordOutcomeAndRun(std::move(callback), CredentialFetchOutcome::kFailure,
                          std::nullopt, match.net_log, start_time,
                          "rejected_token_retry_exhausted");
      return;
    }
    // If retry state was cleared (e.g. policy reload or account change), there
    // is no recorded token to evict; treat as a normal fetch so we record the
    // delivered token without prematurely arming cooldown.
    is_invalidation_retry = HasRecordedProxyAuthToken(key);
  }

  if (!is_invalidation_retry) {
    if (PendingAuthRequest* coalesced_request =
            FindCoalesceableAuthRequest(key, /*is_retry=*/false)) {
      coalesced_request->callbacks.push_back(
          {std::move(callback), match.net_log, start_time});
      return;
    }
  }

  std::string invalidated_token;
  if (is_invalidation_retry) {
    invalidated_token = InvalidateLastDeliveredToken(key, start_time);
  }
  const uint64_t invalidation_generation = GetInvalidationGeneration(key);

  auto request = std::make_unique<PendingAuthRequest>(
      std::move(callback), match.net_log, start_time, *match.endpoint,
      is_invalidation_retry, std::move(invalidated_token),
      invalidation_generation);
  PendingAuthRequest* request_ptr = request.get();
  pending_auth_requests_.push_back(std::move(request));

  GURL proxy_url(base::StrCat({"https://", key.proxy_host_port.ToString()}));

  auth_service_->FetchAccessToken(
      key.scope, proxy_url,
      base::BindOnce(&EnterpriseProxyService::OnProxyAuthTokenFetched,
                     weak_ptr_factory_.GetWeakPtr(), request_ptr));
}

void EnterpriseProxyService::Shutdown() {
  // Destroying the requests flushes their callbacks with
  // `CredentialFetchOutcome::kFailure`; tag them first so NetLog distinguishes
  // an orderly shutdown from other teardown.
  for (auto& request : pending_auth_requests_) {
    request->destruction_failure_reason = "service_shutdown";
  }
  pending_auth_requests_.clear();
  proxy_auth_retry_states_.clear();

  // No pending request can be resolved after this point, so drop any
  // outstanding token-fetch or flush callbacks rather than letting them run
  // against a shut-down service.
  ResetPendingFlushState();
  weak_ptr_factory_.InvalidateWeakPtrs();

  pref_change_registrar_.RemoveAll();
  if (network_pause_start_time_.has_value()) {
    // Close any open network pause event if refreshes or a post-refresh flush
    // were in progress.
    EndNetworkPause();
  }
  refreshing_managers_.clear();
  active_proxy_endpoints_.clear();
  flush_proxy_state_callback_.Reset();
  provisioning_domain_observations_.RemoveAllObservations();
  provisioning_domain_managers_.clear();
  auth_service_observation_.Reset();
  NotifyObserversOfDestruction();
}

void EnterpriseProxyService::UpdateManagerRefreshStateAndCache(
    ProxyProvisioningDomainManager* domain_manager) {
  if (domain_manager->is_refresh_in_progress()) {
    refreshing_managers_.insert(domain_manager);
  } else {
    refreshing_managers_.erase(domain_manager);
  }

  // Isolated Mode uses an ephemeral OTR overlay pref store; skip writing to
  // the persisted config cache.
  if (auth_service_->is_isolated_mode()) {
    return;
  }

  // Only persist valid or refresh-needed states; do not overwrite previously
  // cached configurations with in-flight fetches or transient/recoverable
  // failure states, while evicting entries whose routes were explicitly
  // cleared.
  const ProvisioningDomainProxyConfig::State state = domain_manager->state();
  if (state == ProvisioningDomainProxyConfig::State::kValid ||
      state == ProvisioningDomainProxyConfig::State::kRefreshNeeded) {
    std::string policy_hash = ComputePolicyHash(domain_manager->policy());
    if (!policy_hash.empty()) {
      ScopedDictPrefUpdate update(pref_service_,
                                  kProvisioningDomainProxyConfigs);
      update->Set(policy_hash, domain_manager->ToDict());
    }
  } else if (domain_manager->ShouldEvictCachedConfig()) {
    std::string policy_hash = ComputePolicyHash(domain_manager->policy());
    if (!policy_hash.empty() &&
        pref_service_->GetDict(kProvisioningDomainProxyConfigs)
            .contains(policy_hash)) {
      ScopedDictPrefUpdate update(pref_service_,
                                  kProvisioningDomainProxyConfigs);
      update->Remove(policy_hash);
    }
  }
}

void EnterpriseProxyService::OnProvisioningDomainStateChanged(
    ProxyProvisioningDomainManager* domain_manager) {
  const bool was_paused = network_pause_start_time_.has_value();
  UpdateManagerRefreshStateAndCache(domain_manager);
  const bool had_domains_pending_initial_rules = std::exchange(
      has_domains_pending_initial_rules_, HasDomainsPendingInitialRules());
  const bool pending_initial_rules_changed =
      has_domains_pending_initial_rules_ != had_domains_pending_initial_rules;

  if (is_batch_refresh_starting_) {
    return;
  }

  if (active_flush_reason_.has_value()) {
    if (pending_initial_rules_changed) {
      observers_.Notify(&Observer::OnDynamicProxyConfigsStatusChanged);
    }
    return;
  }

  HandleRefreshStateTransition(was_paused, pending_initial_rules_changed,
                               /*routing_config_changed=*/false);
}

void EnterpriseProxyService::HandleRefreshStateTransition(
    bool was_paused,
    bool pending_initial_rules_changed,
    bool routing_config_changed) {
  if (!was_paused && !refreshing_managers_.empty()) {
    VLOG_POLICY(1, ENTERPRISE_PROXY)
        << "Enterprise proxy configuration refresh in progress; pausing "
           "network traffic.";
    BeginNetworkPause();
    NotifyDynamicRoutingStatusChanged();
    return;
  }

  if (!refreshing_managers_.empty()) {
    if (pending_initial_rules_changed) {
      // Unlike the dynamic routing overlay observers, `Observer`s also track
      // whether domains are pending their initial rules, which can change while
      // other domains still refresh, e.g. when the last domain without cached
      // rules gets them while a domain with cached rules still refreshes.
      observers_.Notify(&Observer::OnDynamicProxyConfigsStatusChanged);
    }
    return;
  }

  // Defer endpoint-diff flushes until all sibling domain managers finish
  // refreshing so `CloseAllConnections()` cannot abort an in-flight PvD fetch.
  // Compute changed chains and finish flushing before unpausing because
  // `ProxyConfigClient` and `NetworkContext` use separate Mojo pipes; unpausing
  // first would let resumed navigations hit stale `HttpAuthCache` entries or
  // get aborted with `net::ERR_ABORTED` when `CloseAllConnections()` arrives.
  if (!was_paused) {
    FlushProxyState(FlushReason::kEndpointChanged);
    if (routing_config_changed) {
      NotifyDynamicRoutingStatusChanged();
    } else if (pending_initial_rules_changed) {
      observers_.Notify(&Observer::OnDynamicProxyConfigsStatusChanged);
    }
    return;
  }

  if (!FlushProxyState(FlushReason::kPostRefresh)) {
    FinishNetworkPauseAndNotify();
  }
}

void EnterpriseProxyService::OnNetworkChanged(
    net::NetworkChangeNotifier::ConnectionType type) {
  if (type != net::NetworkChangeNotifier::CONNECTION_NONE) {
    if (!provisioning_domain_managers_.empty()) {
      VLOG_POLICY(1, ENTERPRISE_PROXY)
          << "Network connection changed; refreshing all provisioning domains.";
    }
    ForceRefreshAllConfigsWithTrigger(
        ProvisioningDomainRefreshTrigger::kNetworkChange);
  }
}

void EnterpriseProxyService::OnAccountStateChanged(
    EnterpriseNetworkAuthService::AccountStateChangeReason reason) {
  proxy_auth_retry_states_.clear();
  // Flush cached proxy credentials and open tunnels before refreshing when the
  // primary account changes or its credentials become invalid, since active
  // routes and headers may stay unchanged or be cleared synchronously.
  if (ShouldFlushProxyStateForAccountChange(reason) &&
      FlushProxyState(FlushReason::kAccountChange)) {
    return;
  }

  ForceRefreshAllConfigsWithTrigger(
      ProvisioningDomainRefreshTrigger::kAccountChange);
}

void EnterpriseProxyService::ResetPendingFlushState() {
  flush_weak_factory_.InvalidateWeakPtrs();
  active_flush_reason_.reset();
  pending_refresh_trigger_.reset();
  pending_policy_recreate_ = false;
}

void EnterpriseProxyService::ForceRefreshAllConfigs() {
  ForceRefreshAllConfigsWithTrigger(ProvisioningDomainRefreshTrigger::kManual);
}

void EnterpriseProxyService::ForceRefreshAllConfigsWithTrigger(
    ProvisioningDomainRefreshTrigger trigger) {
  if (is_batch_refresh_starting_ ||
      active_flush_reason_ == FlushReason::kAccountChange) {
    // A batch refresh is already iterating over all managers, or an upfront
    // account-change flush is in flight and will start a fresh
    // `kAccountChange` refresh once `CloseAllConnections()` completes.
    return;
  }
  if (active_flush_reason_ == FlushReason::kPostRefresh) {
    // Defer new fetches while `CloseAllConnections()` is in flight so the flush
    // cannot abort the newly started PvD requests.
    pending_refresh_trigger_ = trigger;
    return;
  }
  if (provisioning_domain_managers_.empty()) {
    return;
  }
  if (trigger == ProvisioningDomainRefreshTrigger::kAccountChange) {
    VLOG_POLICY(1, ENTERPRISE_PROXY)
        << "Account state changed; refreshing all provisioning domains.";
  }

  const bool was_paused = network_pause_start_time_.has_value();
  const net::ProxyConfig::DynamicRoutingConfig old_routing_config =
      GetDynamicRoutingConfig();
  const bool had_domains_pending_initial_rules =
      has_domains_pending_initial_rules_;

  // Defer pause/flush finalization until every domain manager in the batch has
  // been kicked off. Otherwise, a manager that fails synchronously (e.g. OAuth
  // `kNoPrimaryAccount` or `kInvalidCredentials`) would see an empty
  // `refreshing_managers_` before sibling managers start, prematurely unpausing
  // traffic and snapshotting unupdated siblings into `active_proxy_endpoints_`.
  {
    base::AutoReset<bool> batch_guard(&is_batch_refresh_starting_, true);
    for (auto& manager : provisioning_domain_managers_) {
      manager->ForceRefresh(trigger);
    }
  }

  const bool pending_initial_rules_changed =
      has_domains_pending_initial_rules_ != had_domains_pending_initial_rules;
  const bool routing_config_changed =
      GetDynamicRoutingConfig() != old_routing_config;
  HandleRefreshStateTransition(was_paused, pending_initial_rules_changed,
                               routing_config_changed);
}

void EnterpriseProxyService::BeginNetworkPause() {
  CHECK(!network_pause_start_time_.has_value());
  network_pause_start_time_ = base::TimeTicks::Now();
  net_log_.BeginEvent(net::NetLogEventType::ENTERPRISE_PROXY_NETWORK_PAUSE);
}

void EnterpriseProxyService::EndNetworkPause() {
  CHECK(network_pause_start_time_.has_value());
  base::UmaHistogramMediumTimes(
      "Enterprise.SecureGateway.NetworkPause.Duration",
      base::TimeTicks::Now() -
          *std::exchange(network_pause_start_time_, std::nullopt));
  net_log_.EndEvent(net::NetLogEventType::ENTERPRISE_PROXY_NETWORK_PAUSE);
}

void EnterpriseProxyService::FinishNetworkPauseAndNotify() {
  LOG_POLICY(INFO, ENTERPRISE_PROXY)
      << "Enterprise proxy configuration refresh completed ("
      << GetDynamicRoutingConfig().routing_rules.size()
      << " active routing rule(s)).";
  EndNetworkPause();
  NotifyDynamicRoutingStatusChanged();
}

base::DictValue EnterpriseProxyService::GetDebugInfo() const {
  base::DictValue dict;
  dict.Set("is_refresh_in_progress", IsRefreshInProgress());
  dict.Set("refreshing_configs_count",
           static_cast<int>(refreshing_managers_.size()));

  base::ListValue domains_list;
  for (const auto& manager : provisioning_domain_managers_) {
    domains_list.Append(manager->ToDict());
  }
  dict.Set("domains", std::move(domains_list));
  return dict;
}

void EnterpriseProxyService::OnPolicyPrefChanged() {
  if (active_flush_reason_.has_value()) {
    // Defer recreating managers while `CloseAllConnections()` is in flight so
    // the pending flush cannot abort newly started initial PvD fetches.
    pending_policy_recreate_ = true;
    return;
  }
  const base::ListValue& policy_domains =
      pref_service_->GetList(kProxyProvisioningDomains);

  RecreateProvisioningDomainManagers(policy_domains);
}

void EnterpriseProxyService::RecreateProvisioningDomainManagers(
    const base::ListValue& policy_domains) {
  const net::ProxyConfig::DynamicRoutingConfig old_routing_config =
      GetDynamicRoutingConfig();
  if (!provisioning_domain_managers_.empty() || !policy_domains.empty()) {
    LOG_POLICY(INFO, ENTERPRISE_PROXY)
        << "ProxyProvisioningDomains policy updated with "
        << policy_domains.size() << " domain(s).";
  }

  ResetPendingFlushState();

  // If managers were currently refreshing (or waiting for a post-refresh
  // flush), close the pause NetLog event before destroying them, since manager
  // destruction does not trigger OnProvisioningDomainStateChanged.
  if (network_pause_start_time_.has_value()) {
    EndNetworkPause();
  }
  refreshing_managers_.clear();
  proxy_auth_retry_states_.clear();
  provisioning_domain_observations_.RemoveAllObservations();
  provisioning_domain_managers_.clear();

  // Isolated Mode uses an OTR OverlayUserPrefStore that falls through to the
  // regular profile's prefs; skip reading or pruning the persisted cache so
  // Isolated Mode does not inherit the regular profile's cached routes.
  const bool is_isolated_mode = auth_service_->is_isolated_mode();
  const base::DictValue* cached_configs_dict =
      is_isolated_mode
          ? nullptr
          : &pref_service_->GetDict(kProvisioningDomainProxyConfigs);

  std::set<std::string> active_policy_hashes;

  for (const auto& domain_val : policy_domains) {
    const base::DictValue* matching_cached_config =
        FindMatchingCachedConfig(domain_val, cached_configs_dict);
    auto manager = std::make_unique<ProxyProvisioningDomainManager>(
        domain_val, matching_cached_config, auth_service_,
        url_loader_factory_callback_);
    if (!is_isolated_mode) {
      std::string policy_hash = ComputePolicyHash(manager->policy());
      if (!policy_hash.empty()) {
        active_policy_hashes.insert(std::move(policy_hash));
      }
    }
    ProxyProvisioningDomainManager* manager_ptr = manager.get();
    provisioning_domain_observations_.AddObservation(manager_ptr);
    provisioning_domain_managers_.push_back(std::move(manager));
    UpdateManagerRefreshStateAndCache(manager_ptr);
  }

  if (!refreshing_managers_.empty()) {
    VLOG_POLICY(1, ENTERPRISE_PROXY)
        << "Enterprise proxy configuration refresh in progress; pausing "
           "network traffic.";
    BeginNetworkPause();
  }

  // Prune cache entries for policy hashes that are no longer configured.
  if (!is_isolated_mode) {
    ScopedDictPrefUpdate update(pref_service_, kProvisioningDomainProxyConfigs);
    update->EraseIf([&](const auto& entry) {
      return !active_policy_hashes.contains(entry.first);
    });
  }

  const net::ProxyConfig::DynamicRoutingConfig new_routing_config =
      GetDynamicRoutingConfig();
  if (new_routing_config.routing_rules != old_routing_config.routing_rules) {
    LOG_POLICY(INFO, ENTERPRISE_PROXY)
        << "Dynamic proxy routing configuration updated ("
        << new_routing_config.routing_rules.size()
        << " active routing rule(s)).";
  }
  const bool had_domains_pending_initial_rules = std::exchange(
      has_domains_pending_initial_rules_, HasDomainsPendingInitialRules());
  // Dispatch any proxy state flush before notifying observers so the
  // `NetworkContext` flush IPC is sent before `ProxyConfigClient` updates.
  // When refreshes are in progress, `FlushProxyState(kEndpointChanged)` is a
  // no-op so disk-restored endpoints are intentionally not snapshotted:
  // `HttpAuthCache` and socket pools are in-memory only and
  // `BeginNetworkPause()` holds traffic until the initial refresh finishes, so
  // pre-snapshotting would trigger spurious
  // `CloseAllConnections(net::ERR_ABORTED)` calls on cold startup (aborting
  // unrelated startup traffic) whenever a config rotated offline or startup
  // failed.
  FlushProxyState(FlushReason::kEndpointChanged);
  if (new_routing_config != old_routing_config) {
    NotifyDynamicRoutingStatusChanged();
  } else if (has_domains_pending_initial_rules_ !=
             had_domains_pending_initial_rules) {
    // Unlike the dynamic routing overlay observers, `Observer`s also track
    // whether domains are pending their initial rules, which can change without
    // changing the routing config, e.g. when the policy is removed while every
    // domain waits in `kFailedTransient` for a retry.
    observers_.Notify(&Observer::OnDynamicProxyConfigsStatusChanged);
  }
}

EnterpriseProxyService::ActiveProxyEndpointsMap
EnterpriseProxyService::CollectActiveProxyEndpoints() const {
  ActiveProxyEndpointsMap result;
  for (const auto& domain_manager : provisioning_domain_managers_) {
    if (domain_manager->state() ==
        ProvisioningDomainProxyConfig::State::kFailedPermanent) {
      continue;
    }
    CollectConfigProxyEndpoints(domain_manager->fetched_config(), result);
  }
  return result;
}

void EnterpriseProxyService::CollectConfigProxyEndpoints(
    const ProvisioningDomainProxyConfig& config,
    ActiveProxyEndpointsMap& endpoints) const {
  for (const auto& rule : config.routing_rules) {
    for (const std::string& proxy_id : rule.proxies) {
      const ProvisioningDomainProxyConfig::ProxyEndpoint* endpoint =
          FindActiveProxyEndpoint(config, proxy_id);
      if (!endpoint) {
        continue;
      }
      EndpointAuthSnapshot snapshot{
          .auth = endpoint->auth,
          .resolved_extra_headers =
              auth_service_->ResolveExtraHeaders(endpoint->extra_headers)
                  .ToString(),
      };
      auto& snapshots = endpoints[endpoint->proxy_chain];
      if (!std::ranges::contains(snapshots, snapshot)) {
        snapshots.push_back(std::move(snapshot));
      }
    }
  }
}

base::flat_set<net::ProxyChain>
EnterpriseProxyService::ConsumeChangedProxyEndpoints() {
  ActiveProxyEndpointsMap new_endpoints = CollectActiveProxyEndpoints();
  base::flat_set<net::ProxyChain> chains_to_flush;
  for (const auto& [proxy_chain, old_chain_endpoints] :
       active_proxy_endpoints_) {
    auto new_it = new_endpoints.find(proxy_chain);
    if (new_it == new_endpoints.end() ||
        new_it->second != old_chain_endpoints) {
      chains_to_flush.insert(proxy_chain);
    }
  }
  active_proxy_endpoints_ = std::move(new_endpoints);
  return chains_to_flush;
}

base::flat_set<net::ProxyChain>
EnterpriseProxyService::CollectActiveAuthenticatedProxyChains() const {
  base::flat_set<net::ProxyChain> chains;
  auto collect_authenticated =
      [&chains](const ActiveProxyEndpointsMap& endpoints) {
        for (const auto& [proxy_chain, snapshots] : endpoints) {
          if (std::ranges::any_of(
                  snapshots, [](const EndpointAuthSnapshot& snapshot) {
                    return snapshot.auth.has_value() &&
                           snapshot.auth->type == AuthType::kProfileBearerToken;
                  })) {
            chains.insert(proxy_chain);
          }
        }
      };
  collect_authenticated(active_proxy_endpoints_);
  collect_authenticated(CollectActiveProxyEndpoints());
  return chains;
}

bool EnterpriseProxyService::FlushProxyState(FlushReason reason) {
  base::flat_set<net::ProxyChain> chains_to_flush;
  switch (reason) {
    case FlushReason::kEndpointChanged:
      if (IsRefreshInProgress()) {
        return false;
      }
      chains_to_flush = ConsumeChangedProxyEndpoints();
      break;

    case FlushReason::kPostRefresh:
      CHECK(!active_flush_reason_.has_value());
      CHECK(network_pause_start_time_.has_value());
      chains_to_flush = ConsumeChangedProxyEndpoints();
      break;

    case FlushReason::kAccountChange:
      chains_to_flush = CollectActiveAuthenticatedProxyChains();
      break;
  }

  if (chains_to_flush.empty() || !flush_proxy_state_callback_) {
    return false;
  }

  if (reason == FlushReason::kEndpointChanged) {
    flush_proxy_state_callback_.Run(ExtractProxyOrigins(chains_to_flush),
                                    base::DoNothing());
    return true;
  }

  // Tracked flushes (`kPostRefresh` and `kAccountChange`) keep network traffic
  // paused until `CloseAllConnections()` completes, then drive the next step in
  // `OnFlushComplete()`.
  // TODO(crbug.com/598177261): Verify Desktop web sign-in/switch behavior with
  // an active authenticated route and switch `FlushProfileProxyState()` to a
  // proxy-scoped active connection-closing API so non-proxied connections (such
  // as Gaia) are unaffected.
  flush_weak_factory_.InvalidateWeakPtrs();
  active_flush_reason_ = reason;
  base::WeakPtr<EnterpriseProxyService> weak_this =
      flush_weak_factory_.GetWeakPtr();

  if (reason == FlushReason::kAccountChange) {
    pending_refresh_trigger_.reset();
    // Cancel in-flight refreshes before flushing so `CloseAllConnections()`
    // neither aborts old fetches nor races with newly started ones.
    for (auto& manager : provisioning_domain_managers_) {
      manager->CancelRefresh();
    }
    // Clear the endpoint snapshot so the post-flush refresh does not trigger a
    // redundant second flush once routes are cleared or replaced.
    active_proxy_endpoints_.clear();
    if (!network_pause_start_time_.has_value()) {
      BeginNetworkPause();
      NotifyDynamicRoutingStatusChanged();
    }
    if (!weak_this) {
      return true;
    }
  }

  flush_proxy_state_callback_.Run(
      ExtractProxyOrigins(chains_to_flush),
      base::BindOnce(&EnterpriseProxyService::OnFlushComplete,
                     std::move(weak_this), reason));
  return true;
}

void EnterpriseProxyService::OnFlushComplete(FlushReason completed_reason) {
  CHECK(active_flush_reason_ == completed_reason);

  if (std::exchange(pending_policy_recreate_, false)) {
    // Keep `active_flush_reason_` set until
    // `RecreateProvisioningDomainManagers()` snapshots `old_routing_config`
    // (with `is_update_in_progress == true`), so routing observers are notified
    // even if the recreated policy leaves the service unpaused with identical
    // routing rules.
    RecreateProvisioningDomainManagers(
        pref_service_->GetList(kProxyProvisioningDomains));
    return;
  }

  active_flush_reason_.reset();

  switch (completed_reason) {
    case FlushReason::kAccountChange:
      ForceRefreshAllConfigsWithTrigger(
          ProvisioningDomainRefreshTrigger::kAccountChange);
      if (!IsRefreshInProgress() && network_pause_start_time_.has_value()) {
        FinishNetworkPauseAndNotify();
      }
      return;

    case FlushReason::kPostRefresh:
      // Consume any deferred full refresh before checking
      // `refreshing_managers_`, otherwise a single domain's expiration timer
      // firing mid-flush would return early and strand a pending
      // `ForceRefreshAllConfigs()` for sibling domains.
      if (std::optional<ProvisioningDomainRefreshTrigger> trigger =
              std::exchange(pending_refresh_trigger_, std::nullopt)) {
        ForceRefreshAllConfigsWithTrigger(*trigger);
        if (!network_pause_start_time_.has_value() || IsRefreshInProgress()) {
          return;
        }
      }

      if (!refreshing_managers_.empty()) {
        return;
      }

      // Re-check for endpoint or resolved-header changes (e.g. from a domain
      // refresh that completed while this flush was in flight).
      if (FlushProxyState(FlushReason::kPostRefresh)) {
        return;
      }

      FinishNetworkPauseAndNotify();
      return;

    case FlushReason::kEndpointChanged:
      NOTREACHED();
  }
}

void EnterpriseProxyService::NotifyDynamicRoutingStatusChanged() {
  observers_.Notify(&Observer::OnDynamicProxyConfigsStatusChanged);
  dynamic_routing_overlay_observers_.Notify(
      &proxy_config::DynamicRoutingOverlayProvider::Observer::
          OnDynamicRoutingOverlayChanged);
}

void EnterpriseProxyService::NotifyObserversOfDestruction() {
  observers_.Notify(&Observer::OnEnterpriseProxyServiceDestroyed);
  observers_.Clear();
  dynamic_routing_overlay_observers_.Notify(
      &proxy_config::DynamicRoutingOverlayProvider::Observer::
          OnDynamicRoutingOverlayProviderDestroyed);
}

std::string EnterpriseProxyService::BuildBasicAuthUsername(
    const std::vector<ProxyExtraHeader>& proxy_headers) const {
  net::HttpRequestHeaders resolved_proxy_headers =
      auth_service_->ResolveExtraHeaders(proxy_headers);
  if (user_agent_.has_value()) {
    // Secure Gateway matches the key case-sensitively, and `SetHeader()` would
    // keep the casing of a PvD entry, so that entry is removed first.
    resolved_proxy_headers.RemoveHeader(kUserAgentCredentialKey);
    resolved_proxy_headers.SetHeader(kUserAgentCredentialKey, *user_agent_);
  }

  std::vector<std::string> query_params;
  for (const auto& [key, val] : resolved_proxy_headers.GetHeaderVector()) {
    std::string escaped_key = base::EscapeQueryParamValue(key, true);
    std::string escaped_val = base::EscapeQueryParamValue(val, true);
    query_params.push_back(escaped_key + "=" + escaped_val);
  }
  return base::JoinString(query_params, "&");
}

// static
EnterpriseProxyService::ProxyAuthEndpointKey
EnterpriseProxyService::MakeAuthEndpointKey(
    const ProvisioningDomainProxyConfig::ProxyEndpoint& endpoint) {
  return ProxyAuthEndpointKey{endpoint.auth->scope,
                              endpoint.proxy_chain.First().host_port_pair()};
}

EnterpriseProxyService::PendingAuthRequest*
EnterpriseProxyService::FindCoalesceableAuthRequest(
    const ProxyAuthEndpointKey& key,
    bool is_retry) {
  PendingAuthRequest* coalesced_request = nullptr;
  for (const auto& req : pending_auth_requests_) {
    if (MakeAuthEndpointKey(req->proxy_endpoint) != key) {
      continue;
    }
    if (is_retry && !req->is_invalidation_retry) {
      continue;
    }
    coalesced_request = req.get();
    if (req->is_invalidation_retry) {
      break;
    }
  }
  return coalesced_request;
}

bool EnterpriseProxyService::IsInvalidationCooldownActive(
    const ProxyAuthEndpointKey& key,
    base::TimeTicks now) const {
  auto state_it = proxy_auth_retry_states_.find(key);
  if (state_it == proxy_auth_retry_states_.end() ||
      !state_it->second.last_invalidation_time.has_value()) {
    return false;
  }
  return (now - *state_it->second.last_invalidation_time) <
         kProxyAuthTokenInvalidationCooldown;
}

bool EnterpriseProxyService::HasRecordedProxyAuthToken(
    const ProxyAuthEndpointKey& key) const {
  auto state_it = proxy_auth_retry_states_.find(key);
  return state_it != proxy_auth_retry_states_.end() &&
         !state_it->second.last_delivered_token.empty();
}

uint64_t EnterpriseProxyService::GetInvalidationGeneration(
    const ProxyAuthEndpointKey& key) const {
  auto state_it = proxy_auth_retry_states_.find(key);
  return state_it != proxy_auth_retry_states_.end()
             ? state_it->second.invalidation_generation
             : 0;
}

std::string EnterpriseProxyService::InvalidateLastDeliveredToken(
    const ProxyAuthEndpointKey& key,
    base::TimeTicks now) {
  auto state_it = proxy_auth_retry_states_.find(key);
  if (state_it == proxy_auth_retry_states_.end() ||
      state_it->second.last_delivered_token.empty()) {
    return std::string();
  }
  state_it->second.last_invalidation_time = now;
  ++state_it->second.invalidation_generation;
  auth_service_->InvalidateAccessToken(key.scope,
                                       state_it->second.last_delivered_token);
  return state_it->second.last_delivered_token;
}

void EnterpriseProxyService::ClearInvalidationStateIfUnchanged(
    const ProxyAuthEndpointKey& key,
    uint64_t expected_invalidation_generation) {
  auto state_it = proxy_auth_retry_states_.find(key);
  if (state_it != proxy_auth_retry_states_.end() &&
      state_it->second.invalidation_generation ==
          expected_invalidation_generation) {
    state_it->second.last_delivered_token.clear();
    state_it->second.last_invalidation_time.reset();
  }
}

void EnterpriseProxyService::RecordDeliveredProxyAuthToken(
    const ProxyAuthEndpointKey& key,
    const PendingAuthRequest& request,
    const std::string& access_token) {
  ProxyAuthRetryState& state = proxy_auth_retry_states_[key];
  if (request.invalidation_generation < state.invalidation_generation) {
    return;
  }
  state.last_delivered_token = access_token;
  if (request.is_invalidation_retry) {
    state.last_invalidation_time = base::TimeTicks::Now();
  }
}

void EnterpriseProxyService::OnProxyAuthTokenFetched(
    PendingAuthRequest* request,
    AccessTokenResult token_result) {
  auto it =
      std::find_if(pending_auth_requests_.begin(), pending_auth_requests_.end(),
                   [request](const std::unique_ptr<PendingAuthRequest>& r) {
                     return r.get() == request;
                   });
  // A request only leaves `pending_auth_requests_` here or during teardown,
  // and teardown invalidates the weak pointer bound to this callback, so the
  // request must still be present.
  CHECK(it != pending_auth_requests_.end());
  std::unique_ptr<PendingAuthRequest> owned_request = std::move(*it);
  pending_auth_requests_.erase(it);

  const ProxyAuthEndpointKey key =
      MakeAuthEndpointKey(owned_request->proxy_endpoint);

  if (!token_result.has_value()) {
    const CredentialFetchOutcome outcome =
        TokenFetchErrorToOutcome(token_result.error());
    if (owned_request->is_invalidation_retry &&
        outcome == CredentialFetchOutcome::kSignInRequired) {
      // Clear cooldown and stale token so immediate retries (e.g. WebKit
      // retry-after-cancel, crbug.com/559132741) keep surfacing
      // `kSignInRequired` without re-invalidating.
      ClearInvalidationStateIfUnchanged(key,
                                        owned_request->invalidation_generation);
    }
    owned_request->ResolveAll(outcome, std::nullopt,
                              TokenFetchErrorToString(token_result.error()));
    return;
  }

  std::string access_token = std::move(*token_result);
  if (owned_request->MatchesInvalidatedToken(access_token)) {
    // Platform token caches (Android GMSCore, crbug.com/40637583, or iOS SSO)
    // may still return the evicted token on an immediate retry.
    //
    // Fail closed to break retry loops without modifying shared Signin code.
    owned_request->ResolveAll(CredentialFetchOutcome::kFailure, std::nullopt,
                              "same_token_after_invalidation");
    return;
  }

  RecordDeliveredProxyAuthToken(key, *owned_request, access_token);

  std::string username =
      BuildBasicAuthUsername(owned_request->proxy_endpoint.extra_headers);
  net::AuthCredentials credentials(base::UTF8ToUTF16(username),
                                   base::UTF8ToUTF16(access_token));
  owned_request->ResolveAll(CredentialFetchOutcome::kSuccess, credentials);
}

}  // namespace enterprise_net
