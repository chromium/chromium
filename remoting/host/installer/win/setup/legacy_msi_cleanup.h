// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_HOST_INSTALLER_WIN_SETUP_LEGACY_MSI_CLEANUP_H_
#define REMOTING_HOST_INSTALLER_WIN_SETUP_LEGACY_MSI_CLEANUP_H_

namespace base {
class FilePath;
}  // namespace base

namespace remoting::installer {

// Returns the directory the legacy 32-bit WiX MSI installed the host into
// (e.g. `C:\Program Files (x86)\Google\Chrome Remote Desktop`), or an empty
// path if it cannot be resolved. Only x86 builds of the MSI were shipped.
base::FilePath GetLegacyMsiInstallDir();

// Removes artifacts installed by the legacy WiX MSI without relying on the MSI
// uninstall to have removed them, since it may have bugs or fail partway:
// - The legacy install directory (`legacy_install_dir`), including versioned
//   binary directories, the `CurrentVersion` symlink, logs, and minidumps.
//   Files that cannot be deleted are scheduled for deletion on reboot.
// - Registry entries written by the 32-bit MSI in the 32-bit WOW64 registry
//   view: the MSI-owned and migrated subkeys of `SOFTWARE\<kChromotingKeyPath>`
//   (the key itself only if it is then empty), the URL forwarder ProgID and
//   `RegisteredApplications` value, the remote security key path, the
//   RdpDesktopSession COM registration (AppID, CLSIDs, interfaces, and type
//   library), and the Sawbuck trace provider.
//
// Entries that the install pipeline rewrites with new values (native
// messaging hosts, Omaha `Clients`, and the event log source) are left alone.
// This must run after `LegacyRegistryMigrationWorkItem` and after the MSI is
// uninstalled, and before the install pipeline re-registers the host: the
// ProgID, AppID, TypeLib, and `RegisteredApplications` keys are shared between
// registry views, so deleting them via the 32-bit view also deletes any 64-bit
// registration. `legacy_install_dir` is never removed if it overlaps
// `new_install_dir`. It is best-effort: returns false if anything could not be
// removed, after attempting everything.
bool CleanUpLegacyMsiArtifacts(const base::FilePath& legacy_install_dir,
                               const base::FilePath& new_install_dir);

}  // namespace remoting::installer

#endif  // REMOTING_HOST_INSTALLER_WIN_SETUP_LEGACY_MSI_CLEANUP_H_
