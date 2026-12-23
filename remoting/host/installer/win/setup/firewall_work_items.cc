// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/installer/win/setup/firewall_work_items.h"

#include <objbase.h>

#include <windows.h>

#include <netfw.h>
#include <oleauto.h>
#include <wrl/client.h>

#include <array>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/no_destructor.h"
#include "base/strings/utf_string_conversions.h"
#include "base/threading/scoped_blocking_call.h"
#include "base/uuid.h"
#include "base/win/scoped_bstr.h"
#include "base/win/scoped_variant.h"
#include "remoting/host/installer/win/setup/installer_constants.h"

namespace remoting::installer {

namespace {

constexpr auto kFirewallRuleBinaries = std::to_array<const wchar_t*>({
    kNetworkBinaryName,
    kPeerConnectionBinaryName,
});

bool EqualsIgnoreCase(const wchar_t* a, const std::wstring& b) {
  return a && ::CompareStringOrdinal(a, -1, b.c_str(), -1,
                                     /*bIgnoreCase=*/TRUE) == CSTR_EQUAL;
}

Microsoft::WRL::ComPtr<INetFwRules> GetFirewallRules() {
  Microsoft::WRL::ComPtr<INetFwPolicy2> policy;
  HRESULT hr = ::CoCreateInstance(CLSID_NetFwPolicy2, nullptr,
                                  CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&policy));
  if (FAILED(hr)) {
    LOG(WARNING) << "Failed to create INetFwPolicy2: "
                 << logging::SystemErrorCodeToString(hr);
    return nullptr;
  }

