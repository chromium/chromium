// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/installer/win/setup/setup_work_items.h"

#include <memory>
#include <string>
#include <utility>

#include "base/memory/ref_counted.h"
#include "chrome/installer/util/work_item.h"
#include "chrome/installer/util/work_item_list.h"
#include "remoting/host/installer/win/setup/file_work_items.h"
#include "remoting/host/installer/win/setup/firewall_work_items.h"
#include "remoting/host/installer/win/setup/installer_constants.h"
#include "remoting/host/installer/win/setup/registry_work_items.h"
#include "remoting/host/installer/win/setup/service_work_items.h"

namespace remoting::installer {

std::unique_ptr<WorkItemList> CreateInstallWorkItemList(
    const base::FilePath& source_dir,
    const base::FilePath& install_dir,
    const base::FilePath& host_config_path,
    bool restore_auto_start) {
  std::unique_ptr<WorkItemList> list(WorkItem::CreateWorkItemList());
  auto was_running_before_setup =
      base::MakeRefCounted<base::RefCountedData<bool>>(false);

  list->AddCreateDirWorkItem(install_dir);
  list->AddWorkItem(new GrantInstallDirAppContainerAccessWorkItem(install_dir));
  list->AddWorkItem(new SecureConfigDirWorkItem(host_config_path.DirName()));
  list->AddWorkItem(new StopServiceWorkItem(was_running_before_setup));
  list->AddWorkItem(new DeployFilesWorkItem(source_dir, install_dir));
  list->AddWorkItem(new HostRegistryWorkItem(install_dir));
  list->AddWorkItem(new AddFirewallRulesWorkItem(install_dir));
  base::FilePath host_binary = install_dir.Append(kHostBinaryName);
  list->AddWorkItem(
      new InstallOrUpdateServiceWorkItem(host_binary, host_config_path));
  list->AddWorkItem(new StartServiceWorkItem(
      host_config_path, /*require_enabled_or_running=*/true,
      std::move(was_running_before_setup), restore_auto_start));

  return list;
}

std::unique_ptr<WorkItemList> CreateUpdatePendingWorkItemList(
    const base::FilePath& source_dir,
    const base::FilePath& install_dir,
    const base::FilePath& host_config_path,
    std::wstring event_name_for_testing) {
  std::unique_ptr<WorkItemList> list(WorkItem::CreateWorkItemList());

  list->AddCreateDirWorkItem(install_dir);
  list->AddWorkItem(new GrantInstallDirAppContainerAccessWorkItem(install_dir));
  list->AddWorkItem(new SecureConfigDirWorkItem(host_config_path.DirName()));
  list->AddWorkItem(new DeployFilesWorkItem(source_dir, install_dir));
  list->AddWorkItem(new HostRegistryWorkItem(install_dir));
  list->AddWorkItem(new AddFirewallRulesWorkItem(install_dir));
  base::FilePath host_binary = install_dir.Append(kHostBinaryName);
  list->AddWorkItem(
      new InstallOrUpdateServiceWorkItem(host_binary, host_config_path));
  list->AddWorkItem(WorkItem::CreateConditionalWorkItem(
      std::make_unique<ConditionEventExists>(event_name_for_testing),
      std::make_unique<SignalUpdatePendingWorkItem>(event_name_for_testing),
      std::make_unique<StartServiceWorkItem>(
          host_config_path, /*require_enabled_or_running=*/true)));

  return list;
}

std::unique_ptr<WorkItemList> CreateUninstallWorkItemList(
    const base::FilePath& install_dir) {
  std::unique_ptr<WorkItemList> list(WorkItem::CreateWorkItemList());
  list->set_rollback_enabled(false);

  list->AddWorkItem(new StopServiceWorkItem());
  list->AddWorkItem(new UninstallServiceWorkItem());
  list->AddWorkItem(new RemoveFirewallRulesWorkItem(install_dir));
  list->AddWorkItem(new UnregisterRegistryWorkItem());
  list->AddWorkItem(new DeleteFilesWorkItem(install_dir));

  return list;
}

}  // namespace remoting::installer
