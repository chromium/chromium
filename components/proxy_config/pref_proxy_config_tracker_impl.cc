// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/proxy_config/pref_proxy_config_tracker_impl.h"

#include <stddef.h>

#include <memory>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/task/single_thread_task_runner.h"
#include "base/values.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/proxy_config/dynamic_routing_overlay_provider.h"
#include "components/proxy_config/proxy_config_dictionary.h"
#include "components/proxy_config/proxy_config_pref_names.h"
#include "components/proxy_config/proxy_config_service_impl.h"
#include "components/proxy_config/proxy_prefs_utils.h"

namespace {

constexpr net::NetworkTrafficAnnotationTag
    kSettingsProxyConfigTrafficAnnotation =
        net::DefineNetworkTrafficAnnotation("proxy_config_settings", R"(
      semantics {
        sender: "Proxy Config"
        description:
          "Creates a proxy based on configuration received from settings."
        trigger:
          "On start up, or on any change of proxy settings."
        data:
          "Proxy configurations."
        destination: OTHER
        destination_other:
          "The proxy server specified in the configuration."
      }
      policy {
        cookies_allowed: NO
        setting:
          "Users can choose the proxy configurations in settings under "
          "'Advanced/Network/Change proxy settings...'."
        policy_exception_justification:
          "Using 'ProxySettings' policy can set Chrome to use specific "
          "proxy settings."
      })");

// Reads the baseline `kProxy` preference from `pref_service`, populating
// `base_config` without any overlay rules.
ProxyPrefs::ConfigState ReadBasePrefConfig(
    const PrefService* pref_service,
    net::ProxyConfigWithAnnotation* base_config) {
  *base_config = net::ProxyConfigWithAnnotation();
  const PrefService::Preference* pref =
      pref_service->FindPreference(proxy_config::prefs::kProxy);
  DCHECK(pref);

  const base::DictValue& dict =
      pref_service->GetDict(proxy_config::prefs::kProxy);
  ProxyConfigDictionary proxy_dict(dict.Clone());

  if (!PrefProxyConfigTrackerImpl::PrefConfigToNetConfig(proxy_dict,
                                                         base_config)) {
    return ProxyPrefs::CONFIG_UNSET;
  }
  if (pref->IsUserModifiable() && !pref->HasUserSetting()) {
    return ProxyPrefs::CONFIG_FALLBACK;
  }
  if (pref->IsManaged()) {
    return ProxyPrefs::CONFIG_POLICY;
  }
  if (pref->IsExtensionControlled()) {
    return ProxyPrefs::CONFIG_EXTENSION;
  }
  return ProxyPrefs::CONFIG_OTHER_PRECEDE;
}

bool HasDynamicRoutingOverlay(
    const net::ProxyConfig::DynamicRoutingConfig& dynamic_config) {
  return !dynamic_config.routing_rules.empty() ||
         dynamic_config.is_update_in_progress;
}

bool HasAnyProxyOverlays(const net::ProxyConfig& config) {
  return !config.proxy_override_rules().empty() ||
         HasDynamicRoutingOverlay(config.dynamic_routing_config());
}

// Returns a copy of `config` containing only baseline proxy settings (with any
// ProxyOverrideRules or DynamicRoutingConfig overlays cleared).
net::ProxyConfigWithAnnotation StripProxyOverlays(
    const net::ProxyConfigWithAnnotation& config) {
  if (!HasAnyProxyOverlays(config.value())) {
    return config;
  }
  net::ProxyConfig base_config = config.value();
  base_config.set_proxy_override_rules({});
  base_config.set_dynamic_routing_config({});
  return net::ProxyConfigWithAnnotation(base_config,
                                        config.traffic_annotation());
}

// Returns a copy of `base_config` with `override_rules` and
// `dynamic_routing_config` overlays attached.
net::ProxyConfigWithAnnotation ApplyProxyOverlays(
    const net::ProxyConfigWithAnnotation& base_config,
    std::vector<net::ProxyConfig::ProxyOverrideRule> override_rules,
    net::ProxyConfig::DynamicRoutingConfig dynamic_routing_config) {
  if (override_rules.empty() &&
      !HasDynamicRoutingOverlay(dynamic_routing_config)) {
    return base_config;
  }
  net::ProxyConfig merged_config = base_config.value();
  merged_config.set_proxy_override_rules(std::move(override_rules));
  merged_config.set_dynamic_routing_config(std::move(dynamic_routing_config));
  return net::ProxyConfigWithAnnotation(merged_config,
                                        base_config.traffic_annotation());
}

// Phase 1 of `GetEffectiveProxyConfig`: Arbitrates strictly between baseline
// proxy modes (`Policy > Extension > OtherPrecede > System > Fallback >
// Direct`), independent of declarative overlay rules.
net::ProxyConfigService::ConfigAvailability SelectBaseProxyConfig(
    ProxyPrefs::ConfigState pref_state,
    const net::ProxyConfigWithAnnotation& pref_config,
    net::ProxyConfigService::ConfigAvailability system_availability,
    const net::ProxyConfigWithAnnotation& system_config,
    bool ignore_fallback_config,
    ProxyPrefs::ConfigState* effective_config_state,
    net::ProxyConfigWithAnnotation* base_config) {
  *effective_config_state = pref_state;

  if (PrefProxyConfigTrackerImpl::PrefPrecedes(pref_state)) {
    *base_config = StripProxyOverlays(pref_config);
    return net::ProxyConfigService::CONFIG_VALID;
  }

  if (system_availability == net::ProxyConfigService::CONFIG_UNSET) {
    // `HasAnyProxyOverlays()` is only consulted here for the
    // `kProxyOverlaysStripIgnoredFallbackBase` kill-switch fallback to preserve
    // legacy behavior when disabled; otherwise base selection stays independent
    // of overlay rules.
    if (pref_state == ProxyPrefs::CONFIG_FALLBACK &&
        (!ignore_fallback_config ||
         (HasAnyProxyOverlays(pref_config.value()) &&
          base::FeatureList::IsEnabled(
              kProxyOverrideRulesFixUnsetSystemProxy) &&
          !base::FeatureList::IsEnabled(
              kProxyOverlaysStripIgnoredFallbackBase)))) {
      *base_config = StripProxyOverlays(pref_config);
    } else {
      *base_config = net::ProxyConfigWithAnnotation::CreateDirect();
    }
    return net::ProxyConfigService::CONFIG_VALID;
  }

  *effective_config_state = ProxyPrefs::CONFIG_SYSTEM;
  *base_config = StripProxyOverlays(system_config);
  return system_availability;
}

}  // namespace