  Microsoft::WRL::ComPtr<INetFwRules> rules;
  hr = policy->get_Rules(&rules);
  if (FAILED(hr)) {
    LOG(WARNING) << "Failed to get INetFwRules: "
                 << logging::SystemErrorCodeToString(hr);
    return nullptr;
  }
  return rules;
}

std::optional<std::vector<Microsoft::WRL::ComPtr<INetFwRule>>>
FindMatchingRules(INetFwRules* firewall_rules,
                  const std::wstring& rule_name,
                  const base::FilePath& app_path) {
  Microsoft::WRL::ComPtr<IUnknown> rules_enum_unknown;
  HRESULT hr = firewall_rules->get__NewEnum(&rules_enum_unknown);
  if (FAILED(hr)) {
    LOG(WARNING) << "Failed to enumerate Windows Firewall rules: "
                 << logging::SystemErrorCodeToString(hr);
    return std::nullopt;
  }

  Microsoft::WRL::ComPtr<IEnumVARIANT> rules_enum;
  hr = rules_enum_unknown.As(&rules_enum);
  if (FAILED(hr)) {
    LOG(WARNING) << "Failed to query IEnumVARIANT for Windows Firewall rules: "
                 << logging::SystemErrorCodeToString(hr);
    return std::nullopt;
  }

  std::vector<Microsoft::WRL::ComPtr<INetFwRule>> matching_rules;
  for (;;) {
    base::win::ScopedVariant rule_var;
    hr = rules_enum->Next(1, rule_var.Receive(), nullptr);
    if (FAILED(hr)) {
      LOG(WARNING) << "IEnumVARIANT::Next failed for Windows Firewall rules: "
                   << logging::SystemErrorCodeToString(hr);
      return std::nullopt;
    }
    if (hr != S_OK) {
      break;
    }
    if (rule_var.type() != VT_DISPATCH || !V_DISPATCH(rule_var.ptr())) {
      continue;
    }

    Microsoft::WRL::ComPtr<INetFwRule> rule;
    hr = V_DISPATCH(rule_var.ptr())->QueryInterface(IID_PPV_ARGS(&rule));
    if (FAILED(hr)) {
      continue;
    }

    base::win::ScopedBstr name;
    if (FAILED(rule->get_Name(name.Receive())) ||
        !EqualsIgnoreCase(name.Get(), rule_name)) {
      continue;
    }

    base::win::ScopedBstr path;
    if (FAILED(rule->get_ApplicationName(path.Receive())) || !path.Get() ||
        !base::FilePath::CompareEqualIgnoreCase(path.Get(), app_path.value())) {
      continue;
    }

    NET_FW_RULE_DIRECTION direction = NET_FW_RULE_DIR_MAX;
    if (FAILED(rule->get_Direction(&direction)) ||
        direction != NET_FW_RULE_DIR_IN) {
      continue;
    }

    NET_FW_ACTION action = NET_FW_ACTION_MAX;
    if (FAILED(rule->get_Action(&action)) || action != NET_FW_ACTION_ALLOW) {
      continue;
    }

    matching_rules.push_back(std::move(rule));
  }

  return matching_rules;
}

bool RemoveRuleHandles(
    INetFwRules* firewall_rules,
    const std::wstring& original_rule_name,
    const std::vector<Microsoft::WRL::ComPtr<INetFwRule>>& rules) {
  bool all_removed = true;
  for (const Microsoft::WRL::ComPtr<INetFwRule>& rule : rules) {
    // Multiple firewall rules (for different binaries) share
    // `original_rule_name`. Rename this specific rule to a unique temporary
    // name before removing it so `INetFwRules::Remove()` cannot delete a
    // sibling rule by name.
    base::win::ScopedBstr unique_name(
        base::ASCIIToWide(base::Uuid::GenerateRandomV4().AsLowercaseString()));
    HRESULT hr = rule->put_Name(unique_name.Get());
    if (FAILED(hr)) {
      LOG(WARNING) << "Failed to rename Windows Firewall rule before removal: "
                   << logging::SystemErrorCodeToString(hr);
      all_removed = false;
      continue;
    }

    hr = firewall_rules->Remove(unique_name.Get());
    if (FAILED(hr)) {
      LOG(WARNING) << "Failed to remove Windows Firewall rule: "
                   << logging::SystemErrorCodeToString(hr);
      // Restore the original name so the rule is not left persisted under a
      // random UUID where future upgrades or uninstalls cannot match it.
      HRESULT restore_hr =
          rule->put_Name(base::win::ScopedBstr(original_rule_name).Get());
      if (FAILED(restore_hr)) {
        LOG(WARNING) << "Failed to restore Windows Firewall rule name after "
                        "removal failure: "
                     << logging::SystemErrorCodeToString(restore_hr);
        // Best-effort disable so an unmatchable UUID-named allow rule does not
        // remain active.
        rule->put_Enabled(VARIANT_FALSE);
      }
      all_removed = false;
    }
  }
  return all_removed;
}

bool RemoveMatchingRules(INetFwRules* firewall_rules,
                         const std::wstring& rule_name,
                         const base::FilePath& app_path) {
  std::optional<std::vector<Microsoft::WRL::ComPtr<INetFwRule>>>
      matching_rules = FindMatchingRules(firewall_rules, rule_name, app_path);
  if (!matching_rules.has_value()) {
    return false;
  }
  return RemoveRuleHandles(firewall_rules, rule_name, *matching_rules);
}

class DefaultFirewallManager : public FirewallManager {
 public:
  // FirewallManager:
  AddFirewallRuleResult AddAllowRule(const std::wstring& rule_name,
                                     const base::FilePath& app_path) override {
    base::ScopedBlockingCall scoped_blocking_call(
        FROM_HERE, base::BlockingType::MAY_BLOCK);
    Microsoft::WRL::ComPtr<INetFwRules> firewall_rules = GetFirewallRules();
    if (!firewall_rules) {
      return AddFirewallRuleResult::kFailed;
    }

    // Collect pre-existing matching inbound allow rules before adding the
    // replacement so a failure while creating or adding the new rule never
    // leaves the host without its working rule. If enumeration fails, fail
    // without adding so rollback cannot leak an untracked rule and updates
    // cannot accumulate duplicates.
    std::optional<std::vector<Microsoft::WRL::ComPtr<INetFwRule>>>
        existing_rules =
            FindMatchingRules(firewall_rules.Get(), rule_name, app_path);
    if (!existing_rules.has_value()) {
      return AddFirewallRuleResult::kFailed;
    }
    const bool existed_previously = !existing_rules->empty();

    Microsoft::WRL::ComPtr<INetFwRule> rule;
    HRESULT hr = ::CoCreateInstance(CLSID_NetFwRule, nullptr,
                                    CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&rule));
    if (FAILED(hr)) {
      LOG(WARNING) << "Failed to create INetFwRule: "
                   << logging::SystemErrorCodeToString(hr);
      return AddFirewallRuleResult::kFailed;
    }

    // Configure the rule as enabled across all profiles and remote addresses,
    // intentionally resetting any prior matching allow rule on upgrade
    // (matching legacy WiX `FirewallException` behavior).
    if (FAILED(hr = rule->put_Name(base::win::ScopedBstr(rule_name).Get())) ||
        FAILED(hr = rule->put_ApplicationName(
                   base::win::ScopedBstr(app_path.value()).Get())) ||
        FAILED(hr = rule->put_Protocol(NET_FW_IP_PROTOCOL_ANY)) ||
        FAILED(hr = rule->put_Direction(NET_FW_RULE_DIR_IN)) ||
        FAILED(hr = rule->put_Profiles(NET_FW_PROFILE2_ALL)) ||
        FAILED(hr = rule->put_RemoteAddresses(
                   base::win::ScopedBstr(L"*").Get())) ||
        FAILED(hr = rule->put_Action(NET_FW_ACTION_ALLOW)) ||
        FAILED(hr = rule->put_Enabled(VARIANT_TRUE))) {
      LOG(WARNING) << "Failed to configure Windows Firewall rule for "
                   << app_path.value() << ": "
                   << logging::SystemErrorCodeToString(hr);
      return AddFirewallRuleResult::kFailed;
    }

