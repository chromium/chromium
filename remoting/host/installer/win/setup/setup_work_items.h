// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_HOST_INSTALLER_WIN_SETUP_SETUP_WORK_ITEMS_H_
#define REMOTING_HOST_INSTALLER_WIN_SETUP_SETUP_WORK_ITEMS_H_

#include <memory>
#include <string>

#include "base/files/file_path.h"
#include "chrome/installer/util/work_item_list.h"

namespace remoting::installer {

// Builds the complete WorkItemList for installing or updating Chrome Remote
// Desktop on a machine where the host is idle or not yet installed, or when an
// update modifies the Windows service configuration.
// When `work_item_list->Do()` executes:
// - Creates `install_dir`.
// - Grants `ALL APPLICATION PACKAGES` inheritable Read & Execute access on
//   `install_dir`.
// - Creates and hardens the parent directory of `host_config_path`.
// - Stops host service if running.
// - Deploys payload files with staged rename.
// - Registers COM & Native Messaging registry entries.
// - Adds Windows Firewall allow rules for network and peer connection binaries.
// - Configures host Windows service.
// - Starts host Windows service if `host_config_path` exists as a regular file
//   and the service was running before setup, is configured for automatic
//   start, or `restore_auto_start` is true (legacy MSI migration).
// On failure, `work_item_list->Rollback()` rolls back all completed actions
// in reverse order.
std::unique_ptr<WorkItemList> CreateInstallWorkItemList(
    const base::FilePath& source_dir,
    const base::FilePath& install_dir,
    const base::FilePath& host_config_path,
    bool restore_auto_start = false);

// Builds the WorkItemList for staging an update when a host desktop session is
// currently active.
// When `work_item_list->Do()` executes:
// - Creates `install_dir`.
// - Grants `ALL APPLICATION PACKAGES` inheritable Read & Execute access on
//   `install_dir`.
// - Creates and hardens the parent directory of `host_config_path`.
// - Deploys payload files with staged rename (moving locked files to .old).
// - Registers COM & Native Messaging registry entries.
// - Adds Windows Firewall allow rules for network and peer connection binaries.
// - Updates the host Windows service configuration (applied on next service
//   start).
// - Signals the global CrdHostUpdatePending event if it exists, or starts the
//   host service (when `host_config_path` exists and the service is configured
//   for automatic start) if the daemon exited during the update.
// The host service is NOT stopped, allowing the active session to continue.
std::unique_ptr<WorkItemList> CreateUpdatePendingWorkItemList(
    const base::FilePath& source_dir,
    const base::FilePath& install_dir,
    const base::FilePath& host_config_path,
    std::wstring event_name_for_testing = std::wstring());

// Builds the complete WorkItemList for uninstalling Chrome Remote Desktop.
// When `work_item_list->Do()` executes:
// - Stops host service.
// - Uninstalls host service.
// - Removes Windows Firewall allow rules for network and peer connection
//   binaries.
// - Unregisters registry entries.
// - Deletes installed payload files and install dir.
std::unique_ptr<WorkItemList> CreateUninstallWorkItemList(
    const base::FilePath& install_dir);

}  // namespace remoting::installer

#endif  // REMOTING_HOST_INSTALLER_WIN_SETUP_SETUP_WORK_ITEMS_H_
