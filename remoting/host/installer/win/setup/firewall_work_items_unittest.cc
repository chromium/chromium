// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/installer/win/setup/firewall_work_items.h"

#include <objbase.h>

#include <windows.h>

#include <netfw.h>
#include <oleauto.h>
#include <wrl/client.h>

#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/process/process_info.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/uuid.h"
#include "base/win/scoped_bstr.h"
#include "base/win/scoped_com_initializer.h"
#include "base/win/scoped_variant.h"
#include "remoting/host/installer/win/setup/installer_constants.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace remoting::installer {

namespace {

using RuleKey = std::pair<std::wstring, std::wstring>;

class FakeFirewallManager : public FirewallManager {
 public:
  // FirewallManager:
  AddFirewallRuleResult AddAllowRule(const std::wstring& rule_name,
                                     const base::FilePath& app_path) override {
    if (fail_add_for_paths_.contains(app_path.value())) {
      return AddFirewallRuleResult::kFailed;
    }
    const bool existed = rules_.contains(RuleKey{rule_name, app_path.value()});
    rules_.emplace(rule_name, app_path.value());
    return existed ? AddFirewallRuleResult::kReplacedExisting
                   : AddFirewallRuleResult::kAddedNew;
  }

  bool RemoveRules(const std::wstring& rule_name,
                   const base::FilePath& app_path) override {
    if (fail_remove_for_paths_.contains(app_path.value())) {
      return false;
    }
    rules_.erase(RuleKey{rule_name, app_path.value()});
    return true;
  }

  bool HasRule(const std::wstring& rule_name,
               const base::FilePath& app_path) const {
    return rules_.contains(RuleKey{rule_name, app_path.value()});
  }

  void SeedRule(const std::wstring& rule_name, const base::FilePath& app_path) {
    rules_.emplace(rule_name, app_path.value());
  }

  void FailAddForPath(const base::FilePath& app_path) {
    fail_add_for_paths_.insert(app_path.value());
  }

  void FailRemoveForPath(const base::FilePath& app_path) {
    fail_remove_for_paths_.insert(app_path.value());
  }

  const std::set<RuleKey>& rules() const { return rules_; }

 private:
  std::set<RuleKey> rules_;
  std::set<std::wstring> fail_add_for_paths_;
  std::set<std::wstring> fail_remove_for_paths_;
};

bool EqualsIgnoreCase(const wchar_t* a, const std::wstring& b) {
  return a && ::CompareStringOrdinal(a, -1, b.c_str(), -1,
                                     /*bIgnoreCase=*/TRUE) == CSTR_EQUAL;
}

Microsoft::WRL::ComPtr<INetFwRules> OpenSystemFirewallRules() {
  Microsoft::WRL::ComPtr<INetFwPolicy2> policy;
  if (FAILED(::CoCreateInstance(CLSID_NetFwPolicy2, nullptr,
                                CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&policy)))) {
    return nullptr;
  }
  Microsoft::WRL::ComPtr<INetFwRules> rules;
  if (FAILED(policy->get_Rules(&rules))) {
    return nullptr;
  }
  return rules;
}

std::vector<Microsoft::WRL::ComPtr<INetFwRule>> FindSystemFirewallRules(
    INetFwRules* firewall_rules,
    const std::wstring& rule_name,
    std::optional<base::FilePath> app_path = std::nullopt) {
  std::vector<Microsoft::WRL::ComPtr<INetFwRule>> matches;
  Microsoft::WRL::ComPtr<IUnknown> enum_unknown;
  if (FAILED(firewall_rules->get__NewEnum(&enum_unknown))) {
    return matches;
  }
  Microsoft::WRL::ComPtr<IEnumVARIANT> rules_enum;
  if (FAILED(enum_unknown.As(&rules_enum))) {
    return matches;
  }
  for (;;) {
    base::win::ScopedVariant rule_var;
    if (rules_enum->Next(1, rule_var.Receive(), nullptr) != S_OK) {
      break;
    }
    if (rule_var.type() != VT_DISPATCH || !V_DISPATCH(rule_var.ptr())) {
      continue;
    }
    Microsoft::WRL::ComPtr<INetFwRule> rule;
    if (FAILED(
            V_DISPATCH(rule_var.ptr())->QueryInterface(IID_PPV_ARGS(&rule)))) {
      continue;
    }
    base::win::ScopedBstr name;
    if (FAILED(rule->get_Name(name.Receive())) ||
        !EqualsIgnoreCase(name.Get(), rule_name)) {
      continue;
    }
    if (app_path.has_value()) {
      base::win::ScopedBstr path;
      if (FAILED(rule->get_ApplicationName(path.Receive())) || !path.Get() ||
          !base::FilePath::CompareEqualIgnoreCase(path.Get(),
                                                  app_path->value())) {
        continue;
      }
    }
    matches.push_back(std::move(rule));
  }
  return matches;
}

