// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROMEOS_ASH_COMPONENTS_NETWORK_TEST_SUPPORT_SCOPED_NETWORK_POLICY_APPLICATION_OBSERVER_H_
#define CHROMEOS_ASH_COMPONENTS_NETWORK_TEST_SUPPORT_SCOPED_NETWORK_POLICY_APPLICATION_OBSERVER_H_

#include <map>
#include <string>
#include <vector>

#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "chromeos/ash/components/network/managed_network_configuration_handler.h"
#include "chromeos/ash/components/network/network_policy_observer.h"

namespace ash {

// Registers itself as `NetworkPolicyObserver` and records events for
// `NetworkPolicyObserver::PoliciesApplied` and
// `NetworkPolicyObserver::PolicyAppliedToNetwork`.
class ScopedNetworkPolicyApplicationObserver : public NetworkPolicyObserver {
 public:
  // Observes the global `NetworkHandler::Get()`'s
  // `ManagedNetworkConfigurationHandler`.
  ScopedNetworkPolicyApplicationObserver();

  // Observes `handler`.
  explicit ScopedNetworkPolicyApplicationObserver(
      ManagedNetworkConfigurationHandler* handler);

  ScopedNetworkPolicyApplicationObserver(
      const ScopedNetworkPolicyApplicationObserver&) = delete;
  ScopedNetworkPolicyApplicationObserver& operator=(
      const ScopedNetworkPolicyApplicationObserver&) = delete;

  ~ScopedNetworkPolicyApplicationObserver() override;

  // NetworkPolicyObserver:
  void PoliciesApplied(const std::string& userhash) override;
  void PolicyAppliedToNetwork(const std::string& service_path) override;
  void OnManagedNetworkConfigurationHandlerShuttingDown() override;

  const std::vector<std::string>& policies_applied_events() const {
    return policies_applied_events_;
  }
  const std::vector<std::string>& policy_applied_to_network_events() const {
    return policy_applied_to_network_events_;
  }

  // Clears all recorded events and resets wait state.
  void ResetEvents();

  // Waits until `PoliciesApplied` has been called for `userhash` (an empty
  // `userhash` designates the device policy).
  void WaitPoliciesApplied(const std::string& userhash);

 private:
  base::ScopedObservation<ManagedNetworkConfigurationHandler,
                          NetworkPolicyObserver>
      observation_{this};

  std::vector<std::string> policies_applied_events_;
  std::vector<std::string> policy_applied_to_network_events_;

  std::map<std::string, base::RunLoop> policies_applied_wait_loop_;
};

}  // namespace ash

#endif  // CHROMEOS_ASH_COMPONENTS_NETWORK_TEST_SUPPORT_SCOPED_NETWORK_POLICY_APPLICATION_OBSERVER_H_
