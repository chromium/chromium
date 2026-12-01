// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/components/network/test_support/scoped_network_policy_application_observer.h"

#include "base/check.h"
#include "chromeos/ash/components/network/network_handler.h"

namespace ash {

ScopedNetworkPolicyApplicationObserver::ScopedNetworkPolicyApplicationObserver()
    : ScopedNetworkPolicyApplicationObserver(
          NetworkHandler::Get()->managed_network_configuration_handler()) {}

ScopedNetworkPolicyApplicationObserver::ScopedNetworkPolicyApplicationObserver(
    ManagedNetworkConfigurationHandler* handler) {
  CHECK(handler);
  observation_.Observe(handler);
}

ScopedNetworkPolicyApplicationObserver::
    ~ScopedNetworkPolicyApplicationObserver() = default;

void ScopedNetworkPolicyApplicationObserver::PoliciesApplied(
    const std::string& userhash) {
  policies_applied_events_.push_back(userhash);
  policies_applied_wait_loop_[userhash].Quit();
}

void ScopedNetworkPolicyApplicationObserver::PolicyAppliedToNetwork(
    const std::string& service_path) {
  policy_applied_to_network_events_.push_back(service_path);
}

void ScopedNetworkPolicyApplicationObserver::
    OnManagedNetworkConfigurationHandlerShuttingDown() {
  observation_.Reset();
}

void ScopedNetworkPolicyApplicationObserver::ResetEvents() {
  policies_applied_events_.clear();
  policy_applied_to_network_events_.clear();
  policies_applied_wait_loop_.clear();
}

void ScopedNetworkPolicyApplicationObserver::WaitPoliciesApplied(
    const std::string& userhash) {
  policies_applied_wait_loop_[userhash].Run();
  policies_applied_wait_loop_.erase(userhash);
}

}  // namespace ash
