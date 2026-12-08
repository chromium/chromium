// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/policy/value_provider/extension_install_policies_value_provider.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/containers/to_value_list.h"
#include "base/containers/to_vector.h"
#include "base/feature_list.h"
#include "base/memory/raw_ref.h"
#include "base/notreached.h"
#include "build/build_config.h"
#include "chrome/browser/extensions/extension_management.h"
#include "chrome/browser/policy/cloud/extension_install_policy_service.h"
#include "chrome/browser/policy/profile_policy_connector.h"
#include "chrome/browser/policy/value_provider/value_provider_util.h"
#include "chrome/browser/profiles/profile.h"
#include "components/policy/core/browser/policy_conversions.h"
#include "components/policy/core/common/features.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/proto/device_management_backend.pb.h"
#include "components/policy/resources/webui/mojom/policy.mojom.h"
#include "components/prefs/pref_service.h"
#include "components/strings/grit/components_strings.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/pref_names.h"
#include "third_party/abseil-cpp/absl/strings/str_format.h"
#include "ui/base/l10n/l10n_util.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/browser_process.h"
#endif

namespace em = enterprise_management;

namespace {

std::string ActionToString(em::ExtensionInstallPolicy::Action action) {
  switch (action) {
    case em::ExtensionInstallPolicy::ACTION_BLOCK:
      return "block";
    case em::ExtensionInstallPolicy::ACTION_ALLOW:
      return "allow";
    default:
      return "unknown";
  }
}

base::ListValue ReasonsToListValue(const base::ListValue* reasons) {
  if (!reasons) {
    return base::ListValue();
  }
  base::ListValue result;
  for (const auto& reason : *reasons) {
    switch (reason.GetInt()) {
      case em::ExtensionInstallPolicy::REASON_BLOCKED_CATEGORY:
        result.Append("category");
        break;
      case em::ExtensionInstallPolicy::REASON_RISK_SCORE:
        result.Append("risk_score");
        break;
      default:
        result.Append("unknown");
        break;
    }
  }
  return result;
}

base::DictValue RiskLevelsToValue(const base::DictValue* risk_levels) {
  if (!risk_levels) {
    return base::DictValue();
  }
  base::DictValue result;
  for (const auto [provider_name, risk_level] : *risk_levels) {
    switch (risk_level.GetInt()) {
      case em::RiskLevel::RISK_LEVEL_LOW:
        result.Set(provider_name, "low");
        break;
      case em::RiskLevel::RISK_LEVEL_MEDIUM:
        result.Set(provider_name, "medium");
        break;
      case em::RiskLevel::RISK_LEVEL_HIGH:
        result.Set(provider_name, "high");
        break;
      default:
        result.Set(provider_name, "unknown");
        break;
    }
  }
  return result;
}

std::string LevelToString(policy::PolicyLevel level) {
  static_assert(policy::POLICY_LEVEL_MAX == 1);
  switch (level) {
    case policy::POLICY_LEVEL_MANDATORY:
      return "mandatory";
    case policy::POLICY_LEVEL_RECOMMENDED:
      return "recommended";
  }
  NOTREACHED();
}

std::string ScopeToString(policy::PolicyScope scope) {
  static_assert(policy::POLICY_SCOPE_MAX == 1);
  switch (scope) {
    case policy::POLICY_SCOPE_MACHINE:
      return "machine";
    case policy::POLICY_SCOPE_USER:
      return "user";
  }
  NOTREACHED();
}

std::string SourceToString(policy::PolicySource source) {
  switch (source) {
    case policy::POLICY_SOURCE_CLOUD:
      return "cloud";
    default:
      // Any other value shouldn't happen, because these policies always come
      // from the cloud.
      return "unknown";
  }
}

const base::DictValue* FindVersionDict(const policy::PolicyMap::Entry& entry,
                                       std::string_view version) {
  const base::Value* policy_value = entry.value(base::Value::Type::DICT);
  return policy_value ? policy_value->GetDict().FindDict(version) : nullptr;
}

void CollectVersions(const policy::PolicyMap::Entry& entry,
                     std::vector<std::string_view>& versions) {
  const base::Value* policy_value = entry.value(base::Value::Type::DICT);
  if (!policy_value) {
    return;
  }
  for (const auto [version, value] : policy_value->GetDict()) {
    if (value.is_dict()) {
      versions.push_back(version);
    }
  }
}

// A helper struct to manage policy entry data, facilitating sorting and
// conversion to the format expected by the policy UI.
struct PolicyEntryData {
  // `entry` and `value` must be non-null and outlive this `PolicyEntryData`.
  PolicyEntryData(const policy::PolicyMap::Entry* entry,
                  const base::DictValue* value)
      : entry_(raw_ref<const policy::PolicyMap::Entry>::from_ptr(entry)),
        value_(raw_ref<const base::DictValue>::from_ptr(value)) {
    action_ = static_cast<em::ExtensionInstallPolicy::Action>(
        value_->FindInt("action").value_or(
            em::ExtensionInstallPolicy::ACTION_ALLOW));
  }

