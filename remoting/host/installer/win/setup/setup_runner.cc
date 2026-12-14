// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/installer/win/setup/setup_runner.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/base_paths.h"
#include "base/check.h"
#include "base/command_line.h"
#include "base/logging.h"
#include "base/path_service.h"
#include "base/threading/platform_thread.h"
#include "base/time/time.h"
#include "chrome/installer/util/work_item.h"
#include "chrome/installer/util/work_item_list.h"
#include "remoting/host/installer/win/setup/installer_constants.h"
#include "remoting/host/installer/win/setup/legacy_msi_util.h"
#include "remoting/host/installer/win/setup/legacy_registry_migration.h"
#include "remoting/host/installer/win/setup/service_util.h"
#include "remoting/host/installer/win/setup/service_work_items.h"
#include "remoting/host/installer/win/setup/setup_work_items.h"

namespace remoting::installer {

namespace {

enum class LegacyMigrationResult {
  kNotNeeded,
  kMigrated,
  kFailed,
};

void HandleLegacyMsiUninstallFailure(LegacyMsiDelegate& delegate,
                                     size_t expected_product_count,
                                     WorkItem& registry_migration) {
  // Only roll back migrated registry values when both the legacy service and
  // all legacy MSI products are confirmed intact. Otherwise the uninstall may
  // have already unregistered the MSI product (for example, returning
  // ERROR_SUCCESS_REBOOT_INITIATED or failing late while a handle keeps the
  // service in kStopPending) or removed the 32-bit originals, and rolling back
  // would permanently delete the only copy of host settings.
  const ServiceStateQueryResult state = GetServiceManager().GetServiceState();
  const bool service_still_installed =
      state != ServiceStateQueryResult::kNotInstalled &&
      state != ServiceStateQueryResult::kError;
  std::optional<std::vector<std::wstring>> remaining_products =
      FindLegacyMsiProducts(delegate);
  const bool legacy_install_intact =
      service_still_installed && remaining_products.has_value() &&
      remaining_products->size() == expected_product_count;
  if (legacy_install_intact) {
    registry_migration.Rollback();
  }
}

// Waits for the legacy `chromoting` service to be deleted after the MSI
// uninstall. If another process still holds a handle to the service, the SCM
// only marks it for deletion and removes it once all handles are closed; the
// new service cannot be created or reconfigured until then. Returns true once
// the service is confirmed absent, or false on SCM query error or timeout.
bool WaitForLegacyServiceDeletion(base::TimeDelta timeout,
                                  base::TimeDelta poll_interval) {
  base::TimeTicks deadline = base::TimeTicks::Now() + timeout;
  while (true) {
    ServiceStateQueryResult state = GetServiceManager().GetServiceState();
    if (state == ServiceStateQueryResult::kNotInstalled) {
      return true;
    }
    if (state == ServiceStateQueryResult::kError) {
      LOG(ERROR) << "Failed to query legacy service state after MSI uninstall.";
      return false;
    }
    if (base::TimeTicks::Now() >= deadline) {
      LOG(ERROR) << "Timed out waiting for the legacy service to be deleted.";
      return false;
    }
    if (poll_interval.is_positive()) {
      base::PlatformThread::Sleep(poll_interval);
    }
  }
}

// Migrates an existing legacy WiX MSI installation, if any: copies the host's
// 32-bit registry values to the native view and then silently uninstalls the
// MSI (which stops and deletes the `chromoting` service and removes its files
// and MSI-authored 32-bit registry keys, including the Omaha `Clients` key).
// This runs before the install pipeline so that `HostRegistryWorkItem`
// re-registers the host (including with Omaha in both registry views) after
// the MSI is gone.
LegacyMigrationResult MigrateFromLegacyMsi(LegacyMsiDelegate& delegate,
                                           const SetupConfig& config) {
  std::optional<std::vector<std::wstring>> products =
      FindLegacyMsiProducts(delegate);
  if (!products.has_value()) {
    LOG(ERROR) << "Failed to check for a legacy MSI installation.";
    return LegacyMigrationResult::kFailed;
  }
  if (products->empty()) {
    return LegacyMigrationResult::kNotNeeded;
  }

  // The 64-bit host reads the native view and MSI uninstall may remove
  // MSI-authored 32-bit keys, so migrate them before uninstalling.
  std::unique_ptr<WorkItem> registry_migration =
      config.create_legacy_registry_migration_work_item
          ? config.create_legacy_registry_migration_work_item.Run()
          : std::make_unique<LegacyRegistryMigrationWorkItem>();
  if (!registry_migration->Do()) {
    LOG(ERROR) << "Failed to migrate legacy host registry values.";
    registry_migration->Rollback();
    return LegacyMigrationResult::kFailed;
  }

  // TODO(crbug.com/551615326): Uninstalling the legacy MSI cannot be rolled
  // back. If the install pipeline fails afterwards, the machine is left
  // without a host until setup is rerun. Consider how to make the migration
  // recoverable (e.g. deferring MSI removal until the new installation
  // succeeds, despite both installers owning the `chromoting` service).
  if (!UninstallLegacyMsiProducts(delegate, *products)) {
    LOG(ERROR) << "Failed to uninstall the legacy MSI.";
    HandleLegacyMsiUninstallFailure(delegate, products->size(),
                                    *registry_migration);
    return LegacyMigrationResult::kFailed;
  }

  if (!WaitForLegacyServiceDeletion(
          config.legacy_service_deletion_timeout,
          config.legacy_service_deletion_poll_interval)) {
    return LegacyMigrationResult::kFailed;
  }
  return LegacyMigrationResult::kMigrated;
}

}  // namespace

SetupConfig::SetupConfig() = default;
SetupConfig::SetupConfig(const SetupConfig&) = default;
SetupConfig& SetupConfig::operator=(const SetupConfig&) = default;
SetupConfig::~SetupConfig() = default;

SetupExitCode RunSetup(const base::CommandLine& command_line) {
  std::unique_ptr<LegacyMsiDelegate> legacy_msi_delegate =
      CreateLegacyMsiDelegate();
  SetupConfig config;
  config.legacy_msi_delegate = legacy_msi_delegate.get();
  return RunSetupWithConfig(command_line, config);
}

SetupExitCode RunSetupWithConfig(const base::CommandLine& command_line,
                                 const SetupConfig& config) {
  bool has_install = command_line.HasSwitch(kInstallSwitch);
  bool has_uninstall = command_line.HasSwitch(kUninstallSwitch);

  if (has_install && has_uninstall) {
    LOG(ERROR) << "Cannot combine --install with --uninstall.";
    return SetupExitCode::kInvalidArguments;
  }

  base::FilePath install_dir =
      config.install_dir.empty() ? GetDefaultInstallDir() : config.install_dir;
  if (install_dir.empty()) {
    LOG(ERROR) << "Failed to resolve installation directory.";
    return SetupExitCode::kPathResolutionFailed;
  }

  if (has_uninstall) {
    std::unique_ptr<WorkItemList> list =
        CreateUninstallWorkItemList(install_dir);
    if (!list->Do()) {
      LOG(ERROR) << "Uninstallation pipeline failed.";
      return SetupExitCode::kUninstallFailed;
    }
    return SetupExitCode::kSuccess;
  }

  base::FilePath source_dir = config.source_dir;
  if (source_dir.empty() &&
      !base::PathService::Get(base::DIR_EXE, &source_dir)) {
    LOG(ERROR) << "Failed to resolve source payload directory.";
    return SetupExitCode::kPathResolutionFailed;
  }

  base::FilePath host_config_path = config.host_config_path.empty()
                                        ? GetDefaultHostConfigPath()
                                        : config.host_config_path;
  if (host_config_path.empty()) {
    LOG(ERROR) << "Failed to resolve host configuration file path.";
    return SetupExitCode::kPathResolutionFailed;
  }

  // Run legacy MSI migration before checking `IsHostSessionActive()`. The
  // deferred `UpdatePending` path cannot stage across the 32-bit MSI to 64-bit
  // setup transition (the MSI uninstall owns the `chromoting` service and must
  // remove it before the new host is installed), so an in-progress legacy host
  // session is intentionally stopped to complete the one-time migration.
  CHECK(config.legacy_msi_delegate);
  LegacyMigrationResult migration =
      MigrateFromLegacyMsi(*config.legacy_msi_delegate, config);
  switch (migration) {
    case LegacyMigrationResult::kNotNeeded:
    case LegacyMigrationResult::kMigrated:
      break;
    case LegacyMigrationResult::kFailed:
      return SetupExitCode::kLegacyMigrationFailed;
  }
  const bool migrated_from_legacy_msi =
      migration == LegacyMigrationResult::kMigrated;

  // After a legacy MSI migration the old service is gone, so always run the
  // full install pipeline to install and start the new service.
  std::unique_ptr<WorkItemList> list;
  if (!migrated_from_legacy_msi &&
      IsHostSessionActive(config.session_active_event_name.c_str())) {
    list = CreateUpdatePendingWorkItemList(source_dir, install_dir,
                                           host_config_path,
                                           config.update_pending_event_name);
  } else {
    list = CreateInstallWorkItemList(source_dir, install_dir, host_config_path);
  }

  if (!list->Do()) {
    LOG(ERROR) << "Installation pipeline failed; rolling back changes.";
    list->Rollback();
    return SetupExitCode::kInstallFailed;
  }

  return SetupExitCode::kSuccess;
}

}  // namespace remoting::installer