void DeleteAllSystemRulesByName(INetFwRules* firewall_rules,
                                const std::wstring& rule_name) {
  for (const Microsoft::WRL::ComPtr<INetFwRule>& rule :
       FindSystemFirewallRules(firewall_rules, rule_name)) {
    base::win::ScopedBstr unique_name(
        base::ASCIIToWide(base::Uuid::GenerateRandomV4().AsLowercaseString()));
    if (SUCCEEDED(rule->put_Name(unique_name.Get()))) {
      firewall_rules->Remove(unique_name.Get());
    }
  }
}

bool AddCustomSystemRule(INetFwRules* firewall_rules,
                         const std::wstring& rule_name,
                         const base::FilePath& app_path,
                         NET_FW_RULE_DIRECTION direction,
                         NET_FW_ACTION action,
                         long profiles = NET_FW_PROFILE2_ALL,
                         VARIANT_BOOL enabled = VARIANT_TRUE) {
  Microsoft::WRL::ComPtr<INetFwRule> rule;
  if (FAILED(::CoCreateInstance(CLSID_NetFwRule, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&rule)))) {
    return false;
  }
  if (FAILED(rule->put_Name(base::win::ScopedBstr(rule_name).Get())) ||
      FAILED(rule->put_ApplicationName(
          base::win::ScopedBstr(app_path.value()).Get())) ||
      FAILED(rule->put_Protocol(NET_FW_IP_PROTOCOL_ANY)) ||
      FAILED(rule->put_Direction(direction)) ||
      FAILED(rule->put_Profiles(profiles)) ||
      FAILED(rule->put_Action(action)) || FAILED(rule->put_Enabled(enabled))) {
    return false;
  }
  return SUCCEEDED(firewall_rules->Add(rule.Get()));
}

}  // namespace

class FirewallWorkItemsTest : public testing::Test {
 protected:
  void SetUp() override {
    install_dir_ = base::FilePath(L"C:\\Program Files\\TestCRD");
    network_exe_ = install_dir_.Append(kNetworkBinaryName);
    peer_connection_exe_ = install_dir_.Append(kPeerConnectionBinaryName);
    SetFirewallManagerForTesting(&fake_firewall_manager_);
  }

  void TearDown() override { SetFirewallManagerForTesting(nullptr); }

  base::FilePath install_dir_;
  base::FilePath network_exe_;
  base::FilePath peer_connection_exe_;
  FakeFirewallManager fake_firewall_manager_;
};

TEST_F(FirewallWorkItemsTest, AddFirewallRules_AddsBothRulesAndRollsBack) {
  AddFirewallRulesWorkItem item(install_dir_);
  ASSERT_TRUE(item.Do());

  EXPECT_TRUE(fake_firewall_manager_.HasRule(kProductName, network_exe_));
  EXPECT_TRUE(
      fake_firewall_manager_.HasRule(kProductName, peer_connection_exe_));
  EXPECT_EQ(fake_firewall_manager_.rules().size(), 2u);

  item.Rollback();
  EXPECT_FALSE(fake_firewall_manager_.HasRule(kProductName, network_exe_));
  EXPECT_FALSE(
      fake_firewall_manager_.HasRule(kProductName, peer_connection_exe_));
  EXPECT_TRUE(fake_firewall_manager_.rules().empty());
}

