// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/proxy_config/pref_proxy_override_rules_tracker.h"

#include <string>
#include <utility>

#include "base/check.h"
#include "base/values.h"
#include "build/buildflag.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/proxy_config/proxy_config_pref_names.h"
#include "components/proxy_config/proxy_prefs_utils.h"

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_ANDROID)
#include "base/metrics/histogram_functions.h"
#include "components/enterprise/net/core/proxy_policy_utils.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_namespace.h"
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) ||
        // BUILDFLAG(IS_ANDROID)

BASE_FEATURE(kEnableProxyOverrideRules, base::FEATURE_ENABLED_BY_DEFAULT);

namespace proxy_config {

namespace {

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_ANDROID)
// Classifies whether currently active `kProxyOverrideRules` would be affected
// by enforcing affiliation on trusted platform-managed devices without CBCM.
ProxyPlatformAffiliationImpact ComputePlatformAffiliationImpact(
    const PrefService* pref_service,
    policy::PolicyService* policy_service) {
  if (!IsUserOrExtensionProxyOverrideRules(pref_service)) {
    return ProxyPlatformAffiliationImpact::kUnaffected;
  }

  const policy::PolicyMap& policies = policy_service->GetPolicies(
      policy::PolicyNamespace(policy::POLICY_DOMAIN_CHROME, std::string()));
  if (!policies.GetDeviceAffiliationIds().empty() ||
      !enterprise_net::IsDevicePlatformManaged()) {
    return ProxyPlatformAffiliationImpact::kUnaffected;
  }

  return enterprise_net::IsUnaffiliatedUserProxyPolicyAllowed(policies)
             ? ProxyPlatformAffiliationImpact::kAllowedByForAllUsers
             : ProxyPlatformAffiliationImpact::kWouldBeBlocked;
}
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) ||
        // BUILDFLAG(IS_ANDROID)

}  // namespace

PrefProxyOverrideRulesTracker::PrefProxyOverrideRulesTracker() = default;

PrefProxyOverrideRulesTracker::~PrefProxyOverrideRulesTracker() {
  DCHECK(pref_service_ == nullptr);
}

// static
void PrefProxyOverrideRulesTracker::RegisterPrefs(
    PrefRegistrySimple* registry) {
  registry->RegisterListPref(prefs::kProxyOverrideRules);
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  registry->RegisterIntegerPref(prefs::kEnableProxyOverrideRulesForAllUsers, 0);
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) ||
        // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_ANDROID)
  registry->RegisterIntegerPref(prefs::kProxyOverrideRulesScope, 0);
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) ||
        // BUILDFLAG(IS_ANDROID)
}

// static
std::vector<net::ProxyConfig::ProxyOverrideRule>
PrefProxyOverrideRulesTracker::ReadPrefRules(
    const PrefService* pref_service,
    policy::PolicyService* policy_service) {
  const PrefService::Preference* pref =
      pref_service->FindPreference(prefs::kProxyOverrideRules);
  DCHECK(pref);

  if (!pref->GetValue() || !pref->GetValue()->is_list()) {
    return {};
  }

  const base::ListValue& rules_list =
      pref_service->GetList(prefs::kProxyOverrideRules);
  if (rules_list.empty() ||
      !base::FeatureList::IsEnabled(kEnableProxyOverrideRules) ||
      !ProxyOverrideRulesAllowed(pref_service, policy_service)) {
    return {};
  }

  return ParseProxyOverrideRules(rules_list);
}

void PrefProxyOverrideRulesTracker::Init(
    PrefService* pref_service,
    policy::PolicyService* policy_service,
    bool record_affiliation_metrics,
    const net::ProxyConfig& initial_config,
    base::RepeatingClosure on_rules_changed_callback) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  pref_service_ = pref_service;
  on_rules_changed_callback_ = std::move(on_rules_changed_callback);
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_ANDROID)
  policy_service_ = policy_service;
  record_affiliation_metrics_ = record_affiliation_metrics;
