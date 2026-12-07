// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PROXY_CONFIG_PREF_PROXY_OVERRIDE_RULES_TRACKER_H_
#define COMPONENTS_PROXY_CONFIG_PREF_PROXY_OVERRIDE_RULES_TRACKER_H_

#include <vector>

#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/threading/thread_checker.h"
#include "build/build_config.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/proxy_config/proxy_config_export.h"
#include "net/proxy_resolution/proxy_config.h"

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_ANDROID)
#include <optional>

#include "base/scoped_observation.h"
#include "components/policy/core/common/policy_service.h"
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) ||
        // BUILDFLAG(IS_ANDROID)

class PrefRegistrySimple;
class PrefService;

namespace policy {
class PolicyService;
}  // namespace policy

// Killswitch for the rules set by the "ProxyOverrideRules" policy.
PROXY_CONFIG_EXPORT BASE_DECLARE_FEATURE(kEnableProxyOverrideRules);

namespace proxy_config {

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_ANDROID)
// Impact of enforcing platform-level device management on currently viable
// `ProxyOverrideRules` configurations.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(ProxyPlatformAffiliationImpact)
enum class ProxyPlatformAffiliationImpact {
  kUnaffected = 0,
  kAllowedByForAllUsers = 1,
  kWouldBeBlocked = 2,
  kMaxValue = kWouldBeBlocked,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/enterprise/enums.xml:ProxyPlatformAffiliationImpact)
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) ||
        // BUILDFLAG(IS_ANDROID)

// Encapsulates preference registration, parsing, `PolicyService` affiliation
// observation, and platform-affiliation rollout metrics for
// `ProxyOverrideRules`, keeping `PrefProxyConfigTrackerImpl` platform-agnostic.
// All non-static methods must be called on the same thread.
class PrefProxyOverrideRulesTracker
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_ANDROID)
    : public policy::PolicyService::Observer,
      public policy::PolicyService::ProviderUpdateObserver
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) ||
        // BUILDFLAG(IS_ANDROID)
{
 public:
  PrefProxyOverrideRulesTracker();

  PrefProxyOverrideRulesTracker(const PrefProxyOverrideRulesTracker&) = delete;
  PrefProxyOverrideRulesTracker& operator=(
      const PrefProxyOverrideRulesTracker&) = delete;

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_ANDROID)
  ~PrefProxyOverrideRulesTracker() override;
#else
  ~PrefProxyOverrideRulesTracker();
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) ||
        // BUILDFLAG(IS_ANDROID)

  // Registers `ProxyOverrideRules`-related preferences on `registry`.
  static void RegisterPrefs(PrefRegistrySimple* registry);

  // Reads and validates `kProxyOverrideRules` from `pref_service`, returning an
  // empty vector if unset, disabled, disallowed by affiliation, or invalid.
  static std::vector<net::ProxyConfig::ProxyOverrideRule> ReadPrefRules(
      const PrefService* pref_service,
      policy::PolicyService* policy_service);

  // Starts observing `kProxyOverrideRules` preferences and (where applicable)
  // `policy_service` affiliation updates, invoking `on_rules_changed_callback`
  // whenever override rules need to be re-evaluated.
  void Init(PrefService* pref_service,
            policy::PolicyService* policy_service,
            bool record_affiliation_metrics,
            const net::ProxyConfig& initial_config,
            base::RepeatingClosure on_rules_changed_callback);

  // Stops all preference and `PolicyService` observations. Must be called
  // before `pref_service` or `policy_service` teardown and before destroying
  // this tracker.
  void Detach();

  // Records deduplicated platform-affiliation rollout metrics (where
  // applicable) after `config` is evaluated from preferences.
  void OnPrefConfigEvaluated(const net::ProxyConfig& config);

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_ANDROID)
  // policy::PolicyService::Observer implementation:
  void OnPolicyServiceInitialized(policy::PolicyDomain domain) override;

  // policy::PolicyService::ProviderUpdateObserver implementation:
  void OnProviderUpdatePropagated(
      policy::ConfigurationPolicyProvider* provider) override;
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) ||
        // BUILDFLAG(IS_ANDROID)

 private:
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_ANDROID)
  enum class AffiliationMetricsSource {
    kPolicy,
    kExtension,
  };

  // Returns the active `kProxyOverrideRules` source (`kPolicy` or
  // `kExtension`), or `std::nullopt` if controlled by neither.
  std::optional<AffiliationMetricsSource> GetAffiliationMetricsSource() const;

  // Classifies and records platform-affiliation rollout impact for active
  // `config` override rules, deduplicating unchanged states across refreshes.
  void MaybeRecordAffiliationMetrics(const net::ProxyConfig& config);
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) ||
        // BUILDFLAG(IS_ANDROID)

  raw_ptr<PrefService> pref_service_ = nullptr;
  PrefChangeRegistrar pref_change_registrar_;
  base::RepeatingClosure on_rules_changed_callback_;

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_ANDROID)
  raw_ptr<policy::PolicyService> policy_service_ = nullptr;
  // True only for the primary regular-profile tracker to avoid duplicate UMA
  // counts from Safe Browsing or Incognito network contexts.
  bool record_affiliation_metrics_ = false;
  // Tracks whether `this` is registered as a `PolicyService::Observer` while
  // waiting for `POLICY_DOMAIN_CHROME` initialization to complete.
  bool is_observing_policy_service_init_ = false;
  // Caches the last emitted impact bucket per controlling source in this
  // profile session so routine policy/pref refreshes (and fallback between
  // policy and extension control) only re-emit when a source's classification
  // changes.
  std::optional<ProxyPlatformAffiliationImpact> last_recorded_policy_impact_;
  std::optional<ProxyPlatformAffiliationImpact> last_recorded_extension_impact_;
  base::ScopedObservation<policy::PolicyService,
                          policy::PolicyService::ProviderUpdateObserver>
      policy_service_observation_{this};
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) ||
        // BUILDFLAG(IS_ANDROID)

  THREAD_CHECKER(thread_checker_);
};

}  // namespace proxy_config

#endif  // COMPONENTS_PROXY_CONFIG_PREF_PROXY_OVERRIDE_RULES_TRACKER_H_