TEST_F(FirewallWorkItemsTest,
       AddFirewallRules_RollbackPreservesPreExistingRules) {
  fake_firewall_manager_.SeedRule(kProductName, network_exe_);

  AddFirewallRulesWorkItem item(install_dir_);
  ASSERT_TRUE(item.Do());
  EXPECT_TRUE(fake_firewall_manager_.HasRule(kProductName, network_exe_));
  EXPECT_TRUE(
      fake_firewall_manager_.HasRule(kProductName, peer_connection_exe_));

  item.Rollback();
  // Pre-existing network rule stays intact; newly added peer_connection rule
  // is removed.
  EXPECT_TRUE(fake_firewall_manager_.HasRule(kProductName, network_exe_));
  EXPECT_FALSE(
      fake_firewall_manager_.HasRule(kProductName, peer_connection_exe_));
}

TEST_F(FirewallWorkItemsTest, AddFirewallRules_BestEffortOnFailure) {
  // Seed a pre-existing rule for `network_exe_` and fail its replacement so
  // rollback is verified via observable state (the pre-existing rule must
  // survive while the newly added `peer_connection_exe_` rule is removed).
  fake_firewall_manager_.SeedRule(kProductName, network_exe_);
  fake_firewall_manager_.FailAddForPath(network_exe_);

  AddFirewallRulesWorkItem item(install_dir_);
  EXPECT_TRUE(item.Do());
  EXPECT_TRUE(fake_firewall_manager_.HasRule(kProductName, network_exe_));
  EXPECT_TRUE(
      fake_firewall_manager_.HasRule(kProductName, peer_connection_exe_));

  item.Rollback();
  EXPECT_TRUE(fake_firewall_manager_.HasRule(kProductName, network_exe_));
  EXPECT_FALSE(
      fake_firewall_manager_.HasRule(kProductName, peer_connection_exe_));
}

TEST_F(FirewallWorkItemsTest, RemoveFirewallRules_RemovesBothRules) {
  fake_firewall_manager_.SeedRule(kProductName, network_exe_);
  fake_firewall_manager_.SeedRule(kProductName, peer_connection_exe_);
  // An unrelated rule with a different name must remain untouched.
  fake_firewall_manager_.SeedRule(L"Custom Corp Rule", network_exe_);

  RemoveFirewallRulesWorkItem item(install_dir_);
  EXPECT_TRUE(item.Do());

  EXPECT_FALSE(fake_firewall_manager_.HasRule(kProductName, network_exe_));
  EXPECT_FALSE(
      fake_firewall_manager_.HasRule(kProductName, peer_connection_exe_));
  EXPECT_TRUE(
      fake_firewall_manager_.HasRule(L"Custom Corp Rule", network_exe_));
}

TEST_F(FirewallWorkItemsTest, RemoveFirewallRules_BestEffortOnFailure) {
  fake_firewall_manager_.SeedRule(kProductName, network_exe_);
  fake_firewall_manager_.SeedRule(kProductName, peer_connection_exe_);
  fake_firewall_manager_.FailRemoveForPath(network_exe_);

  RemoveFirewallRulesWorkItem item(install_dir_);
  EXPECT_TRUE(item.Do());
  // Failing to remove the first rule must not skip removing the second.
  EXPECT_TRUE(fake_firewall_manager_.HasRule(kProductName, network_exe_));
  EXPECT_FALSE(
      fake_firewall_manager_.HasRule(kProductName, peer_connection_exe_));
}