#else
  (void)policy_service;
  (void)record_affiliation_metrics;
  (void)initial_config;
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) ||
        // BUILDFLAG(IS_ANDROID)

  pref_change_registrar_.Init(pref_service_);
  if (!base::FeatureList::IsEnabled(kEnableProxyOverrideRules)) {
    return;
  }

  pref_change_registrar_.Add(prefs::kProxyOverrideRules,
                             on_rules_changed_callback_);
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_ANDROID)
  pref_change_registrar_.Add(prefs::kProxyOverrideRulesScope,
                             on_rules_changed_callback_);
  if (policy_service_) {
    policy_service_observation_.Observe(policy_service_);
    if (record_affiliation_metrics_) {
      if (!policy_service_->IsInitializationComplete(
              policy::POLICY_DOMAIN_CHROME)) {
        policy_service_->AddObserver(policy::POLICY_DOMAIN_CHROME, this);
        is_observing_policy_service_init_ = true;
      } else {
        MaybeRecordAffiliationMetrics(initial_config);
      }
    }
  }
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) ||
        // BUILDFLAG(IS_ANDROID)
}

void PrefProxyOverrideRulesTracker::Detach() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  pref_change_registrar_.Reset();
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_ANDROID)
  if (is_observing_policy_service_init_ && policy_service_) {
    policy_service_->RemoveObserver(policy::POLICY_DOMAIN_CHROME, this);
    is_observing_policy_service_init_ = false;
  }
  policy_service_observation_.Reset();
  policy_service_ = nullptr;
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) ||
        // BUILDFLAG(IS_ANDROID)
  pref_service_ = nullptr;
  on_rules_changed_callback_.Reset();
}

void PrefProxyOverrideRulesTracker::OnPrefConfigEvaluated(
    const net::ProxyConfig& config) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_ANDROID)
  MaybeRecordAffiliationMetrics(config);
#else
  (void)config;
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) ||
        // BUILDFLAG(IS_ANDROID)
}

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_ANDROID)
void PrefProxyOverrideRulesTracker::OnPolicyServiceInitialized(
    policy::PolicyDomain domain) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  if (domain != policy::POLICY_DOMAIN_CHROME) {
    return;
  }
  if (is_observing_policy_service_init_ && policy_service_) {
    policy_service_->RemoveObserver(policy::POLICY_DOMAIN_CHROME, this);
    is_observing_policy_service_init_ = false;
  }
  if (on_rules_changed_callback_) {
    on_rules_changed_callback_.Run();
  }
}

void PrefProxyOverrideRulesTracker::OnProviderUpdatePropagated(
    policy::ConfigurationPolicyProvider* provider) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  if (on_rules_changed_callback_) {
    on_rules_changed_callback_.Run();
  }
}

std::optional<PrefProxyOverrideRulesTracker::AffiliationMetricsSource>
PrefProxyOverrideRulesTracker::GetAffiliationMetricsSource() const {
  const PrefService::Preference* pref =
      pref_service_->FindPreference(prefs::kProxyOverrideRules);
  CHECK(pref);
  // `MANAGED_STORE` strictly shadows `EXTENSION_STORE` in `PrefValueStore`
  // (`IsExtensionControlled()` returns false while `IsManaged()` is true). Only
  // the active controlling source is reported so shadowed extension settings
  // are not counted unless policy is removed and the extension takes control.
  if (pref->IsManaged()) {
    return AffiliationMetricsSource::kPolicy;
  }
  if (pref->IsExtensionControlled()) {
    return AffiliationMetricsSource::kExtension;
  }
  return std::nullopt;
}

void PrefProxyOverrideRulesTracker::MaybeRecordAffiliationMetrics(
    const net::ProxyConfig& config) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  if (!record_affiliation_metrics_ || !pref_service_ || !policy_service_ ||
      !policy_service_->IsInitializationComplete(
          policy::POLICY_DOMAIN_CHROME) ||
      config.proxy_override_rules().empty()) {
    return;
  }

  const std::optional<AffiliationMetricsSource> source =
      GetAffiliationMetricsSource();
  if (!source) {
    return;
  }

  const ProxyPlatformAffiliationImpact impact =
      ComputePlatformAffiliationImpact(pref_service_, policy_service_);
  std::optional<ProxyPlatformAffiliationImpact>& last_recorded =
      *source == AffiliationMetricsSource::kPolicy
          ? last_recorded_policy_impact_
          : last_recorded_extension_impact_;
  if (last_recorded == impact) {
    return;
  }

  last_recorded = impact;
  const char* histogram_name =
      *source == AffiliationMetricsSource::kPolicy
          ? "Enterprise.ProxyOverrideRules.PlatformAffiliationImpact.Policy"
          : "Enterprise.ProxyOverrideRules.PlatformAffiliationImpact.Extension";
  base::UmaHistogramEnumeration(histogram_name, impact);
}
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) ||
        // BUILDFLAG(IS_ANDROID)

}  // namespace proxy_config