    hr = firewall_rules->Add(rule.Get());
    if (FAILED(hr)) {
      LOG(WARNING) << "Failed to add Windows Firewall rule for "
                   << app_path.value() << ": "
                   << logging::SystemErrorCodeToString(hr);
      return AddFirewallRuleResult::kFailed;
    }

    // Clean up any pre-existing duplicate rules now that the replacement rule
    // is in place.
    if (!existing_rules->empty()) {
      RemoveRuleHandles(firewall_rules.Get(), rule_name, *existing_rules);
    }

    return existed_previously ? AddFirewallRuleResult::kReplacedExisting
                              : AddFirewallRuleResult::kAddedNew;
  }

  bool RemoveRules(const std::wstring& rule_name,
                   const base::FilePath& app_path) override {
    base::ScopedBlockingCall scoped_blocking_call(
        FROM_HERE, base::BlockingType::MAY_BLOCK);
    Microsoft::WRL::ComPtr<INetFwRules> firewall_rules = GetFirewallRules();
    if (!firewall_rules) {
      return false;
    }
    return RemoveMatchingRules(firewall_rules.Get(), rule_name, app_path);
  }
};

FirewallManager* g_firewall_manager_for_testing = nullptr;

}  // namespace

FirewallManager::FirewallManager() = default;
FirewallManager::~FirewallManager() = default;

FirewallManager& GetFirewallManager() {
  if (g_firewall_manager_for_testing) {
    return *g_firewall_manager_for_testing;
  }
  static base::NoDestructor<DefaultFirewallManager> default_manager;
  return *default_manager;
}

void SetFirewallManagerForTesting(FirewallManager* firewall_manager) {
  g_firewall_manager_for_testing = firewall_manager;
}

AddFirewallRulesWorkItem::AddFirewallRulesWorkItem(
    const base::FilePath& install_dir)
    : install_dir_(install_dir) {}

AddFirewallRulesWorkItem::~AddFirewallRulesWorkItem() = default;

bool AddFirewallRulesWorkItem::DoImpl() {
  FirewallManager& firewall_manager = GetFirewallManager();
  for (const wchar_t* binary_name : kFirewallRuleBinaries) {
    base::FilePath app_path = install_dir_.Append(binary_name);
    switch (firewall_manager.AddAllowRule(kProductName, app_path)) {
      case AddFirewallRuleResult::kAddedNew:
        added_app_paths_.push_back(std::move(app_path));
        break;
      case AddFirewallRuleResult::kReplacedExisting:
        break;
      case AddFirewallRuleResult::kFailed:
        // Failure details are already logged by `FirewallManager`.
        break;
    }
  }
  // Best-effort, matching the legacy WiX `IgnoreFailure="yes"` behavior so
  // machines with Windows Firewall disabled can still install.
  return true;
}

void AddFirewallRulesWorkItem::RollbackImpl() {
  FirewallManager& firewall_manager = GetFirewallManager();
  for (const base::FilePath& app_path : std::views::reverse(added_app_paths_)) {
    if (!firewall_manager.RemoveRules(kProductName, app_path)) {
      LOG(WARNING) << "Failed to remove Windows Firewall rule for "
                   << app_path.value() << " during rollback.";
    }
  }
  added_app_paths_.clear();
}

RemoveFirewallRulesWorkItem::RemoveFirewallRulesWorkItem(
    const base::FilePath& install_dir)
    : install_dir_(install_dir) {}

RemoveFirewallRulesWorkItem::~RemoveFirewallRulesWorkItem() = default;

bool RemoveFirewallRulesWorkItem::DoImpl() {
  FirewallManager& firewall_manager = GetFirewallManager();
  for (const wchar_t* binary_name : kFirewallRuleBinaries) {
    base::FilePath app_path = install_dir_.Append(binary_name);
    if (!firewall_manager.RemoveRules(kProductName, app_path)) {
      LOG(WARNING) << "Failed to remove Windows Firewall rule for "
                   << app_path.value();
    }
  }
  // Best-effort, matching the legacy WiX `IgnoreFailure="yes"` behavior.
  return true;
}

void RemoveFirewallRulesWorkItem::RollbackImpl() {
  // Uninstall rollback is disabled.
}

}  // namespace remoting::installer