  // Determines if this policy entry has higher priority than `other`.
  // "Block" actions always take precedence over others (ACTION_BLOCK = 2,
  // ACTION_ALLOW = 1). If actions are the same, standard level and scope
  // precedence rules apply (Mandatory > Recommended, Machine > User). This is
  // only used for UI presentation purposes; the actual policy precedence logic
  // is handled by the ExtensionInstallPolicyService and there no actual
  // precedence difference between user/machine scope.
  bool operator>(const PolicyEntryData& other) const {
    return std::tie(action_, entry_->level, entry_->scope) >
           std::tie(other.action_, other.entry_->level, other.entry_->scope);
  }

  // Converts the version-specific value into the dictionary displayed by the
  // policy UI.
  base::DictValue ToDisplayValue() const {
    base::DictValue val_dict;
    val_dict.Set("action", ActionToString(action_));
    val_dict.Set("reasons", ReasonsToListValue(value_->FindList("reasons")));
    if (const auto* risk_levels = value_->FindDict("evaluated_risk_levels")) {
      val_dict.Set("evaluated_risk_levels", RiskLevelsToValue(risk_levels));
    }
    return val_dict;
  }

  // Converts the entry's metadata and version-specific value into a dictionary
  // formatted for the policy UI.
  base::DictValue ToDict() const {
    base::DictValue dict;
    dict.Set("value", ToDisplayValue());
    dict.Set("level", base::Value(LevelToString(entry_->level)));
    dict.Set("scope", base::Value(ScopeToString(entry_->scope)));
    dict.Set("source", base::Value(SourceToString(entry_->source)));
    return dict;
  }

  // Converts the entry's metadata and version-specific value into a
  // `policy::mojom::Conflict`, which describes a lower precedence entry.
  policy::mojom::ConflictPtr ToMojoConflict() const {
    auto conflict = policy::mojom::Conflict::New();
    conflict->value = base::Value(ToDisplayValue());
    conflict->level = policy::ToMojoPolicyLevel(entry_->level);
    conflict->scope = policy::ToMojoPolicyScope(entry_->scope);
    conflict->source = SourceToString(entry_->source);
    return conflict;
  }

  // Converts the entry's metadata and version-specific value into a
  // `policy::mojom::Policy` named `name`.
  policy::mojom::PolicyPtr ToMojoPolicy(const std::string& name) const {
    auto policy = policy::mojom::Policy::New();
    policy->name = name;
    policy->value = base::Value(ToDisplayValue());
    policy->level = policy::ToMojoPolicyLevel(entry_->level);
    policy->scope = policy::ToMojoPolicyScope(entry_->scope);
    policy->source = SourceToString(entry_->source);
    return policy;
  }

  const base::DictValue& value() const { return value_.get(); }

