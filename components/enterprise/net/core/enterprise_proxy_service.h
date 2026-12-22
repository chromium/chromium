// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ENTERPRISE_NET_CORE_ENTERPRISE_PROXY_SERVICE_H_
#define COMPONENTS_ENTERPRISE_NET_CORE_ENTERPRISE_PROXY_SERVICE_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/scoped_multi_source_observation.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/values.h"
#include "components/enterprise/net/core/enterprise_network_auth_service.h"
#include "components/enterprise/net/core/proxy_provisioning_domain_manager.h"
#include "components/enterprise/net/core/types.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/proxy_config/dynamic_routing_overlay_provider.h"
#include "net/base/auth.h"
#include "net/base/host_port_pair.h"
#include "net/base/network_change_notifier.h"
#include "net/base/proxy_chain.h"
#include "net/http/http_response_headers.h"
#include "net/log/net_log_with_source.h"
#include "url/gurl.h"

class PrefService;

namespace net {
class NetLog;
}  // namespace net

namespace network {
class SharedURLLoaderFactory;
}  // namespace network

namespace url {
class Origin;
}  // namespace url

namespace enterprise_net {

// State-machine service responsible for managing multiple
// ProxyProvisioningDomainManager, each of which maintain up-to-date proxy
// configurations fetched from their configured Provisioning Domain (PvD).
class EnterpriseProxyService
    : public KeyedService,
      public proxy_config::DynamicRoutingOverlayProvider,
      public ProxyProvisioningDomainManager::Observer,
      public net::NetworkChangeNotifier::NetworkChangeObserver,
      public EnterpriseNetworkAuthService::Observer {
 public:
  class Observer : public base::CheckedObserver {
   public:
    // Called when dynamic proxy route status changes (e.g. refresh starts or
    // completes, dynamic routing rules update, or
    // `HasDomainsPendingInitialRules()` changes).
    virtual void OnDynamicProxyConfigsStatusChanged() = 0;

    // Called during `Shutdown()` or destruction, used by non-keyed service
    // classes to maintain lifetime and reset their `base::ScopedObservation`
    // before the service is destroyed.
    virtual void OnEnterpriseProxyServiceDestroyed() {}
  };

  using GetURLLoaderFactoryCallback =
      base::RepeatingCallback<scoped_refptr<network::SharedURLLoaderFactory>()>;

  // Callback invoked to clear cached proxy HTTP authentication credentials for
  // `proxy_origins` (when non-empty) and close active/idle connections in the
  // profile's NetworkContext(s). Implementations MUST always invoke
  // `done_callback` (including on early-return or disconnect paths, e.g. via
  // `mojo::WrapCallbackWithDefaultInvokeIfNotRun`); dropping `done_callback`
  // would leave network traffic paused indefinitely for tracked flushes.
  using FlushProxyStateCallback =
      base::RepeatingCallback<void(const std::vector<url::Origin>&,
                                   base::OnceClosure)>;

  // Minimum interval between consecutive OAuth access-token cache invalidations
  // for the same proxy endpoint and scope after a 407 rejection. Prevents
  // looping retries when the proxy continues rejecting freshly minted tokens,
  // while still allowing later revocations to trigger a fresh retry.
  static constexpr base::TimeDelta kProxyAuthTokenInvalidationCooldown =
      base::Seconds(30);

  // Outcome of the asynchronous credential fetch. Exists only for a
  // `kNeedsCredentials` match; every other decision is terminal on its own and
  // never produces one of these.
  //
  // LINT.IfChange(CredentialFetchOutcome)
  enum class CredentialFetchOutcome {
    // A token was acquired and credentials are attached.
    kSuccess = 0,
    // The token fetch failed for a reason the user cannot act on.
    kFailure = 1,
    // The token fetch failed because there is no primary account, or the
    // account's credentials are invalid. Distinct from `kFailure` because the
    // user can fix it by signing in.
    kSignInRequired = 2,
    kMaxValue = kSignInRequired,
  };
  // LINT.ThenChange(//tools/metrics/histograms/enums.xml:EnterpriseProxyAuthCredentialFetchOutcome)

  using ProxyAuthChallengeCallback =
      base::OnceCallback<void(CredentialFetchOutcome,
                              const std::optional<net::AuthCredentials>&,
                              const net::NetLogWithSource&)>;

  // Outcome of synchronously classifying a 407 Proxy Authentication challenge
  // against the managed dynamic routes. Produced by
  // `ClassifyProxyAuthChallenge()`.
  struct ProxyAuthChallengeMatch {
    // LINT.IfChange(ProxyAuthChallengeDecision)
    enum class Decision {
      // No applicable rule for the destination URL & proxy pair. The challenge
      // is none of this service's business and the caller should fall back to
      // its default auth handling.
      kNotApplicable = 0,
      // A matching rule explicitly specifies no auth or non-bearer auth.
      kNoCredentialsNeeded = 1,
      // The response contains a disguised error from the proxy.
      kDisguisedError = 2,
      // A bearer token is required. This is the only non-terminal decision:
      // the caller must hand the match to `FetchProxyAuthCredentials()`, which
      // produces the `CredentialFetchOutcome`. Note that a missing or rejected
      // account is not detectable here, and surfaces as
      // `CredentialFetchOutcome::kSignInRequired` instead.
      kNeedsCredentials = 3,
      kMaxValue = kNeedsCredentials,
    };
    // LINT.ThenChange(//tools/metrics/histograms/enums.xml:EnterpriseProxyAuthChallengeDecision)

    ProxyAuthChallengeMatch();
    ProxyAuthChallengeMatch(const ProxyAuthChallengeMatch&);
    ProxyAuthChallengeMatch& operator=(const ProxyAuthChallengeMatch&);
    ProxyAuthChallengeMatch(ProxyAuthChallengeMatch&&);
    ProxyAuthChallengeMatch& operator=(ProxyAuthChallengeMatch&&);
    ~ProxyAuthChallengeMatch();

    Decision decision = Decision::kNotApplicable;

    // Set if and only if `decision` is `kNeedsCredentials`.
    std::optional<ProvisioningDomainProxyConfig::ProxyEndpoint> endpoint;

    // NetLog source scoped to this challenge. Carried through to
    // `FetchProxyAuthCredentials()` so that the RECEIVED and RESOLVED events
    // share a source ID.
    net::NetLogWithSource net_log;

    // False if this request already surfaced an auth challenge (typically
    // because the proxy rejected the credentials we supplied; note that
    // `URLLoader::first_auth_attempt_` also flips to false after an earlier
    // server 401 or a 407 from another proxy on a redirect hop).
    bool first_auth_attempt = true;
  };

  // Pass `user_agent` only if the network stack sends no User-Agent header on
  // proxy CONNECT requests (iOS). It must be a valid header value.
  EnterpriseProxyService(
      PrefService* pref_service,
      EnterpriseNetworkAuthService* auth_service,
      GetURLLoaderFactoryCallback url_loader_factory_callback,
      net::NetLog* net_log = nullptr,
      std::optional<std::string> user_agent = std::nullopt,
      FlushProxyStateCallback flush_proxy_state_callback =
          base::NullCallback());

  EnterpriseProxyService(const EnterpriseProxyService&) = delete;
  EnterpriseProxyService& operator=(const EnterpriseProxyService&) = delete;

  ~EnterpriseProxyService() override;

  virtual void AddObserver(Observer* observer);
  virtual void RemoveObserver(Observer* observer);

  // Returns the list of current PvD configs with their states.
  std::vector<ProvisioningDomainProxyConfig> GetProvisioningDomainConfigs()
      const;

  // Returns true if a background refresh, post-refresh flush, or upfront
  // account-change flush is currently in progress.
  virtual bool IsRefreshInProgress() const;

  // Returns true if any managed Provisioning Domains are configured by policy.
  virtual bool HasManagedProvisioningDomains() const;

  // Returns true if any managed Provisioning Domain has no routing rules yet
  // while a refresh is in progress or while waiting in `kFailedTransient` for a
  // retry, without copying domain configurations.
  virtual bool HasDomainsPendingInitialRules() const;

  // Looks up the first matching `ProxyEndpoint` across all active Provisioning
  // Domain configs for a given `destination_url` and `proxy_chain`.
  // Returns std::nullopt if no matching endpoint is found.
  std::optional<ProvisioningDomainProxyConfig::ProxyEndpoint>
  FindMatchingProxyEndpoint(const GURL& destination_url,
                            const net::ProxyChain& proxy_chain) const;

  // Returns a dictionary containing detailed debugging information for all
  // managed Provisioning Domains and active fetch states.
  virtual base::DictValue GetDebugInfo() const;

  // Classifies a 407 Proxy Authentication challenge against the managed
  // dynamic routes. Non-HTTPS proxy challenges are always classified as
  // `kNotApplicable`.
  //
  // Emits the ENTERPRISE_PROXY_AUTH_CHALLENGE_RECEIVED NetLog event, and for
  // every terminal decision also emits ENTERPRISE_PROXY_AUTH_CHALLENGE_RESOLVED
  // and the result histogram. `kNeedsCredentials` is the sole non-terminal
  // decision; callers that receive it must pass the match to
  // `FetchProxyAuthCredentials()`, which records the terminal result. Dropping
  // a `kNeedsCredentials` match on the floor loses one histogram sample and
  // leaves an unterminated NetLog source, but is otherwise safe.
  //
  // Note that in-flight auth requests will not adjust for any config changes
  // that occur after classification is finished.
  [[nodiscard]] virtual ProxyAuthChallengeMatch ClassifyProxyAuthChallenge(
      const net::AuthChallengeInfo& auth_info,
      const GURL& destination_url,
      const scoped_refptr<net::HttpResponseHeaders>& response_headers,
      bool first_auth_attempt);

  // Fetches credentials for a `kNeedsCredentials` `match`. Takes ownership of
  // `callback` and guarantees it runs exactly once, including if this service
  // is shut down or destroyed while the fetch is in flight (in which case the
  // outcome is `CredentialFetchOutcome::kFailure`).
  //
  // A null `callback` is a no-op: no fetch is started and `match` is discarded.
  virtual void FetchProxyAuthCredentials(ProxyAuthChallengeMatch match,
                                         ProxyAuthChallengeCallback callback);

  // Forces a new fetch for all managed Provisioning Domains.
  virtual void ForceRefreshAllConfigs();

  // KeyedService:
  void Shutdown() override;

  // proxy_config::DynamicRoutingOverlayProvider:
  void AddDynamicRoutingOverlayObserver(
      proxy_config::DynamicRoutingOverlayProvider::Observer* observer) override;
  void RemoveDynamicRoutingOverlayObserver(
      proxy_config::DynamicRoutingOverlayProvider::Observer* observer) override;
  // Returns the `net::ProxyConfig::DynamicRoutingConfig` concatenated from all
  // valid active Provisioning Domain configs, with ordering strictly preserved
  // and all browser-side PvD metadata removed.
  net::ProxyConfig::DynamicRoutingConfig GetDynamicRoutingConfig()
      const override;

  // ProxyProvisioningDomainManager::Observer:
  void OnProvisioningDomainStateChanged(
      ProxyProvisioningDomainManager* domain_manager) override;

  // net::NetworkChangeNotifier::NetworkChangeObserver:
  void OnNetworkChanged(
      net::NetworkChangeNotifier::ConnectionType type) override;

  // EnterpriseNetworkAuthService::Observer:
  void OnAccountStateChanged(
      EnterpriseNetworkAuthService::AccountStateChangeReason reason) override;

 protected:
  // Protected constructor and helper for test doubles (e.g.
  // `MockEnterpriseProxyService`).
  EnterpriseProxyService();
  void NotifyDynamicRoutingStatusChanged();

 private:
  friend class EnterpriseProxyServiceTest;

  // Snapshot of the resolved auth config and extra headers for an active proxy
  // endpoint, used to detect auth or resolved-header changes across refreshes.
  struct EndpointAuthSnapshot;

  using ActiveProxyEndpointsMap =
      base::flat_map<net::ProxyChain, std::vector<EndpointAuthSnapshot>>;

  // Represents an in-flight OAuth token fetch for a proxy authentication
  // challenge, grouping callbacks for duplicate requests to the same proxy.
  struct PendingAuthRequest;

  // Identifies a `(scope, proxy)` endpoint in `proxy_auth_retry_states_` and
  // when coalescing in-flight requests.
  struct ProxyAuthEndpointKey {
    AuthScope scope = AuthScope::kNone;
    net::HostPortPair proxy_host_port;

    friend bool operator==(const ProxyAuthEndpointKey&,
                           const ProxyAuthEndpointKey&) = default;
  };

  // Strict weak ordering for storing `ProxyAuthEndpointKey` in
  // `base::flat_map`.
  struct ProxyAuthEndpointKeyLess {
    bool operator()(const ProxyAuthEndpointKey& lhs,
                    const ProxyAuthEndpointKey& rhs) const {
      return std::tie(lhs.scope, lhs.proxy_host_port) <
             std::tie(rhs.scope, rhs.proxy_host_port);
    }
  };

  // Tracks the last bearer token delivered to a proxy endpoint, when it was
  // last invalidated, and a monotonic invalidation generation so rejected-token
  // 407 retries can evict stale tokens once without looping or racing with
  // earlier in-flight fetches.
  struct ProxyAuthRetryState {
    std::string last_delivered_token;
    std::optional<base::TimeTicks> last_invalidation_time;
    uint64_t invalidation_generation = 0;
  };

  // Identifies why proxy state (`HttpAuthCache` / open tunnels) is being
  // flushed so `FlushProxyState()` and `OnFlushComplete()` can apply the
  // appropriate pause, snapshot, and follow-up refresh rules.
  enum class FlushReason {
    // Diffs active endpoints against `active_proxy_endpoints_` and dispatches a
    // fire-and-forget flush without pausing traffic. No-op while a refresh or
    // tracked flush is already in progress (the active cycle will re-diff
    // before unpausing).
    kEndpointChanged,
    // Diffs active endpoints at the end of a paused refresh cycle, keeping
    // network traffic paused until the flush completes and replaying any
    // deferred policy/refresh/diff work before unpausing.
    kPostRefresh,
    // Upfront flush on primary-account change or persistent credential
    // invalidation. Takes over any in-flight flush, cancels active refreshes,
    // clears `active_proxy_endpoints_`, ensures traffic is paused, flushes
    // active authenticated proxy chains, and starts a `kAccountChange` refresh
    // on completion.
    kAccountChange,
  };

  void OnPolicyPrefChanged();

  // Endpoint snapshot collection helpers:
  // Collects snapshots of all currently active proxy endpoints keyed by
  // `net::ProxyChain` across non-permanently-failed domain managers.
  ActiveProxyEndpointsMap CollectActiveProxyEndpoints() const;
  // Merges active proxy endpoint snapshots from `config` into `endpoints`
  // without clearing existing entries.
  void CollectConfigProxyEndpoints(const ProvisioningDomainProxyConfig& config,
                                   ActiveProxyEndpointsMap& endpoints) const;
  // Diffs the current active proxy endpoints against `active_proxy_endpoints_`,
  // updates `active_proxy_endpoints_` to the new snapshot, and returns any
  // previously active chains that were removed or whose auth/headers changed.
  base::flat_set<net::ProxyChain> ConsumeChangedProxyEndpoints();
  // Returns the union of active proxy chains with OAuth authentication
  // (`AuthType::kProfileBearerToken`) across `active_proxy_endpoints_` and any
  // live manager configs.
  base::flat_set<net::ProxyChain> CollectActiveAuthenticatedProxyChains() const;

  // Centralized proxy state flush state machine:
  // Computes affected proxy chains, updates snapshots/pause/refresh state
  // according to `reason`, and dispatches `flush_proxy_state_callback_` if
  // needed. Returns true if a flush was dispatched (for `kPostRefresh` and
  // `kAccountChange`, `OnFlushComplete()` drives the next transition).
  bool FlushProxyState(FlushReason reason);
  // Completes a tracked (`kPostRefresh` or `kAccountChange`) flush by applying
  // any deferred policy update, starting any follow-up refresh or diff flush,
  // and ending the network pause once idle.
  void OnFlushComplete(FlushReason completed_reason);
  // Invalidates pending flush callbacks and clears deferred flush/policy flags.
  void ResetPendingFlushState();

  // Provisioning domain lifecycle and refresh coordination:
  // Recreates the managed `ProxyProvisioningDomainManager` instances from the
  // "ProxyProvisioningDomains" policy list. Clears all current managers and
  // creates new ones for each policy entry.
  // TODO(crbug.com/526587734): Incorporate preference caching to restore cached
  // Provisioning Domain configs on startup and preserve/move cached configs for
  // existing domain managers across policy updates (even if their index
  // changes).
  void RecreateProvisioningDomainManagers(
      const base::ListValue& policy_domains);
  // Updates `refreshing_managers_` for `domain_manager` based on
  // `is_refresh_in_progress()`, and persists `domain_manager`'s configuration
  // to the `kProvisioningDomainProxyConfigs` pref cache when it is in a
  // cacheable state (`kValid` or `kRefreshNeeded`). Does not emit NetLog events
  // or notify observers so callers can batch updates across multiple managers.
  void UpdateManagerRefreshStateAndCache(
      ProxyProvisioningDomainManager* domain_manager);
  void ForceRefreshAllConfigsWithTrigger(
      ProvisioningDomainRefreshTrigger trigger);
  // Applies network-pause, post-refresh flush, and observer notifications after
  // a manager state change or a batch refresh loop completes.
  void HandleRefreshStateTransition(bool was_paused,
                                    bool pending_initial_rules_changed,
                                    bool routing_config_changed);

  void BeginNetworkPause();
  void EndNetworkPause();
  // Logs refresh completion, closes the network pause, and notifies observers.
  void FinishNetworkPauseAndNotify();

  static ProxyAuthEndpointKey MakeAuthEndpointKey(
      const ProvisioningDomainProxyConfig::ProxyEndpoint& endpoint);

  // Returns an in-flight request for `key` that a new challenge can attach to.
  // Retries (`is_retry`) only coalesce onto an in-flight invalidation-retry
  // fetch; normal challenges also prefer an invalidation-retry fetch if one
  // exists.
  PendingAuthRequest* FindCoalesceableAuthRequest(
      const ProxyAuthEndpointKey& key,
      bool is_retry);

  // Returns true if an invalidation retry for `key` already occurred within
  // `kProxyAuthTokenInvalidationCooldown`.
  bool IsInvalidationCooldownActive(const ProxyAuthEndpointKey& key,
                                    base::TimeTicks now) const;

  // Returns true if a non-empty delivered token is currently recorded for
  // `key`.
  bool HasRecordedProxyAuthToken(const ProxyAuthEndpointKey& key) const;

  // Returns the current monotonic invalidation generation for `key` (0 if no
  // invalidation has occurred yet).
  uint64_t GetInvalidationGeneration(const ProxyAuthEndpointKey& key) const;

  // Evicts any previously delivered token for `key` from `auth_service_`, bumps
  // `invalidation_generation`, arms the invalidation cooldown, and returns the
  // evicted token. Returns an empty string without modifying state if no token
  // is recorded.
  std::string InvalidateLastDeliveredToken(const ProxyAuthEndpointKey& key,
                                           base::TimeTicks now);

  // Clears the recorded token and cooldown for `key` if no newer invalidation
  // superseded `expected_invalidation_generation`, preserving
  // `invalidation_generation` so earlier in-flight fetches remain superseded.
  void ClearInvalidationStateIfUnchanged(
      const ProxyAuthEndpointKey& key,
      uint64_t expected_invalidation_generation);

  // Updates `proxy_auth_retry_states_` after delivering `access_token`,
  // ignoring fetches superseded by a newer invalidation generation.
  void RecordDeliveredProxyAuthToken(const ProxyAuthEndpointKey& key,
                                     const PendingAuthRequest& request,
                                     const std::string& access_token);

  // Resolves variable placeholders (e.g. `${profile_id}`, `${accept_language}`,
  // `${is_isolated_mode}`) in the proxy endpoint extra headers and formats them
  // as URL-escaped query parameters to be used as the Basic Auth username. Adds
  // `user_agent_`, if set, as `x-user-agent`, replacing any PvD entry for that
  // key regardless of its casing.
  std::string BuildBasicAuthUsername(
      const std::vector<ProxyExtraHeader>& proxy_headers) const;

  void OnProxyAuthTokenFetched(PendingAuthRequest* request,
                               AccessTokenResult token_result);

  void NotifyObserversOfDestruction();

  const raw_ptr<PrefService> pref_service_;
  const raw_ptr<EnterpriseNetworkAuthService> auth_service_;

  // Callback used to obtain a SharedURLLoaderFactory lazily when creating
  // ProvisioningDomainManagers. A callback is used instead of a static
  // SharedURLLoaderFactory pointer because Profile StoragePartition
  // initialization may not be ready at KeyedService creation time.
  GetURLLoaderFactoryCallback url_loader_factory_callback_;

  // User agent embedded in proxy credentials. A valid header value when set.
  const std::optional<std::string> user_agent_;

  FlushProxyStateCallback flush_proxy_state_callback_;

  PrefChangeRegistrar pref_change_registrar_;
  base::ObserverList<Observer> observers_;
  base::ObserverList<proxy_config::DynamicRoutingOverlayProvider::Observer,
                     /*check_empty=*/true>
      dynamic_routing_overlay_observers_;

  // In-memory list of provisioning domain state machines matching policy.
  std::vector<std::unique_ptr<ProxyProvisioningDomainManager>>
      provisioning_domain_managers_;

  // Automatically manages observation of domain manager instances.
  base::ScopedMultiSourceObservation<ProxyProvisioningDomainManager,
                                     ProxyProvisioningDomainManager::Observer>
      provisioning_domain_observations_{this};

  base::ScopedObservation<EnterpriseNetworkAuthService,
                          EnterpriseNetworkAuthService::Observer>
      auth_service_observation_{this};

  // Set of managers currently executing a background fetch.
  base::flat_set<raw_ptr<ProxyProvisioningDomainManager>> refreshing_managers_;

  // Last value of `HasDomainsPendingInitialRules()`, so that `observers_` are
  // notified when it changes, even while other domains still refresh.
  bool has_domains_pending_initial_rules_ = false;

  // Snapshot of actively routed proxy endpoints keyed by `net::ProxyChain`,
  // used to detect endpoint removals or auth/header changes across refreshes.
  ActiveProxyEndpointsMap active_proxy_endpoints_;

  // Active tracked flush reason (`kPostRefresh` or `kAccountChange`) while
  // waiting for `FlushProxyStateCallback` to complete, or `std::nullopt` when
  // no tracked flush is in flight.
  std::optional<FlushReason> active_flush_reason_;

  // Trigger of a refresh requested while `active_flush_reason_` was
  // `kPostRefresh`, deferred until `CloseAllConnections()` completes.
  std::optional<ProvisioningDomainRefreshTrigger> pending_refresh_trigger_;

  // True while `ForceRefreshAllConfigsWithTrigger()` is iterating through
  // `provisioning_domain_managers_`, deferring pause/flush finalization until
  // every manager in the batch has started so synchronous failures on earlier
  // domains cannot prematurely unpause traffic or snapshot unupdated siblings.
  bool is_batch_refresh_starting_ = false;

  // True if `kProxyProvisioningDomains` changed while a tracked flush was in
  // flight, deferred until `CloseAllConnections()` completes.
  bool pending_policy_recreate_ = false;

  // Timestamp when the current network pause started, if one is active.
  std::optional<base::TimeTicks> network_pause_start_time_;

  // List of pending proxy auth requests.
  std::vector<std::unique_ptr<PendingAuthRequest>> pending_auth_requests_;

  // Per-(scope, proxy) state tracking the last delivered bearer token and
  // invalidation retry cooldown to break 407 rejection loops.
  base::flat_map<ProxyAuthEndpointKey,
                 ProxyAuthRetryState,
                 ProxyAuthEndpointKeyLess>
      proxy_auth_retry_states_;

  net::NetLogWithSource net_log_;

  base::WeakPtrFactory<EnterpriseProxyService> flush_weak_factory_{this};
  base::WeakPtrFactory<EnterpriseProxyService> weak_ptr_factory_{this};
};

}  // namespace enterprise_net

#endif  // COMPONENTS_ENTERPRISE_NET_CORE_ENTERPRISE_PROXY_SERVICE_H_