BASE_FEATURE(kProxyOverrideRulesFixUnsetSystemProxy,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kProxyOverlaysStripIgnoredFallbackBase,
             base::FEATURE_ENABLED_BY_DEFAULT);

//========================= PrefProxyConfigTrackerImpl =========================

PrefProxyConfigTrackerImpl::PrefProxyConfigTrackerImpl(
    PrefService* pref_service,
    scoped_refptr<base::SingleThreadTaskRunner>
        proxy_config_service_task_runner,
    policy::PolicyService* policy_service,
    bool record_affiliation_metrics)
    : pref_service_(pref_service),
      policy_service_(policy_service),
      proxy_config_service_impl_(nullptr),
      proxy_config_service_task_runner_(proxy_config_service_task_runner) {
  pref_config_state_ =
      ReadPrefConfig(pref_service_, &pref_config_, policy_service_);
  active_config_state_ = pref_config_state_;
  active_config_ = pref_config_;

  proxy_prefs_.Init(pref_service);
  proxy_prefs_.Add(
      proxy_config::prefs::kProxy,
      base::BindRepeating(&PrefProxyConfigTrackerImpl::OnProxyPrefChanged,
                          base::Unretained(this)));
  override_rules_tracker_.Init(
      pref_service_, policy_service_, record_affiliation_metrics,
      pref_config_.value(),
      base::BindRepeating(&PrefProxyConfigTrackerImpl::OnProxyPrefChanged,
                          base::Unretained(this)));
}

