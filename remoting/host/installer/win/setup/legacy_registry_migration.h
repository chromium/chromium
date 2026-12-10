// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_HOST_INSTALLER_WIN_SETUP_LEGACY_REGISTRY_MIGRATION_H_
#define REMOTING_HOST_INSTALLER_WIN_SETUP_LEGACY_REGISTRY_MIGRATION_H_

#include <memory>
#include <string>
#include <vector>

#include "base/win/windows_types.h"
#include "chrome/installer/util/work_item.h"

namespace remoting::installer {

// Copies known legacy host settings and paired-client data from the 32-bit
// WOW64 registry view (`HKLM\SOFTWARE\WOW6432Node\<kChromotingKeyPath>`) to
// the native view (`HKLM\SOFTWARE\<kChromotingKeyPath>`). The legacy 32-bit
// WiX MSI host stored these values in the 32-bit view (and MSI uninstall may
// remove MSI-authored keys), whereas the 64-bit host installed by
// `remoting_setup.exe` reads the native view.
//
// Values that already exist in the native view are never overwritten, and
// missing source keys or values are skipped. `Do()` returns false if any entry
// or value fails to migrate. `Rollback()` deletes only values newly written by
// `Do()` and empty keys newly created by `Do()`, leaving pre-existing native
// keys and values untouched.
class LegacyRegistryMigrationWorkItem : public WorkItem {
 public:
  LegacyRegistryMigrationWorkItem();
  LegacyRegistryMigrationWorkItem(const LegacyRegistryMigrationWorkItem&) =
      delete;
  LegacyRegistryMigrationWorkItem& operator=(
      const LegacyRegistryMigrationWorkItem&) = delete;
  ~LegacyRegistryMigrationWorkItem() override;

  // Creates a work item that copies from `source_base_path` in `source_view`
  // to `dest_base_path` in `dest_view` (both under `HKEY_LOCAL_MACHINE`).
  // Exposed for tests, which cannot redirect the two registry views separately.
  static std::unique_ptr<LegacyRegistryMigrationWorkItem> CreateForTesting(
      std::wstring source_base_path,
      REGSAM source_view,
      std::wstring dest_base_path,
      REGSAM dest_view);

 private:
  struct WrittenValue;

  LegacyRegistryMigrationWorkItem(std::wstring source_base_path,
                                  REGSAM source_view,
                                  std::wstring dest_base_path,
                                  REGSAM dest_view);

  // WorkItem:
  bool DoImpl() override;
  void RollbackImpl() override;

  std::wstring source_base_path_;
  REGSAM source_view_;
  std::wstring dest_base_path_;
  REGSAM dest_view_;
  std::vector<std::unique_ptr<WorkItem>> key_work_items_;
  std::vector<WrittenValue> written_values_;
};

}  // namespace remoting::installer

#endif  // REMOTING_HOST_INSTALLER_WIN_SETUP_LEGACY_REGISTRY_MIGRATION_H_
