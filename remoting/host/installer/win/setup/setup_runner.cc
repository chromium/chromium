// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/installer/win/setup/setup_runner.h"

#include <windows.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/base_paths.h"
#include "base/check.h"
#include "base/command_line.h"
#include "base/files/file_util.h"
#include "base/logging.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "base/threading/platform_thread.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/win/registry.h"
#include "base/win/scoped_handle.h"
#include "base/win/security_descriptor.h"
#include "base/win/sid.h"
#include "chrome/installer/util/work_item.h"
#include "chrome/installer/util/work_item_list.h"
#include "remoting/base/registry_util_win.h"
#include "remoting/host/installer/win/setup/file_util.h"
#include "remoting/host/installer/win/setup/installer_constants.h"
#include "remoting/host/installer/win/setup/legacy_msi_cleanup.h"
#include "remoting/host/installer/win/setup/legacy_msi_util.h"
#include "remoting/host/installer/win/setup/legacy_registry_migration.h"
#include "remoting/host/installer/win/setup/service_util.h"
#include "remoting/host/installer/win/setup/service_work_items.h"
#include "remoting/host/installer/win/setup/setup_work_items.h"
#include "remoting/host/win/security_descriptor.h"

namespace remoting::installer {

namespace {

constexpr wchar_t kPendingAutoStartRestoreValueName[] =
    L"PendingAutoStartRestore";
constexpr wchar_t kSetupMutexNamespaceAlias[] = L"CrdSetupNs";

struct ScopedBoundaryDescriptor {
  explicit ScopedBoundaryDescriptor(HANDLE handle) : handle(handle) {}
  ScopedBoundaryDescriptor(const ScopedBoundaryDescriptor&) = delete;
  ScopedBoundaryDescriptor& operator=(const ScopedBoundaryDescriptor&) = delete;
  ~ScopedBoundaryDescriptor() {
    if (handle) {
      ::DeleteBoundaryDescriptor(handle);
    }
  }

  HANDLE handle = nullptr;
};

struct ScopedPrivateNamespace {
  ScopedPrivateNamespace() = default;
  explicit ScopedPrivateNamespace(HANDLE handle) : handle(handle) {}
  ScopedPrivateNamespace(const ScopedPrivateNamespace&) = delete;
  ScopedPrivateNamespace& operator=(const ScopedPrivateNamespace&) = delete;
  ScopedPrivateNamespace(ScopedPrivateNamespace&& other) noexcept
      : handle(std::exchange(other.handle, nullptr)) {}
  ScopedPrivateNamespace& operator=(ScopedPrivateNamespace&& other) noexcept {
    if (this != &other) {
      Reset();
      handle = std::exchange(other.handle, nullptr);
    }
    return *this;
  }
  ~ScopedPrivateNamespace() { Reset(); }

  void Reset() {
    if (handle) {
      ::ClosePrivateNamespace(handle, /*Flags=*/0);
      handle = nullptr;
    }
  }

  explicit operator bool() const { return handle != nullptr; }

  HANDLE handle = nullptr;
};

// RAII guard for a single-instance Windows mutex hosted inside an admin-only
// private namespace (`CreatePrivateNamespaceW` with a `BUILTIN\Administrators`
// boundary SID) so non-admin local users cannot squat the mutex name to block
// installs, updates, or uninstalls.
class ScopedSetupMutex {
 public:
  ScopedSetupMutex(const ScopedSetupMutex&) = delete;
  ScopedSetupMutex& operator=(const ScopedSetupMutex&) = delete;
  ScopedSetupMutex(ScopedSetupMutex&& other) noexcept
      : private_namespace_(std::move(other.private_namespace_)),
        handle_(std::move(other.handle_)) {}
  ScopedSetupMutex& operator=(ScopedSetupMutex&&) = delete;
  ~ScopedSetupMutex() { Release(); }