 private:
  raw_ref<const policy::PolicyMap::Entry> entry_;
  raw_ref<const base::DictValue> value_;
  em::ExtensionInstallPolicy::Action action_;
};

// The policy entries for one extension version, sorted by precedence for UI
// presentation purposes. `primary` is the entry that "wins"; `conflicts` have a
// different value and `superseded` have the same value.
struct AggregatedPolicyEntries {
  PolicyEntryData primary;
  std::vector<PolicyEntryData> conflicts;
  std::vector<PolicyEntryData> superseded;
};

AggregatedPolicyEntries AggregatePolicyEntriesForExtension(
    std::string_view extension_version,
    const policy::PolicyMap::Entry& entry) {
  std::vector<PolicyEntryData> entries;
  entries.reserve(1 + entry.conflicts.size());
  if (const base::DictValue* value =
          FindVersionDict(entry, extension_version)) {
    entries.emplace_back(&entry, value);
  }
  for (const auto& conflict : entry.conflicts) {
    if (const base::DictValue* value =
            FindVersionDict(conflict.entry(), extension_version)) {
      entries.emplace_back(&conflict.entry(), value);
    }
  }
  CHECK(!entries.empty());

  std::ranges::sort(entries, std::greater<>());

  AggregatedPolicyEntries aggregated{.primary = entries[0]};
  for (size_t i = 1; i < entries.size(); ++i) {
    if (aggregated.primary.value() == entries[i].value()) {
      aggregated.superseded.push_back(entries[i]);
    } else {
      aggregated.conflicts.push_back(entries[i]);
    }
  }
  return aggregated;
}

// Returns the policy dictionary displayed for one extension version.
base::DictValue GetAggregatedPolicyValueForExtension(
    std::string_view extension_version,
    const policy::PolicyMap::Entry& entry) {
  const AggregatedPolicyEntries aggregated =
      AggregatePolicyEntriesForExtension(extension_version, entry);

  base::DictValue dict = aggregated.primary.ToDict();
  if (!aggregated.conflicts.empty()) {
    dict.Set("conflicts",
             base::ToValueList(aggregated.conflicts, &PolicyEntryData::ToDict));
  }
  if (!aggregated.superseded.empty()) {
    dict.Set("superseded", base::ToValueList(aggregated.superseded,
                                             &PolicyEntryData::ToDict));
  }

  return dict;
}

// Mojo equivalent of `GetAggregatedPolicyValueForExtension()`.
policy::mojom::PolicyPtr GetAggregatedPolicyMojoForExtension(
    const std::string& display_name,
    std::string_view extension_version,
    const policy::PolicyMap::Entry& entry) {
  const AggregatedPolicyEntries aggregated =
      AggregatePolicyEntriesForExtension(extension_version, entry);

  policy::mojom::PolicyPtr policy =
      aggregated.primary.ToMojoPolicy(display_name);
  policy->conflicts =
      base::ToVector(aggregated.conflicts, &PolicyEntryData::ToMojoConflict);
  policy->superseded =
      base::ToVector(aggregated.superseded, &PolicyEntryData::ToMojoConflict);
  return policy;
}

base::DictValue GetPoliciesValuesDict(base::DictValue policies_values_dict) {
  return base::DictValue().Set(
      policy::kExtensionInstallPoliciesId,
      base::DictValue()
          .Set(policy::kNameKey, policy::kExtensionInstallPoliciesName)
          .Set(policy::kPoliciesKey, std::move(policies_values_dict)));
}

// Describes one (extension, version) policy entry to display on
// chrome://policy. Must not outlive the PolicyMap owned by PolicyService.
struct ExtensionInstallPolicyItem {
  std::string display_name;
  std::string_view extension_version;
  raw_ref<const policy::PolicyMap::Entry> entry;
  bool ignored;
};

// Returns all (extension, version) pairs that have an extension install policy,
// if extension install policy fetching is enabled.
std::vector<ExtensionInstallPolicyItem> GetExtensionInstallPolicies(
    Profile& profile) {
  if (!base::FeatureList::IsEnabled(
          policy::features::kEnableExtensionInstallPolicyFetching)) {
    return {};
  }

  bool policy_checks_enabled = profile.GetPrefs()->GetBoolean(
      extensions::pref_names::kExtensionInstallCloudPolicyChecksEnabled);
#if !BUILDFLAG(IS_CHROMEOS)
  if (g_browser_process && g_browser_process->local_state()) {
    policy_checks_enabled =
        policy_checks_enabled ||
        g_browser_process->local_state()->GetBoolean(
            extensions::pref_names::kExtensionInstallCloudPolicyChecksEnabled);
  }
#endif
  if (!policy_checks_enabled) {
    return {};
  }
  auto* policy_service = GetPolicyService(&profile);
  if (!policy_service) {
    return {};
  }
  const extensions::ExtensionRegistry* registry =
      extensions::ExtensionRegistry::Get(&profile);
  CHECK(registry);

  auto* extension_management =
      extensions::ExtensionManagementFactory::GetForBrowserContext(&profile);
  CHECK(extension_management);

  std::vector<ExtensionInstallPolicyItem> items;
  const policy::PolicyMap& extension_install_policy_map =
      policy_service->GetPolicies(policy::PolicyNamespace(
          policy::POLICY_DOMAIN_EXTENSION_INSTALL, std::string()));
  for (const auto& [extension_id, entry] : extension_install_policy_map) {
    std::vector<std::string_view> version_list;
    CollectVersions(entry, version_list);
    for (const auto& conflict : entry.conflicts) {
      CollectVersions(conflict.entry(), version_list);
    }
    base::flat_set<std::string_view> versions(std::move(version_list));
    if (versions.empty()) {
      continue;
    }

    const bool is_ignored =
        extension_management->IsInstallationExplicitlyAllowed(extension_id) ||
        extension_management->IsInstallationExplicitlyBlocked(extension_id);

    const extensions::Extension* extension =
        registry->GetInstalledExtension(extension_id);
    for (std::string_view extension_version : versions) {
      std::string display_name =
          extension ? absl::StrFormat("%s (%s@%s)", extension->name(),
                                      extension_id, extension_version)
                    : absl::StrFormat("%s@%s", extension_id, extension_version);
      items.push_back({
          .display_name = std::move(display_name),
          .extension_version = extension_version,
          .entry = raw_ref(entry),
          .ignored = is_ignored,
      });
    }
  }
  return items;
}

}  // namespace