PrefProxyConfigTrackerImpl::PrefProxyConfigTrackerImpl(
    PrefService* pref_service,
    scoped_refptr<base::SingleThreadTaskRunner>
        proxy_config_service_task_runner,
    policy::PolicyService* policy_service,
    proxy_config::DynamicRoutingOverlayProvider*
        dynamic_routing_overlay_provider,
    bool record_affiliation_metrics)
    : PrefProxyConfigTrackerImpl(pref_service,
                                 proxy_config_service_task_runner,
                                 policy_service,
                                 record_affiliation_metrics) {
  if (dynamic_routing_overlay_provider) {
    dynamic_routing_overlay_observation_.Observe(
        dynamic_routing_overlay_provider);
    active_dynamic_routing_config_ =
        dynamic_routing_overlay_observation_.GetSource()
            ->GetDynamicRoutingConfig();
    OnProxyConfigChanged(pref_config_state_, pref_config_);
  }
}

PrefProxyConfigTrackerImpl::~PrefProxyConfigTrackerImpl() {
  DCHECK(pref_service_ == nullptr);
}

std::unique_ptr<net::ProxyConfigService>
PrefProxyConfigTrackerImpl::CreateTrackingProxyConfigService(
    std::unique_ptr<net::ProxyConfigService> base_service) {
  DCHECK(!proxy_config_service_impl_);
  auto* proxy_config_service_impl = new proxy_config::ProxyConfigServiceImpl(
      std::move(base_service), active_config_state_, active_config_);
  proxy_config_service_impl_ = proxy_config_service_impl->AsWeakPtr();
  VLOG(1) << this << ": set chrome proxy config service to "
          << proxy_config_service_impl;

  return base::WrapUnique<net::ProxyConfigService>(proxy_config_service_impl);
}

void PrefProxyConfigTrackerImpl::DetachFromPrefService() {
  DCHECK(thread_checker_.CalledOnValidThread());
  // Stop notifications.
  proxy_prefs_.RemoveAll();
  override_rules_tracker_.Detach();
  pref_service_ = nullptr;
  proxy_config_service_impl_ = nullptr;
  policy_service_ = nullptr;
  dynamic_routing_overlay_observation_.Reset();
}

// static
bool PrefProxyConfigTrackerImpl::PrefPrecedes(
    ProxyPrefs::ConfigState config_state) {
  return config_state == ProxyPrefs::CONFIG_POLICY ||
         config_state == ProxyPrefs::CONFIG_EXTENSION ||
         config_state == ProxyPrefs::CONFIG_OTHER_PRECEDE;
}

// static
net::ProxyConfigService::ConfigAvailability
PrefProxyConfigTrackerImpl::GetEffectiveProxyConfig(
    ProxyPrefs::ConfigState pref_state,
    const net::ProxyConfigWithAnnotation& pref_config,
    net::ProxyConfigService::ConfigAvailability system_availability,
    const net::ProxyConfigWithAnnotation& system_config,
    bool ignore_fallback_config,
    ProxyPrefs::ConfigState* effective_config_state,
    net::ProxyConfigWithAnnotation* effective_config) {
  // Phase 1: Arbitrate between baseline proxy configurations.
  net::ProxyConfigWithAnnotation base_config;
  const net::ProxyConfigService::ConfigAvailability availability =
      SelectBaseProxyConfig(pref_state, pref_config, system_availability,
                            system_config, ignore_fallback_config,
                            effective_config_state, &base_config);

  // Phase 2: Overlay declarative rules (`ProxyOverrideRules` and PvD
  // `DynamicRoutingConfig`) onto the winning baseline configuration.
  // Note: `pref_config` is only valid when `pref_state != CONFIG_UNSET`.
  const bool should_apply_overlays =
      pref_state != ProxyPrefs::CONFIG_UNSET &&
      (PrefPrecedes(pref_state) ||
       system_availability != net::ProxyConfigService::CONFIG_UNSET ||
       (pref_state == ProxyPrefs::CONFIG_FALLBACK && !ignore_fallback_config) ||
       base::FeatureList::IsEnabled(kProxyOverrideRulesFixUnsetSystemProxy));
  if (should_apply_overlays) {
    *effective_config = ApplyProxyOverlays(
        base_config, pref_config.value().proxy_override_rules(),
        pref_config.value().dynamic_routing_config());
  } else {
    *effective_config = std::move(base_config);
  }

  return availability;
}