  static base::expected<ScopedSetupMutex, SetupExitCode> Acquire(
      const std::wstring& boundary_name) {
    if (boundary_name.empty()) {
      LOG(ERROR) << "Setup mutex boundary name must not be empty.";
      return base::unexpected(SetupExitCode::kMutexAcquisitionFailed);
    }

    std::optional<base::win::SecurityDescriptor> sd =
        base::win::SecurityDescriptor::FromSddl(kAdminOnlyProtectedSddl);
    if (!sd.has_value()) {
      LOG(ERROR) << "Failed to parse setup mutex security descriptor.";
      return base::unexpected(SetupExitCode::kMutexAcquisitionFailed);
    }
    std::optional<base::win::SecurityDescriptor::SelfRelative> relative_sd =
        sd->ToSelfRelative();
    if (!relative_sd.has_value()) {
      LOG(ERROR) << "Failed to serialize setup mutex security descriptor.";
      return base::unexpected(SetupExitCode::kMutexAcquisitionFailed);
    }

    SECURITY_ATTRIBUTES sa = {};
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = relative_sd->get();
    sa.bInheritHandle = FALSE;

    ScopedBoundaryDescriptor boundary(
        ::CreateBoundaryDescriptorW(boundary_name.c_str(), /*Flags=*/0));
    if (!boundary.handle) {
      PLOG(ERROR) << "Failed to create boundary descriptor " << boundary_name;
      return base::unexpected(SetupExitCode::kMutexAcquisitionFailed);
    }

    const base::win::Sid admin_sid(
        base::win::WellKnownSid::kBuiltinAdministrators);
    if (!::AddSIDToBoundaryDescriptor(&boundary.handle, admin_sid.GetPSID())) {
      PLOG(ERROR) << "Failed to add Administrators SID to boundary descriptor "
                  << boundary_name;
      return base::unexpected(SetupExitCode::kMutexAcquisitionFailed);
    }

    ScopedPrivateNamespace private_namespace;
    for (int attempt = 0; attempt < 2; ++attempt) {
      private_namespace = ScopedPrivateNamespace(::CreatePrivateNamespaceW(
          &sa, boundary.handle, kSetupMutexNamespaceAlias));
      if (private_namespace) {
        break;
      }
      if (::GetLastError() == ERROR_ALREADY_EXISTS) {
        private_namespace = ScopedPrivateNamespace(::OpenPrivateNamespaceW(
            boundary.handle, kSetupMutexNamespaceAlias));
        if (private_namespace) {
          break;
        }
        if (::GetLastError() == ERROR_FILE_NOT_FOUND) {
          // The prior owner closed the namespace between Create and Open;
          // retry once.
          continue;
        }
      }
      break;
    }
    if (!private_namespace) {
      PLOG(ERROR) << "Failed to create or open private setup namespace "
                  << boundary_name;
      return base::unexpected(SetupExitCode::kMutexAcquisitionFailed);
    }

    const std::wstring mutex_path =
        base::StrCat({kSetupMutexNamespaceAlias, L"\\", kSetupMutexObjectName});
    base::win::ScopedHandle handle(
        ::CreateMutexW(&sa, /*bInitialOwner=*/FALSE, mutex_path.c_str()));
    if (!handle.is_valid()) {
      PLOG(ERROR) << "Failed to create or open setup mutex in namespace "
                  << boundary_name;
      return base::unexpected(SetupExitCode::kMutexAcquisitionFailed);
    }

    const DWORD wait_result =
        ::WaitForSingleObject(handle.get(), /*dwMilliseconds=*/0);
    if (wait_result == WAIT_ABANDONED) {
      LOG(WARNING) << "Acquired abandoned setup mutex in namespace "
                   << boundary_name
                   << "; a previous setup process may have exited abruptly.";
    } else if (wait_result != WAIT_OBJECT_0) {
      const SetupExitCode exit_code =
          wait_result == WAIT_TIMEOUT ? SetupExitCode::kAlreadyRunning
                                      : SetupExitCode::kMutexAcquisitionFailed;
      if (wait_result == WAIT_TIMEOUT) {
        LOG(WARNING) << "Another setup instance already holds mutex in "
                        "namespace "
                     << boundary_name;
      } else {
        PLOG(ERROR) << "WaitForSingleObject failed for setup mutex in "
                       "namespace "
                    << boundary_name;
      }
      handle.Close();
      return base::unexpected(exit_code);
    }

    return ScopedSetupMutex(std::move(private_namespace), std::move(handle));
  }

