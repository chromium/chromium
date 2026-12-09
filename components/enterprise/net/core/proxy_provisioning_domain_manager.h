// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ENTERPRISE_NET_CORE_PROXY_PROVISIONING_DOMAIN_MANAGER_H_
#define COMPONENTS_ENTERPRISE_NET_CORE_PROXY_PROVISIONING_DOMAIN_MANAGER_H_

#include <memory>
#include <optional>
#include <string>

#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "components/enterprise/net/core/provisioning_domain_fetcher.h"
#include "components/enterprise/net/core/types.h"

namespace network {
class SharedURLLoaderFactory;
}  // namespace network

namespace enterprise_net {

class EnterpriseNetworkAuthService;

// LINT.IfChange(EnterpriseProvisioningDomainRefreshTrigger)
enum class ProvisioningDomainRefreshTrigger {
  kInitialOrPolicy = 0,
  kProactiveExpiry = 1,
  kTransientRetry = 2,
  kNetworkChange = 3,
  kAccountChange = 4,
  kManual = 5,
  kMaxValue = kManual,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/enterprise/enums.xml:EnterpriseProvisioningDomainRefreshTrigger)

// Autonomous state machine managing the lifecycle, refreshing, and route
// preservation of a single Provisioning Domain (PvD).
class ProxyProvisioningDomainManager {
 public:
  class Observer : public base::CheckedObserver {
   public:
    // Called when the managed Provisioning Domain's state changes.
    virtual void OnProvisioningDomainStateChanged(
        ProxyProvisioningDomainManager* domain_manager) = 0;
  };

  struct FailureDetails {
    bool invalid_policy = false;
    std::optional<ProvisioningDomainFetchError> fetch_error;
  };

  using GetURLLoaderFactoryCallback =
      base::RepeatingCallback<scoped_refptr<network::SharedURLLoaderFactory>()>;

  // Initializes a manager for a single Provisioning Domain.
  // - `policy_val`: Dictionary containing the policy configuration entry.
  // - `cached_config_dict`: Optional dictionary containing previously cached
  //   active configuration to restore routing rules immediately.
  // - `auth_service`: Service for proxy authentication token fetching.
  // - `url_loader_factory_callback`: Callback to obtain URLLoaderFactory.
  ProxyProvisioningDomainManager(
      const base::Value& policy_val,
      const base::DictValue* cached_config_dict,
      EnterpriseNetworkAuthService* auth_service,
      GetURLLoaderFactoryCallback url_loader_factory_callback);
  ProxyProvisioningDomainManager(const ProxyProvisioningDomainManager&) =
      delete;
  ProxyProvisioningDomainManager& operator=(
      const ProxyProvisioningDomainManager&) = delete;
  ~ProxyProvisioningDomainManager();

  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

  // Forces a new refresh for this Provisioning Domain.
  // Cancels any in-flight refresh before starting a new one.
  // Used in cases such as refreshing configs upon network or account change.
  void ForceRefresh(ProvisioningDomainRefreshTrigger trigger =
                        ProvisioningDomainRefreshTrigger::kManual);

  // Cancels any in-flight refresh workflow.
  void CancelRefresh();

  const ProvisioningDomainConfig& policy() const { return policy_; }
  const ProvisioningDomainProxyConfig& fetched_config() const {
    return fetched_config_;
  }
  const std::optional<FailureDetails>& last_failure() const {
    return last_failure_;
  }
  ProvisioningDomainProxyConfig::State state() const {
    return fetched_config_.state;
  }
  bool is_refresh_in_progress() const {
    return fetcher_ != nullptr || is_initial_refresh_pending_;
  }

  // Returns true if active routes were cleared due to a missing/unmanaged
  // primary account or a permanent failure, indicating that any persisted
  // cache entry for this domain should also be evicted.
  bool ShouldEvictCachedConfig() const;

  bool IsExpirationTimerRunningForTesting() const {
    return expiration_timer_.IsRunning();
  }
  base::TimeDelta GetCurrentExpirationDelayForTesting() const {
    return expiration_timer_.GetCurrentDelay();
  }

  // Returns a dictionary representation of the policy and fetched config.
  base::DictValue ToDict() const;

 private:
  // Initiates a refresh for this Provisioning Domain if one is not
  // already in-progress. Scheduled internally on TTL expiration or creation.
  void Refresh(ProvisioningDomainRefreshTrigger trigger);

  // Schedules a proactive refresh timer based on the current state and
  // expiration TTL.
  void ScheduleProactiveRefresh();
  void StartRefreshInternal(bool force,
                            ProvisioningDomainRefreshTrigger trigger);
  void CancelRefreshInternal();
  void OnRefreshComplete(ProvisioningDomainFetchResult result);
  void TransitionToState(ProvisioningDomainProxyConfig::State new_state);
  void NotifyIfStateChanged();

  const ProvisioningDomainConfig policy_;
  ProvisioningDomainProxyConfig fetched_config_;
  std::optional<FailureDetails> last_failure_;

  const raw_ptr<EnterpriseNetworkAuthService> auth_service_;
  GetURLLoaderFactoryCallback url_loader_factory_callback_;
  scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory_;
  std::unique_ptr<ProvisioningDomainFetcher> fetcher_;
  bool is_initial_refresh_pending_ = false;
  base::OneShotTimer expiration_timer_;
  int consecutive_transient_failures_ = 0;

  std::optional<ProvisioningDomainProxyConfig::State> last_notified_state_;
  base::ObserverList<Observer> observers_;
  base::WeakPtrFactory<ProxyProvisioningDomainManager> weak_factory_{this};
};

}  // namespace enterprise_net

#endif  // COMPONENTS_ENTERPRISE_NET_CORE_PROXY_PROVISIONING_DOMAIN_MANAGER_H_