// Elevated integration tests exercising the real `INetFwPolicy2`-backed
// `DefaultFirewallManager`.
class DefaultFirewallManagerTest : public testing::Test {
 protected:
  void SetUp() override {
    if (!base::IsCurrentProcessElevated()) {
      GTEST_SKIP() << "Requires an elevated token to modify Windows Firewall.";
    }
    com_initializer_.emplace();
    ASSERT_TRUE(com_initializer_->Succeeded());
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    SetFirewallManagerForTesting(nullptr);

    const std::wstring suffix =
        base::ASCIIToWide(base::Uuid::GenerateRandomV4().AsLowercaseString());
    rule_name_ = base::StrCat({L"RemotingFirewallTest_", suffix});
    other_rule_name_ = base::StrCat({L"RemotingFirewallOtherTest_", suffix});
    path_a_ = temp_dir_.GetPath().Append(kNetworkBinaryName);
    path_b_ = temp_dir_.GetPath().Append(kPeerConnectionBinaryName);
    ASSERT_TRUE(base::WriteFile(path_a_, "a"));
    ASSERT_TRUE(base::WriteFile(path_b_, "b"));

    firewall_rules_ = OpenSystemFirewallRules();
    ASSERT_TRUE(firewall_rules_);
  }

  void TearDown() override {
    if (firewall_rules_) {
      DeleteAllSystemRulesByName(firewall_rules_.Get(), rule_name_);
      DeleteAllSystemRulesByName(firewall_rules_.Get(), other_rule_name_);
      firewall_rules_.Reset();
    }
    com_initializer_.reset();
  }

  std::optional<base::win::ScopedCOMInitializer> com_initializer_;
  base::ScopedTempDir temp_dir_;
  std::wstring rule_name_;
  std::wstring other_rule_name_;
  base::FilePath path_a_;
  base::FilePath path_b_;
  Microsoft::WRL::ComPtr<INetFwRules> firewall_rules_;
};

TEST_F(DefaultFirewallManagerTest,
       AddAllowRule_ConfiguresInboundAllowAllProfiles) {
  FirewallManager& manager = GetFirewallManager();
  ASSERT_EQ(manager.AddAllowRule(rule_name_, path_a_),
            AddFirewallRuleResult::kAddedNew);

  std::vector<Microsoft::WRL::ComPtr<INetFwRule>> rules =
      FindSystemFirewallRules(firewall_rules_.Get(), rule_name_, path_a_);
  ASSERT_EQ(rules.size(), 1u);

  NET_FW_RULE_DIRECTION direction = NET_FW_RULE_DIR_MAX;
  ASSERT_HRESULT_SUCCEEDED(rules[0]->get_Direction(&direction));
  EXPECT_EQ(direction, NET_FW_RULE_DIR_IN);

  NET_FW_ACTION action = NET_FW_ACTION_MAX;
  ASSERT_HRESULT_SUCCEEDED(rules[0]->get_Action(&action));
  EXPECT_EQ(action, NET_FW_ACTION_ALLOW);

  long profiles = 0;
  ASSERT_HRESULT_SUCCEEDED(rules[0]->get_Profiles(&profiles));
  EXPECT_EQ(profiles, NET_FW_PROFILE2_ALL);

  long protocol = 0;
  ASSERT_HRESULT_SUCCEEDED(rules[0]->get_Protocol(&protocol));
  EXPECT_EQ(protocol, NET_FW_IP_PROTOCOL_ANY);

  VARIANT_BOOL enabled = VARIANT_FALSE;
  ASSERT_HRESULT_SUCCEEDED(rules[0]->get_Enabled(&enabled));
  EXPECT_EQ(enabled, VARIANT_TRUE);

  base::win::ScopedBstr remote_addrs;
  ASSERT_HRESULT_SUCCEEDED(
      rules[0]->get_RemoteAddresses(remote_addrs.Receive()));
  EXPECT_TRUE(EqualsIgnoreCase(remote_addrs.Get(), L"*"));
}