// static
void PrefProxyConfigTrackerImpl::RegisterPrefs(PrefRegistrySimple* registry) {
  registry->RegisterDictionaryPref(proxy_config::prefs::kProxy,
                                   ProxyConfigDictionary::CreateSystem());
  proxy_config::PrefProxyOverrideRulesTracker::RegisterPrefs(registry);
}

// static
void PrefProxyConfigTrackerImpl::RegisterProfilePrefs(
    PrefRegistrySimple* registry) {
  registry->RegisterDictionaryPref(proxy_config::prefs::kProxy,
                                   ProxyConfigDictionary::CreateSystem());
  registry->RegisterBooleanPref(proxy_config::prefs::kUseSharedProxies, false);
  proxy_config::PrefProxyOverrideRulesTracker::RegisterPrefs(registry);
}

// static
ProxyPrefs::ConfigState PrefProxyConfigTrackerImpl::ReadPrefConfig(
    const PrefService* pref_service,
    net::ProxyConfigWithAnnotation* config,
    policy::PolicyService* policy_service) {
  // Phase 1: Read baseline `kProxy` preference.
  ProxyPrefs::ConfigState state = ReadBasePrefConfig(pref_service, config);

  // Phase 2: Overlay `kProxyOverrideRules` onto the baseline preference config.
  std::vector<net::ProxyConfig::ProxyOverrideRule> override_rules =
      proxy_config::PrefProxyOverrideRulesTracker::ReadPrefRules(
          pref_service, policy_service);
  if (!override_rules.empty()) {
    *config = ApplyProxyOverlays(*config, std::move(override_rules),
                                 /*dynamic_routing_config=*/{});
    if (state == ProxyPrefs::CONFIG_UNSET) {
      const PrefService::Preference* proxy_override_pref =
          pref_service->FindPreference(
              proxy_config::prefs::kProxyOverrideRules);
      state = proxy_override_pref->IsManaged()
                  ? ProxyPrefs::CONFIG_POLICY_OVERRIDE
                  : ProxyPrefs::CONFIG_EXTENSION_OVERRIDE;
    }
  }

  return state;
}

ProxyPrefs::ConfigState PrefProxyConfigTrackerImpl::GetProxyConfig(
    net::ProxyConfigWithAnnotation* config) {
  DCHECK(thread_checker_.CalledOnValidThread());
  if (pref_config_state_ != ProxyPrefs::CONFIG_UNSET) {
    *config = pref_config_;
  }
  return pref_config_state_;
}

