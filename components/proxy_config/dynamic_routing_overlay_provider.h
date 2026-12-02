// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PROXY_CONFIG_DYNAMIC_ROUTING_OVERLAY_PROVIDER_H_
#define COMPONENTS_PROXY_CONFIG_DYNAMIC_ROUTING_OVERLAY_PROVIDER_H_

#include "base/observer_list_types.h"
#include "base/scoped_observation_traits.h"
#include "net/proxy_resolution/proxy_config.h"

namespace proxy_config {

// Interface allowing external dynamic proxy route providers (e.g.
// `enterprise_net::EnterpriseProxyService`) to supply declarative dynamic
// routing overlay rules to `PrefProxyConfigTrackerImpl` via dependency
// injection without coupling `//components/proxy_config` to specific
// higher-level services.
//
// All methods and `Observer` callbacks must be called on the same sequence.
class DynamicRoutingOverlayProvider {
 public:
  class Observer : public base::CheckedObserver {
   public:
    // Called when the provider's dynamic routing configuration or update-in-
    // progress pause state changes.
    virtual void OnDynamicRoutingOverlayChanged() = 0;

    // Called when the provider is shutting down or being destroyed so
    // non-KeyedService observers (such as `PrefProxyConfigTrackerImpl`) can
    // reset their observation cleanly.
    virtual void OnDynamicRoutingOverlayProviderDestroyed() = 0;
  };

  DynamicRoutingOverlayProvider() = default;
  DynamicRoutingOverlayProvider(const DynamicRoutingOverlayProvider&) = delete;
  DynamicRoutingOverlayProvider& operator=(
      const DynamicRoutingOverlayProvider&) = delete;
  virtual ~DynamicRoutingOverlayProvider() = default;

  virtual void AddDynamicRoutingOverlayObserver(Observer* observer) = 0;
  virtual void RemoveDynamicRoutingOverlayObserver(Observer* observer) = 0;

  virtual net::ProxyConfig::DynamicRoutingConfig GetDynamicRoutingConfig()
      const = 0;
};

}  // namespace proxy_config

namespace base {

template <>
struct ScopedObservationTraits<
    proxy_config::DynamicRoutingOverlayProvider,
    proxy_config::DynamicRoutingOverlayProvider::Observer> {
  static void AddObserver(
      proxy_config::DynamicRoutingOverlayProvider* source,
      proxy_config::DynamicRoutingOverlayProvider::Observer* observer) {
    source->AddDynamicRoutingOverlayObserver(observer);
  }
  static void RemoveObserver(
      proxy_config::DynamicRoutingOverlayProvider* source,
      proxy_config::DynamicRoutingOverlayProvider::Observer* observer) {
    source->RemoveDynamicRoutingOverlayObserver(observer);
  }
};

}  // namespace base

#endif  // COMPONENTS_PROXY_CONFIG_DYNAMIC_ROUTING_OVERLAY_PROVIDER_H_