TEST_F(DefaultFirewallManagerTest,
       AddAllowRule_ReplacesExistingWithoutDuplicates) {
  // Seed a disabled, restricted-profile inbound allow rule to verify that
  // replacing an existing rule both deduplicates it and resets stale
  // attributes.
  ASSERT_TRUE(AddCustomSystemRule(firewall_rules_.Get(), rule_name_, path_a_,
                                  NET_FW_RULE_DIR_IN, NET_FW_ACTION_ALLOW,
                                  NET_FW_PROFILE2_PRIVATE, VARIANT_FALSE));

  FirewallManager& manager = GetFirewallManager();
  EXPECT_EQ(manager.AddAllowRule(rule_name_, path_a_),
            AddFirewallRuleResult::kReplacedExisting);

  std::vector<Microsoft::WRL::ComPtr<INetFwRule>> rules =
      FindSystemFirewallRules(firewall_rules_.Get(), rule_name_, path_a_);
  ASSERT_EQ(rules.size(), 1u);

  VARIANT_BOOL enabled = VARIANT_FALSE;
  ASSERT_HRESULT_SUCCEEDED(rules[0]->get_Enabled(&enabled));
  EXPECT_EQ(enabled, VARIANT_TRUE);

  long profiles = 0;
  ASSERT_HRESULT_SUCCEEDED(rules[0]->get_Profiles(&profiles));
  EXPECT_EQ(profiles, NET_FW_PROFILE2_ALL);
}

TEST_F(DefaultFirewallManagerTest,
       RemoveRulesPreservesSiblingPathOtherNameOutboundAndBlockRules) {
  FirewallManager& manager = GetFirewallManager();
  // Add sibling `path_b_` before `path_a_` and Block/Outbound rules after
  // `path_a_` so `path_a_` is neither the first nor the last rule with
  // `rule_name_`, catching any by-name deletion that omits unique renaming.
  ASSERT_EQ(manager.AddAllowRule(rule_name_, path_b_),
            AddFirewallRuleResult::kAddedNew);
  ASSERT_EQ(manager.AddAllowRule(rule_name_, path_a_),
            AddFirewallRuleResult::kAddedNew);
  ASSERT_TRUE(AddCustomSystemRule(firewall_rules_.Get(), other_rule_name_,
                                  path_a_, NET_FW_RULE_DIR_IN,
                                  NET_FW_ACTION_ALLOW));
  ASSERT_TRUE(AddCustomSystemRule(firewall_rules_.Get(), rule_name_, path_a_,
                                  NET_FW_RULE_DIR_IN, NET_FW_ACTION_BLOCK));
  ASSERT_TRUE(AddCustomSystemRule(firewall_rules_.Get(), rule_name_, path_a_,
                                  NET_FW_RULE_DIR_OUT, NET_FW_ACTION_ALLOW));

  EXPECT_TRUE(manager.RemoveRules(rule_name_, path_a_));

  // Only the inbound allow rule for `(rule_name_, path_a_)` is removed; both
  // the inbound Block rule and outbound Allow rule with the same name and path
  // must remain intact.
  std::vector<Microsoft::WRL::ComPtr<INetFwRule>> remaining_a =
      FindSystemFirewallRules(firewall_rules_.Get(), rule_name_, path_a_);
  ASSERT_EQ(remaining_a.size(), 2u);
  bool found_inbound_block = false;
  bool found_outbound_allow = false;
  for (const Microsoft::WRL::ComPtr<INetFwRule>& rule : remaining_a) {
    NET_FW_RULE_DIRECTION direction = NET_FW_RULE_DIR_MAX;
    NET_FW_ACTION action = NET_FW_ACTION_MAX;
    ASSERT_HRESULT_SUCCEEDED(rule->get_Direction(&direction));
    ASSERT_HRESULT_SUCCEEDED(rule->get_Action(&action));
    if (direction == NET_FW_RULE_DIR_IN && action == NET_FW_ACTION_BLOCK) {
      found_inbound_block = true;
    } else if (direction == NET_FW_RULE_DIR_OUT &&
               action == NET_FW_ACTION_ALLOW) {
      found_outbound_allow = true;
    }
  }
  EXPECT_TRUE(found_inbound_block);
  EXPECT_TRUE(found_outbound_allow);

  // Sibling allow rule sharing `rule_name_` for `path_b_` survives.
  EXPECT_EQ(FindSystemFirewallRules(firewall_rules_.Get(), rule_name_, path_b_)
                .size(),
            1u);
  // Unrelated rule with a different name for `path_a_` survives.
  EXPECT_EQ(
      FindSystemFirewallRules(firewall_rules_.Get(), other_rule_name_, path_a_)
          .size(),
      1u);
}

}  // namespace remoting::installer
