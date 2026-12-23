// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_HOST_INSTALLER_WIN_SETUP_FIREWALL_WORK_ITEMS_H_
#define REMOTING_HOST_INSTALLER_WIN_SETUP_FIREWALL_WORK_ITEMS_H_

// Chrome Remote Desktop Windows Firewall `WorkItem`s and `FirewallManager`
// abstraction for the Windows host installer.

#include <string>
#include <vector>

#include "base/files/file_path.h"
#include "chrome/installer/util/work_item.h"

namespace remoting::installer {

// Result of adding an inbound allow rule via `FirewallManager::AddAllowRule()`.
enum class AddFirewallRuleResult {
  // Adding the rule failed.
  kFailed,
  // No matching rule existed previously; a new rule was added.
  kAddedNew,
  // A matching inbound allow rule already existed; the new rule was added and
  // cleanup of existing matching rules was attempted.
  kReplacedExisting,
};

// Interface for managing Windows Firewall rules, allowing firewall WorkItems
// and setup pipeline tests to run without modifying the machine's real Windows
// Firewall configuration.
class FirewallManager {
 public:
  FirewallManager(const FirewallManager&) = delete;
  FirewallManager& operator=(const FirewallManager&) = delete;
  virtual ~FirewallManager();

  // Adds an inbound allow rule across all firewall profiles and remote scopes
  // for `app_path`, then removes any previously existing inbound allow rules
  // matching `rule_name` and `app_path` so upgrades are non-destructive.
  virtual AddFirewallRuleResult AddAllowRule(
      const std::wstring& rule_name,
      const base::FilePath& app_path) = 0;

  // Removes all inbound allow firewall rules matching `rule_name` and
  // `app_path`.
  virtual bool RemoveRules(const std::wstring& rule_name,
                           const base::FilePath& app_path) = 0;

 protected:
  FirewallManager();
};

// Returns the `FirewallManager` used by the firewall WorkItems: the testing
// override if one is set, or the default `INetFwPolicy2`-backed implementation.
FirewallManager& GetFirewallManager();

// Overrides the default `INetFwPolicy2`-backed `FirewallManager` for testing.
// Passing `nullptr` restores the default implementation.
void SetFirewallManagerForTesting(FirewallManager* firewall_manager);

// A best-effort WorkItem that adds Windows Firewall allow rules for the host
// network (`remoting_network.exe`) and peer connection
// (`remoting_peer_connection.exe`) executables, matching the legacy WiX
// `<fire:FirewallException>` rules (`Profile="all"`, `Scope="any"`,
// `IgnoreFailure="yes"`). On rollback, removes only rules that did not exist
// before this WorkItem executed.
class AddFirewallRulesWorkItem : public WorkItem {
 public:
  explicit AddFirewallRulesWorkItem(const base::FilePath& install_dir);
  AddFirewallRulesWorkItem(const AddFirewallRulesWorkItem&) = delete;
  AddFirewallRulesWorkItem& operator=(const AddFirewallRulesWorkItem&) = delete;
  ~AddFirewallRulesWorkItem() override;

 private:
  // WorkItem:
  bool DoImpl() override;
  void RollbackImpl() override;

  base::FilePath install_dir_;
  std::vector<base::FilePath> added_app_paths_;
};

// A best-effort WorkItem that removes the Chrome Remote Desktop Windows
// Firewall rules for executables under `install_dir`.
class RemoveFirewallRulesWorkItem : public WorkItem {
 public:
  explicit RemoveFirewallRulesWorkItem(const base::FilePath& install_dir);
  RemoveFirewallRulesWorkItem(const RemoveFirewallRulesWorkItem&) = delete;
  RemoveFirewallRulesWorkItem& operator=(const RemoveFirewallRulesWorkItem&) =
      delete;
  ~RemoveFirewallRulesWorkItem() override;

 private:
  // WorkItem:
  bool DoImpl() override;
  void RollbackImpl() override;

  base::FilePath install_dir_;
};

}  // namespace remoting::installer

#endif  // REMOTING_HOST_INSTALLER_WIN_SETUP_FIREWALL_WORK_ITEMS_H_