void PrefProxyConfigTrackerImpl::OnProxyConfigChanged(
    ProxyPrefs::ConfigState config_state,
    const net::ProxyConfigWithAnnotation& config) {
  net::ProxyConfigWithAnnotation config_with_dynamic_routes = config;

  if ((config_state == ProxyPrefs::CONFIG_UNSET ||
       !HasDynamicRoutingOverlay(config.value().dynamic_routing_config())) &&
      HasDynamicRoutingOverlay(active_dynamic_routing_config_)) {
    // When no other proxy rules (e.g. CONFIG_UNSET), start from DIRECT with
    // CONFIG_POLICY_DYNAMIC_ROUTING so the overlay is transmitted to the
    // Network Service while unmatched URLs still fall through to the system OS
    // proxy or DIRECT.
    if (config_state == ProxyPrefs::CONFIG_UNSET) {
      config_with_dynamic_routes =
          net::ProxyConfigWithAnnotation::CreateDirect();
      config_state = ProxyPrefs::CONFIG_POLICY_DYNAMIC_ROUTING;
    }
    config_with_dynamic_routes = ApplyProxyOverlays(
        config_with_dynamic_routes,
        config_with_dynamic_routes.value().proxy_override_rules(),
        active_dynamic_routing_config_);
  }

  // If the configuration hasn't changed, do nothing.
  if (active_config_state_ == config_state &&
      (active_config_state_ == ProxyPrefs::CONFIG_UNSET ||
       active_config_.value().Equals(config_with_dynamic_routes.value()))) {
    return;
  }

  active_config_state_ = config_state;
  if (active_config_state_ != ProxyPrefs::CONFIG_UNSET) {
    active_config_ = config_with_dynamic_routes;
  }

  if (!proxy_config_service_impl_) {
    return;
  }

  // If the ProxyConfigService lives on the current thread, just synchronously
  // tell it about the new configuration.
  // TODO(mmenke): When/if iOS is migrated to using the NetworkService, get rid
  // of |proxy_config_service_task_runner_|. Can also merge
  // ProxyConfigServiceImpl into the tracker, and make the class talk over the
  // Mojo pipe directly, at that point.
  if (!proxy_config_service_task_runner_) {
    proxy_config_service_impl_->UpdateProxyConfig(config_state,
                                                  config_with_dynamic_routes);
    return;
  }

  proxy_config_service_task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(&proxy_config::ProxyConfigServiceImpl::UpdateProxyConfig,
                     proxy_config_service_impl_, config_state,
                     config_with_dynamic_routes));
}

void PrefProxyConfigTrackerImpl::OnDynamicRoutingOverlayChanged() {
  if (!dynamic_routing_overlay_observation_.GetSource()) {
    return;
  }
  active_dynamic_routing_config_ =
      dynamic_routing_overlay_observation_.GetSource()
          ->GetDynamicRoutingConfig();
  net::ProxyConfigWithAnnotation config;
  ProxyPrefs::ConfigState config_state = GetProxyConfig(&config);
  OnProxyConfigChanged(config_state, config);
}

void PrefProxyConfigTrackerImpl::OnDynamicRoutingOverlayProviderDestroyed() {
  dynamic_routing_overlay_observation_.Reset();
}

bool PrefProxyConfigTrackerImpl::PrefConfigToNetConfig(
    const ProxyConfigDictionary& proxy_dict,
    net::ProxyConfigWithAnnotation* config) {
  return proxy_config::PrefConfigToNetConfig(
      proxy_dict, kSettingsProxyConfigTrafficAnnotation, config);
}

void PrefProxyConfigTrackerImpl::OnProxyPrefChanged() {
  DCHECK(thread_checker_.CalledOnValidThread());
  net::ProxyConfigWithAnnotation new_config;
  ProxyPrefs::ConfigState config_state =
      ReadPrefConfig(pref_service_, &new_config, policy_service_);
  override_rules_tracker_.OnPrefConfigEvaluated(new_config.value());
  if (pref_config_state_ != config_state ||
      (pref_config_state_ != ProxyPrefs::CONFIG_UNSET &&
       !pref_config_.value().Equals(new_config.value()))) {
    pref_config_state_ = config_state;
    if (pref_config_state_ != ProxyPrefs::CONFIG_UNSET) {
      pref_config_ = new_config;
    }
    OnProxyConfigChanged(config_state, new_config);
  }
}
