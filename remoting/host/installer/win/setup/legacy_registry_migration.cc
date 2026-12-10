// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/installer/win/setup/legacy_registry_migration.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "base/check_is_test.h"
#include "base/containers/span.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr_exclusion.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/threading/scoped_blocking_call.h"
#include "base/win/registry.h"
#include "chrome/installer/util/create_reg_key_work_item.h"
#include "chrome/installer/util/work_item.h"
#include "remoting/host/installer/win/setup/installer_constants.h"
#include "remoting/host/installer/win/setup/registry_util.h"
#include "remoting/host/win/security_descriptor.h"

namespace remoting::installer {

struct LegacyRegistryMigrationWorkItem::WrittenValue {
  std::wstring key_path;
  std::wstring value_name;
};

namespace {

constexpr auto kLoggingValues =
    std::to_array<std::wstring_view>({L"LogToFile", L"LogToEventLog"});
constexpr auto kPeerConnectionValues =
    std::to_array<std::wstring_view>({L"UsePeerConnectionProcess"});
// Kept inline to avoid pulling //remoting/base/crash:crashpad into setup_lib.
constexpr auto kCrashpadValues =
    std::to_array<std::wstring_view>({L"UploadUrl", L"DisableRateLimit"});

// A subkey of `HKLM\SOFTWARE\<kChromotingKeyPath>` and the values to migrate
// from it. An empty `value_names` span migrates every value in the subkey.
struct LegacyRegistryEntry {
  std::wstring_view subkey;
  // RAW_PTR_EXCLUSION: Points only to constexpr static-storage arrays above,
  // avoiding non-trivial exit-time destructors.
  RAW_PTR_EXCLUSION base::span<const std::wstring_view> value_names;
  bool protected_key = false;
};

static_assert(std::is_trivially_destructible_v<LegacyRegistryEntry>);

// Keep in sync with the keys read by `DaemonProcessWin`,
// `PairingRegistryDelegateWin`, `CrashpadWin`, and `HostSettingsWin`.
constexpr auto kLegacyRegistryEntries = std::to_array<LegacyRegistryEntry>({
    {L"paired-clients\\clients", {}},
    {L"paired-clients\\secrets", {}, /*protected_key=*/true},
    {L"logging", kLoggingValues},
    {L"peer-connection", kPeerConnectionValues},
    {L"crashpad", kCrashpadValues},
    // Admin-provided host settings; the set of names is open-ended.
    {L"HostSettings", {}},
});

// Windows registry value names are at most 16,383 characters plus NUL.
constexpr size_t kMaxRegistryValueNameBufferLength = 16384;

struct EnumValueResult {
  LONG error = ERROR_SUCCESS;
  DWORD name_len = 0;
};

EnumValueResult EnumerateValueName(HKEY handle,
                                   DWORD index,
                                   std::wstring& name_buf) {
  DWORD name_len = base::checked_cast<DWORD>(name_buf.size());
  LONG result = ::RegEnumValueW(handle, index, name_buf.data(), &name_len,
                                /*lpReserved=*/nullptr, /*lpType=*/nullptr,
                                /*lpData=*/nullptr, /*lpcbData=*/nullptr);
  while (result == ERROR_MORE_DATA &&
         name_buf.size() < kMaxRegistryValueNameBufferLength) {
    name_buf.resize(
        std::min(name_buf.size() * 2, kMaxRegistryValueNameBufferLength));
    name_len = base::checked_cast<DWORD>(name_buf.size());
    result = ::RegEnumValueW(handle, index, name_buf.data(), &name_len,
                             /*lpReserved=*/nullptr, /*lpType=*/nullptr,
                             /*lpData=*/nullptr, /*lpcbData=*/nullptr);
  }
  return {result, name_len};
}

std::optional<std::vector<std::wstring>> CollectMatchingValueNames(
    const base::win::RegKey& source,
    const std::wstring& source_path,
    base::span<const std::wstring_view> allowed_names) {
  DWORD value_count = 0;
  DWORD max_name_len = 0;
  LONG result = ::RegQueryInfoKeyW(
      source.Handle(), /*lpClass=*/nullptr, /*lpcchClass=*/nullptr,
      /*lpReserved=*/nullptr, /*lpcSubKeys=*/nullptr,
      /*lpcbMaxSubKeyLen=*/nullptr, /*lpcMaxClassLen=*/nullptr, &value_count,
      &max_name_len, /*lpcbMaxValueLen=*/nullptr,
      /*lpcbSecurityDescriptor=*/nullptr, /*lpftLastWriteTime=*/nullptr);
  if (result != ERROR_SUCCESS) {
    LOG(ERROR) << "Failed to query legacy registry key " << source_path << ": "
               << result;
    return std::nullopt;
  }

  static constexpr size_t kMaxRegistryValueCount = 10000;
  std::wstring name_buf(std::min<size_t>(size_t{max_name_len} + 1,
                                         kMaxRegistryValueNameBufferLength),
                        L'\0');
  std::vector<std::wstring> names;
  names.reserve(std::min<size_t>(value_count, kMaxRegistryValueCount));
  for (DWORD index = 0;; ++index) {
    EnumValueResult enum_result =
        EnumerateValueName(source.Handle(), index, name_buf);
    if (enum_result.error == ERROR_NO_MORE_ITEMS) {
      break;
    }
    if (enum_result.error != ERROR_SUCCESS) {
      LOG(ERROR) << "Failed to enumerate legacy registry key " << source_path
                 << ": " << enum_result.error;
      return std::nullopt;
    }
    std::wstring name = name_buf.substr(0, enum_result.name_len);
    if (allowed_names.empty() ||
        std::ranges::any_of(allowed_names, [&name](std::wstring_view allowed) {
          return base::EqualsCaseInsensitiveASCII(name, allowed);
        })) {
      names.push_back(std::move(name));
    }
  }
  return names;
}

bool RunAndTrackKeyWorkItem(
    std::unique_ptr<WorkItem> item,
    bool rollback_enabled,
    std::vector<std::unique_ptr<WorkItem>>& key_work_items) {
  item->set_rollback_enabled(rollback_enabled);
  const bool succeeded = item->Do();
  if (rollback_enabled) {
    key_work_items.push_back(std::move(item));
  }
  return succeeded;
}

bool EnsureDestinationKey(
    const std::wstring& dest_path,
    REGSAM dest_view,
    bool protected_key,
    bool rollback_enabled,
    std::vector<std::unique_ptr<WorkItem>>& key_work_items) {
  if (!protected_key) {
    std::unique_ptr<WorkItem> create_key(WorkItem::CreateCreateRegKeyWorkItem(
        HKEY_LOCAL_MACHINE, dest_path, dest_view));
    if (!RunAndTrackKeyWorkItem(std::move(create_key), rollback_enabled,
                                key_work_items)) {
      LOG(ERROR) << "Failed to create registry key " << dest_path;
      return false;
    }
    return true;
  }

  // Create the parent key with default inherited permissions first so the
  // protected DACL applies only to the leaf key.
  const size_t last_sep = dest_path.rfind(L'\\');
  if (last_sep != std::wstring::npos && last_sep > 0) {
    std::unique_ptr<WorkItem> create_parent(
        WorkItem::CreateCreateRegKeyWorkItem(
            HKEY_LOCAL_MACHINE, dest_path.substr(0, last_sep), dest_view));
    if (!RunAndTrackKeyWorkItem(std::move(create_parent), rollback_enabled,
                                key_work_items)) {
      LOG(ERROR) << "Failed to create parent registry key for " << dest_path;
      return false;
    }
  }

  auto create_protected = std::make_unique<CreateProtectedRegKeyWorkItem>(
      HKEY_LOCAL_MACHINE, dest_path, dest_view,
      std::string(kPairingRegistrySecretsSddl));
  if (!RunAndTrackKeyWorkItem(std::move(create_protected), rollback_enabled,
                              key_work_items)) {
    LOG(ERROR) << "Failed to create protected registry key " << dest_path;
    return false;
  }
  return true;
}

struct ReadValueResult {
  enum class Status { kRead, kSkipped, kFailed };
  Status status = Status::kFailed;
  DWORD type = REG_NONE;
  std::vector<uint8_t> data;
};

ReadValueResult ReadRegistryValueWithRetry(const base::win::RegKey& source,
                                           const std::wstring& source_path,
                                           const std::wstring& name) {
  // Upper bound on individual migrated registry value payloads (1 MiB).
  static constexpr DWORD kMaxRegistryValueSizeBytes = 1024 * 1024;
  static constexpr int kMaxReadAttempts = 5;

  DWORD size = 0;
  DWORD type = REG_NONE;
  LONG result = source.ReadValue(name.c_str(), nullptr, &size, &type);
  std::vector<uint8_t> data;
  if (result == ERROR_SUCCESS && size > 0) {
    // Retry if the running legacy host grows the value between the size probe
    // and the read.
    for (int attempt = 0; attempt < kMaxReadAttempts; ++attempt) {
      if (size > kMaxRegistryValueSizeBytes) {
        LOG(WARNING) << "Skipping oversized legacy registry value "
                     << source_path << "\\" << name << " (" << size
                     << " bytes)";
        return {.status = ReadValueResult::Status::kSkipped};
      }
      data.resize(size);
      DWORD read_size = size;
      result = source.ReadValue(name.c_str(), data.data(), &read_size, &type);
      size = read_size;
      if (result != ERROR_MORE_DATA) {
        break;
      }
    }
  }
  if (result == ERROR_FILE_NOT_FOUND) {
    return {.status = ReadValueResult::Status::kSkipped};
  }
  if (result != ERROR_SUCCESS) {
    LOG(ERROR) << "Failed to read legacy registry value " << source_path << "\\"
               << name << ": " << result;
    return {.status = ReadValueResult::Status::kFailed};
  }
  data.resize(size);
  return {.status = ReadValueResult::Status::kRead,
          .type = type,
          .data = std::move(data)};
}

enum class CopyValueResult {
  kWritten,
  kSkipped,
  kFailed,
};

CopyValueResult CopyRegistryValue(const base::win::RegKey& source,
                                  const std::wstring& source_path,
                                  base::win::RegKey& dest,
                                  const std::wstring& dest_path,
                                  const std::wstring& name) {
  if (dest.HasValue(name.c_str())) {
    return CopyValueResult::kSkipped;
  }

  ReadValueResult read = ReadRegistryValueWithRetry(source, source_path, name);
  if (read.status == ReadValueResult::Status::kSkipped) {
    return CopyValueResult::kSkipped;
  }
  if (read.status == ReadValueResult::Status::kFailed) {
    return CopyValueResult::kFailed;
  }

  LONG result = dest.WriteValue(
      name.c_str(), read.data.empty() ? nullptr : read.data.data(),
      base::checked_cast<DWORD>(read.data.size()), read.type);
  if (result != ERROR_SUCCESS) {
    LOG(ERROR) << "Failed to migrate registry value " << dest_path << "\\"
               << name << ": " << result;
    return CopyValueResult::kFailed;
  }
  return CopyValueResult::kWritten;
}

template <typename WrittenValue>
bool CopyEntryValues(const base::win::RegKey& source,
                     const std::wstring& source_path,
                     base::win::RegKey& dest,
                     const std::wstring& dest_path,
                     const std::vector<std::wstring>& names,
                     bool rollback_enabled,
                     std::vector<WrittenValue>& written_values) {
  bool success = true;
  for (const std::wstring& name : names) {
    switch (CopyRegistryValue(source, source_path, dest, dest_path, name)) {
      case CopyValueResult::kWritten:
        if (rollback_enabled) {
          written_values.push_back({dest_path, name});
        }
        break;
      case CopyValueResult::kSkipped:
        break;
      case CopyValueResult::kFailed:
        success = false;
        break;
    }
  }
  return success;
}

template <typename WrittenValue>
bool MigrateEntry(const LegacyRegistryEntry& entry,
                  const std::wstring& source_base_path,
                  REGSAM source_view,
                  const std::wstring& dest_base_path,
                  REGSAM dest_view,
                  bool rollback_enabled,
                  std::vector<std::unique_ptr<WorkItem>>& key_work_items,
                  std::vector<WrittenValue>& written_values) {
  const std::wstring source_path =
      base::StrCat({source_base_path, L"\\", entry.subkey});
  const std::wstring dest_path =
      base::StrCat({dest_base_path, L"\\", entry.subkey});

  base::win::RegKey source;
  LONG result = source.Open(HKEY_LOCAL_MACHINE, source_path.c_str(),
                            KEY_QUERY_VALUE | source_view);
  if (result == ERROR_FILE_NOT_FOUND) {
    return true;
  }
  if (result != ERROR_SUCCESS) {
    LOG(ERROR) << "Failed to open legacy registry key " << source_path << ": "
               << result;
    return false;
  }

  // Snapshot matching value names before writing to `dest_path`.
  std::optional<std::vector<std::wstring>> names =
      CollectMatchingValueNames(source, source_path, entry.value_names);
  if (!names.has_value() || names->empty()) {
    return names.has_value();
  }

  if (!EnsureDestinationKey(dest_path, dest_view, entry.protected_key,
                            rollback_enabled, key_work_items)) {
    return false;
  }

  base::win::RegKey dest;
  result = dest.Open(HKEY_LOCAL_MACHINE, dest_path.c_str(),
                     KEY_QUERY_VALUE | KEY_SET_VALUE | dest_view);
  if (result != ERROR_SUCCESS) {
    LOG(ERROR) << "Failed to open registry key " << dest_path << ": " << result;
    return false;
  }

  return CopyEntryValues(source, source_path, dest, dest_path, *names,
                         rollback_enabled, written_values);
}

}  // namespace

LegacyRegistryMigrationWorkItem::LegacyRegistryMigrationWorkItem()
    : LegacyRegistryMigrationWorkItem(
          base::StrCat({L"SOFTWARE\\", kChromotingKeyPath}),
          KEY_WOW64_32KEY,
          base::StrCat({L"SOFTWARE\\", kChromotingKeyPath}),
          KEY_WOW64_64KEY) {}

LegacyRegistryMigrationWorkItem::LegacyRegistryMigrationWorkItem(
    std::wstring source_base_path,
    REGSAM source_view,
    std::wstring dest_base_path,
    REGSAM dest_view)
    : source_base_path_(std::move(source_base_path)),
      source_view_(source_view),
      dest_base_path_(std::move(dest_base_path)),
      dest_view_(dest_view) {}

LegacyRegistryMigrationWorkItem::~LegacyRegistryMigrationWorkItem() = default;

// static
std::unique_ptr<LegacyRegistryMigrationWorkItem>
LegacyRegistryMigrationWorkItem::CreateForTesting(std::wstring source_base_path,
                                                  REGSAM source_view,
                                                  std::wstring dest_base_path,
                                                  REGSAM dest_view) {
  CHECK_IS_TEST();
  return base::WrapUnique(new LegacyRegistryMigrationWorkItem(
      std::move(source_base_path), source_view, std::move(dest_base_path),
      dest_view));
}

bool LegacyRegistryMigrationWorkItem::DoImpl() {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  bool success = true;
  for (const LegacyRegistryEntry& entry : kLegacyRegistryEntries) {
    if (!MigrateEntry(entry, source_base_path_, source_view_, dest_base_path_,
                      dest_view_, rollback_enabled(), key_work_items_,
                      written_values_)) {
      success = false;
    }
  }
  return success;
}

void LegacyRegistryMigrationWorkItem::RollbackImpl() {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  for (const WrittenValue& written : std::views::reverse(written_values_)) {
    base::win::RegKey key;
    if (key.Open(HKEY_LOCAL_MACHINE, written.key_path.c_str(),
                 KEY_SET_VALUE | dest_view_) == ERROR_SUCCESS) {
      key.DeleteValue(written.value_name.c_str());
    }
  }
  written_values_.clear();

  for (const std::unique_ptr<WorkItem>& key_item :
       std::views::reverse(key_work_items_)) {
    key_item->Rollback();
  }
  key_work_items_.clear();
}

}  // namespace remoting::installer