ExtensionInstallPoliciesValueProvider::ExtensionInstallPoliciesValueProvider(
    Profile* profile,
    policy::ExtensionInstallPolicyService* service)
    : profile_(raw_ref<Profile>::from_ptr(profile)) {
  CHECK(service);
  observation_.Observe(service);
}

ExtensionInstallPoliciesValueProvider::
    ~ExtensionInstallPoliciesValueProvider() = default;

base::DictValue ExtensionInstallPoliciesValueProvider::GetValues() {
  // Create a `dict` value like this:
  // {
  //   "Extension Name (aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa@1.2.3)": {
  //     "level": "mandatory",
  //     "scope": "machine",
  //     "source": "cloud",
  //     "value": {
  //       "action": "blocked",
  //       "reasons": ["category", "risk_score"]
  //     },
  //     "conflicts": [ ... ],
  //     "superseded": [ ... ]
  //   },
  //   ...
  // }
  base::DictValue policies_values_dict;
  for (const auto& item : GetExtensionInstallPolicies(*profile_)) {
    base::DictValue policy_dict = GetAggregatedPolicyValueForExtension(
        item.extension_version, *item.entry);
    if (item.ignored) {
      policy_dict.Set("ignored", true);
      policy_dict.Set(
          "info",
          l10n_util::GetStringUTF16(
              IDS_POLICY_EXTENSION_INSTALL_IGNORED_BY_INSTALLATION_MODE));
    }
    policies_values_dict.Set(item.display_name, std::move(policy_dict));
  }
  return GetPoliciesValuesDict(std::move(policies_values_dict));
}

policy::PolicyGroupMojoMap
ExtensionInstallPoliciesValueProvider::GetValuesMojo() const {
  auto group = policy::mojom::PolicyGroup::New();
  group->name = policy::kExtensionInstallPoliciesName;
  group->policies =
      base::flat_map<std::string, policy::mojom::PolicyPtr>(base::ToVector(
          GetExtensionInstallPolicies(*profile_),
          [](ExtensionInstallPolicyItem& item) {
            policy::mojom::PolicyPtr policy =
                GetAggregatedPolicyMojoForExtension(
                    item.display_name, item.extension_version, *item.entry);
            if (item.ignored) {
              policy->ignored = true;
              policy->info = l10n_util::GetStringUTF8(
                  IDS_POLICY_EXTENSION_INSTALL_IGNORED_BY_INSTALLATION_MODE);
            }
            return std::pair(std::move(item.display_name), std::move(policy));
          }));

  policy::PolicyGroupMojoMap policy_values;
  policy_values.emplace(policy::kExtensionInstallPoliciesId, std::move(group));
  return policy_values;
}

base::DictValue ExtensionInstallPoliciesValueProvider::GetNames() {
  if (!base::FeatureList::IsEnabled(
          policy::features::kEnableExtensionInstallPolicyFetching)) {
    return base::DictValue();
  }
  return base::DictValue().Set(
      policy::kExtensionInstallPoliciesId,
      base::DictValue()
          .Set(policy::kNameKey, policy::kExtensionInstallPoliciesName)
          .Set(policy::kPolicyNamesKey, base::ListValue()));
}

policy::PolicyGroupNamesMojoMap
ExtensionInstallPoliciesValueProvider::GetNamesMojo() const {
  policy::PolicyGroupNamesMojoMap names;
  if (!base::FeatureList::IsEnabled(
          policy::features::kEnableExtensionInstallPolicyFetching)) {
    return names;
  }
  names.emplace(
      policy::kExtensionInstallPoliciesId,
      policy::mojom::PolicyGroupNames::New(
          policy::kExtensionInstallPoliciesName, std::vector<std::string>()));
  return names;
}

void ExtensionInstallPoliciesValueProvider::OnExtensionInstallPolicyUpdated() {
  NotifyValueChange();
}