 private:
  ScopedSetupMutex(ScopedPrivateNamespace private_namespace,
                   base::win::ScopedHandle handle)
      : private_namespace_(std::move(private_namespace)),
        handle_(std::move(handle)) {}

  void Release() {
    if (handle_.is_valid()) {
      ::ReleaseMutex(handle_.get());
      handle_.Close();
    }
    private_namespace_.Reset();
  }

  ScopedPrivateNamespace private_namespace_;
  base::win::ScopedHandle handle_;
};

enum class LegacyMigrationResult {
  kNotNeeded,
  kMigrated,
  kFailed,
};

struct LegacyMigrationOutcome {
  LegacyMigrationResult result = LegacyMigrationResult::kNotNeeded;
  bool service_auto_start = false;
};

std::wstring GetChromotingRegistryKeyPath() {
  return base::StrCat({L"SOFTWARE\\", kChromotingKeyPath});
}

bool HasPendingAutoStartRestore() {
  base::win::RegKey key;
  if (key.Open(HKEY_LOCAL_MACHINE, GetChromotingRegistryKeyPath().c_str(),
               KEY_QUERY_VALUE | KEY_WOW64_64KEY) != ERROR_SUCCESS) {
    return false;
  }
  DWORD value = 0;
  return key.ReadValueDW(kPendingAutoStartRestoreValueName, &value) ==
             ERROR_SUCCESS &&
         value != 0;
}

void SetPendingAutoStartRestore() {
  const std::wstring key_path = GetChromotingRegistryKeyPath();
  base::win::RegKey key;
  LONG result = key.Create(HKEY_LOCAL_MACHINE, key_path.c_str(),
                           KEY_SET_VALUE | KEY_WOW64_64KEY);
  if (result != ERROR_SUCCESS) {
    LOG(WARNING) << "Failed to open/create " << key_path
                 << " to persist pending auto-start restore: " << result;
    return;
  }
  result = key.WriteValue(kPendingAutoStartRestoreValueName, DWORD{1});
  if (result != ERROR_SUCCESS) {
    LOG(WARNING) << "Failed to persist " << kPendingAutoStartRestoreValueName
                 << ": " << result;
  }
}

void ClearPendingAutoStartRestore() {
  const std::wstring key_path = GetChromotingRegistryKeyPath();
  base::win::RegKey key;
  LONG result = key.Open(HKEY_LOCAL_MACHINE, key_path.c_str(),
                         KEY_SET_VALUE | KEY_WOW64_64KEY);
  if (result != ERROR_SUCCESS) {
    if (result != ERROR_FILE_NOT_FOUND) {
      LOG(WARNING) << "Failed to open " << key_path
                   << " to clear pending auto-start restore: " << result;
    }
    return;
  }
  result = key.DeleteValue(kPendingAutoStartRestoreValueName);
  if (result != ERROR_SUCCESS && result != ERROR_FILE_NOT_FOUND) {
    LOG(WARNING) << "Failed to clear " << kPendingAutoStartRestoreValueName
                 << ": " << result;
  }
  key.Close();
  DeleteKeyIfEmpty(HKEY_LOCAL_MACHINE, key_path, KEY_WOW64_64KEY);
}

void HandleLegacyMsiUninstallFailure(LegacyMsiDelegate& delegate,
                                     size_t expected_product_count,
                                     bool service_auto_start,
                                     WorkItem& registry_migration) {
  // Only roll back migrated registry values and clear the pending auto-start
  // marker when both the legacy service and all legacy MSI products are
  // confirmed intact. Otherwise the uninstall may have already unregistered the
  // MSI product (for example, returning ERROR_SUCCESS_REBOOT_INITIATED or
  // failing late while a handle keeps the service in kStopPending) or removed
  // the 32-bit originals, and discarding the migrated state would permanently
  // lose host settings or SERVICE_AUTO_START on retry.
  const ServiceStateQueryResult state = GetServiceManager().GetServiceState();
  const bool service_still_installed =
      state != ServiceStateQueryResult::kNotInstalled &&
      state != ServiceStateQueryResult::kError;
  std::optional<std::vector<std::wstring>> remaining_products =
      FindLegacyMsiProducts(delegate);
  const bool legacy_install_intact =
      service_still_installed && remaining_products.has_value() &&
      remaining_products->size() == expected_product_count;
  if (!legacy_install_intact) {
    return;
  }

  if (service_auto_start) {
    // Clear the marker before rolling back registry migration so
    // `CreateRegKeyWorkItem::RollbackImpl()` sees an empty host key if it
    // created it.
    ClearPendingAutoStartRestore();
  }
  registry_migration.Rollback();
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
// 32-bit registry values to the native view, silently uninstalls the MSI
// (which stops and deletes the `chromoting` service and should remove its
// files and MSI-authored 32-bit registry keys, including the Omaha `Clients`
// key), and then removes any MSI artifacts the uninstall left behind. This
// runs before the install pipeline so that `HostRegistryWorkItem` re-registers
// the host (including with Omaha in both registry views) after the MSI is gone.
//
// When migrated, `service_auto_start` records whether the legacy service was
// configured to start automatically (`SERVICE_AUTO_START`), since the install
// pipeline recreates the service as demand-start. Preserving `SERVICE_DISABLED`
// is out of scope.
LegacyMigrationOutcome MigrateFromLegacyMsi(
    LegacyMsiDelegate& delegate,
    const SetupConfig& config,
    const base::FilePath& new_install_dir) {
  std::optional<std::vector<std::wstring>> products =
      FindLegacyMsiProducts(delegate);
  if (!products.has_value()) {
    LOG(ERROR) << "Failed to check for a legacy MSI installation.";
    return {.result = LegacyMigrationResult::kFailed};
  }
  if (products->empty()) {
    return {.result = LegacyMigrationResult::kNotNeeded};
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
    return {.result = LegacyMigrationResult::kFailed};
  }

  // The MSI uninstall deletes the service, so record its start type first.
  const ServiceAutoStartQueryResult auto_start_result =
      GetServiceManager().IsServiceAutoStart();
  if (auto_start_result == ServiceAutoStartQueryResult::kError) {
    LOG(ERROR) << "Failed to query legacy host service start type.";
    registry_migration->Rollback();
    return {.result = LegacyMigrationResult::kFailed};
  }
  const bool service_auto_start =
      auto_start_result == ServiceAutoStartQueryResult::kAutoStart;
  if (service_auto_start) {
    // Persist the auto-start intent before uninstalling the MSI so a retry
    // after a subsequent install failure still restores auto-start even though
    // the legacy MSI and service are already gone.
    SetPendingAutoStartRestore();
  } else if (auto_start_result == ServiceAutoStartQueryResult::kNotAutoStart) {
    // Clear any stale marker left by a prior failed run (e.g. a transient SCM
    // query error during failure handling) so it does not override a live
    // non-auto-start service. Preserve any existing marker on `kNotInstalled`,
    // where the service may already have been deleted by an earlier attempt.
    ClearPendingAutoStartRestore();
  }

  // TODO(crbug.com/551615326): Uninstalling the legacy MSI cannot be rolled
  // back. If the install pipeline fails afterwards, the machine is left
  // without a host until setup is rerun. Consider how to make the migration
  // recoverable (e.g. deferring MSI removal until the new installation
  // succeeds, despite both installers owning the `chromoting` service).
  if (!UninstallLegacyMsiProducts(delegate, *products)) {
    LOG(ERROR) << "Failed to uninstall the legacy MSI.";
    HandleLegacyMsiUninstallFailure(delegate, products->size(),
                                    service_auto_start, *registry_migration);
    return {.result = LegacyMigrationResult::kFailed};
  }

  if (!WaitForLegacyServiceDeletion(
          config.legacy_service_deletion_timeout,
          config.legacy_service_deletion_poll_interval)) {
    return {.result = LegacyMigrationResult::kFailed};
  }

  // Don't rely on the MSI uninstall to have removed everything it installed.
  // Leftovers are not fatal: they no longer affect the new installation.
  if (!CleanUpLegacyMsiArtifacts(config.legacy_install_dir, new_install_dir)) {
    LOG(WARNING) << "Some legacy MSI artifacts could not be removed.";
  }
  return {.result = LegacyMigrationResult::kMigrated,
          .service_auto_start = service_auto_start};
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
  config.legacy_install_dir = GetLegacyMsiInstallDir();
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

  base::expected<ScopedSetupMutex, SetupExitCode> setup_mutex =
      ScopedSetupMutex::Acquire(config.setup_mutex_name);
  if (!setup_mutex.has_value()) {
    return setup_mutex.error();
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

  // Reject self-install (e.g., launching the deployed `remoting_setup.exe`
  // inside `install_dir` without `--uninstall`) before stopping the service or
  // staging payload files.
  if (IsSameDirectoryPath(source_dir, install_dir)) {
    LOG(ERROR) << "Refusing to install from the installation directory itself: "
               << install_dir.value();
    return SetupExitCode::kInvalidArguments;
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
  LegacyMigrationOutcome migration =
      MigrateFromLegacyMsi(*config.legacy_msi_delegate, config, install_dir);
  switch (migration.result) {
    case LegacyMigrationResult::kNotNeeded:
    case LegacyMigrationResult::kMigrated:
      break;
    case LegacyMigrationResult::kFailed:
      return SetupExitCode::kLegacyMigrationFailed;
  }
  const bool migrated_from_legacy_msi =
      migration.result == LegacyMigrationResult::kMigrated;
  const bool restore_auto_start =
      (migrated_from_legacy_msi && migration.service_auto_start) ||
      HasPendingAutoStartRestore();

  // After a legacy MSI migration the old service is gone, so always run the
  // full install pipeline (which starts the new service only when `host.json`
  // exists and the legacy service was `SERVICE_AUTO_START`, matching legacy
  // MSI upgrade behavior).
  std::unique_ptr<WorkItemList> list;
  if (!migrated_from_legacy_msi &&
      IsHostSessionActive(config.session_active_event_name.c_str())) {
    list = CreateUpdatePendingWorkItemList(source_dir, install_dir,
                                           host_config_path,
                                           config.update_pending_event_name);
  } else {
    list = CreateInstallWorkItemList(source_dir, install_dir, host_config_path,
                                     restore_auto_start);
  }

  if (!list->Do()) {
    LOG(ERROR) << "Installation pipeline failed; rolling back changes.";
    list->Rollback();
    return SetupExitCode::kInstallFailed;
  }

  // The new service is created as demand-start; restore the legacy service's
  // automatic start when `host.json` exists as a regular file so an enabled
  // host keeps starting at boot without triggering boot-time startup failures
  // on an unconfigured host. Always clear the marker once the installation
  // succeeds so a later background update cannot override a user who disables
  // the host.
  if (restore_auto_start) {
    if (base::PathExists(host_config_path) &&
        !base::DirectoryExists(host_config_path)) {
      if (!GetServiceManager().SetServiceAutoStart()) {
        LOG(ERROR) << "Failed to restore automatic start of the host service.";
      }
    } else {
      LOG(WARNING) << "Skipping automatic start restore because configuration "
                      "file is missing or not a regular file: "
                   << host_config_path.value();
    }
    ClearPendingAutoStartRestore();
  }

  return SetupExitCode::kSuccess;
}

}  // namespace remoting::installer
