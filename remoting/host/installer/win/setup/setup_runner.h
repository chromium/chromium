// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_HOST_INSTALLER_WIN_SETUP_SETUP_RUNNER_H_
#define REMOTING_HOST_INSTALLER_WIN_SETUP_SETUP_RUNNER_H_

#include <memory>
#include <string>

#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "remoting/base/branding.h"
#include "remoting/host/installer/win/setup/installer_constants.h"

class WorkItem;

namespace base {
class CommandLine;
}  // namespace base

namespace remoting::installer {

class LegacyMsiDelegate;

// Process exit codes returned by `remoting_setup.exe`.
enum class SetupExitCode : int {
  kSuccess = 0,
  kInvalidArguments = 1,
  kPathResolutionFailed = 2,
  kInstallFailed = 3,
  kUninstallFailed = 4,
  kLegacyMigrationFailed = 5,
  kAlreadyRunning = 6,
  kMutexAcquisitionFailed = 7,
};

// Optional path and event overrides for executing setup pipelines in tests.
// Empty `source_dir`, `install_dir`, and `host_config_path` fall back to their
// production defaults; an empty `legacy_install_dir` skips legacy directory
// cleanup.
struct SetupConfig {
  SetupConfig();
  SetupConfig(const SetupConfig&);
  SetupConfig& operator=(const SetupConfig&);
  ~SetupConfig();

  base::FilePath source_dir;
  base::FilePath install_dir;
  base::FilePath host_config_path;
  // Directory the legacy WiX MSI installed into; cleaned up after the MSI is
  // removed. If empty, legacy directory cleanup is skipped (so tests never
  // touch real `Program Files (x86)`). `RunSetup()` sets this to
  // `GetLegacyMsiInstallDir()`.
  base::FilePath legacy_install_dir;
  std::wstring session_active_event_name = kHostSessionActiveEventName;
  std::wstring update_pending_event_name = kHostUpdatePendingEventName;
  // Admin-only private-namespace boundary name protecting the single-instance
  // setup mutex acquired for the duration of install/uninstall. Must be
  // non-empty.
  std::wstring setup_mutex_name = kSetupMutexName;

  // Delegate used to detect and remove the legacy WiX MSI before installing.
  // Must be non-null for `--install`; `RunSetup()` provides the production
  // delegate.
  raw_ptr<LegacyMsiDelegate> legacy_msi_delegate = nullptr;

  // Factory for the registry migration `WorkItem` run during legacy MSI
  // migration. If null, defaults to `LegacyRegistryMigrationWorkItem`.
  base::RepeatingCallback<std::unique_ptr<WorkItem>()>
      create_legacy_registry_migration_work_item;

  // Timeout and poll interval for waiting until SCM finishes deleting the
  // legacy `chromoting` service after MSI uninstall.
  base::TimeDelta legacy_service_deletion_timeout = base::Seconds(30);
  base::TimeDelta legacy_service_deletion_poll_interval =
      base::Milliseconds(250);
};

// Executes the setup action specified on `command_line` (`--install` or
// `--uninstall`; defaults to `--install` when no action switch is provided)
// using production paths and kernel event names.
SetupExitCode RunSetup(const base::CommandLine& command_line);

// Executes the setup action specified on `command_line` using the overrides in
// `config`.
SetupExitCode RunSetupWithConfig(const base::CommandLine& command_line,
                                 const SetupConfig& config);

}  // namespace remoting::installer

#endif  // REMOTING_HOST_INSTALLER_WIN_SETUP_SETUP_RUNNER_H_
