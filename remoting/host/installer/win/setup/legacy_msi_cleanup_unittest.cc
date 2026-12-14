// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/installer/win/setup/legacy_msi_cleanup.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "base/base_paths_win.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/test/file_path_reparse_point_win.h"
#include "base/test/scoped_path_override.h"
#include "base/test/test_reg_util_win.h"
#include "base/win/registry.h"
#include "base/win/scoped_handle.h"
#include "remoting/base/registry_test_helper_win.h"
#include "remoting/host/installer/win/setup/file_util.h"
#include "remoting/host/installer/win/setup/installer_constants.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace remoting::installer {

namespace {

void CreateKeyWithValue(const std::wstring& key_path,
                        const wchar_t* name,
                        const wchar_t* value) {
  base::win::RegKey key;
  ASSERT_EQ(key.Create(HKEY_LOCAL_MACHINE, key_path.c_str(), KEY_SET_VALUE),
            ERROR_SUCCESS);
  ASSERT_EQ(key.WriteValue(name, value), ERROR_SUCCESS);
}

std::wstring Classes(const wchar_t* subkey) {
  return base::StrCat({L"SOFTWARE\\Classes\\", subkey});
}

struct ScheduledDelete {
  std::wstring path;
  bool new_name_is_null = false;
  DWORD flags = 0;
};

}  // namespace

class LegacyMsiCleanupTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_NO_FATAL_FAILURE(
        registry_override_manager_.OverrideRegistry(HKEY_LOCAL_MACHINE));
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    legacy_dir_ = temp_dir_.GetPath().Append(L"Google").Append(L"Legacy");
    new_dir_ = temp_dir_.GetPath().Append(L"x64").Append(L"New");

    SetMoveFileExCallbackForTesting(base::BindRepeating(
        [](std::vector<ScheduledDelete>* deletes, const wchar_t* existing,
           const wchar_t* new_name, DWORD flags) -> BOOL {
          if (flags & MOVEFILE_DELAY_UNTIL_REBOOT) {
            deletes->push_back(
                {existing ? std::wstring(existing) : std::wstring(),
                 new_name == nullptr, flags});
            return TRUE;
          }
          return ::MoveFileExW(existing, new_name, flags);
        },
        base::Unretained(&scheduled_deletes_)));
  }

  void TearDown() override {
    SetMoveFileExCallbackForTesting(MoveFileExCallback());
  }

  bool CleanUp() { return CleanUpLegacyMsiArtifacts(legacy_dir_, new_dir_); }

  registry_util::RegistryOverrideManager registry_override_manager_;
  base::ScopedTempDir temp_dir_;
  base::FilePath legacy_dir_;
  base::FilePath new_dir_;
  std::vector<ScheduledDelete> scheduled_deletes_;
};

TEST_F(LegacyMsiCleanupTest, NothingToCleanUpSucceeds) {
  EXPECT_TRUE(CleanUp());
}

TEST_F(LegacyMsiCleanupTest, RemovesLegacyRegistryEntries) {
  const std::wstring host_key =
      base::StrCat({L"SOFTWARE\\", kChromotingKeyPath});
  const std::vector<std::wstring> keys_to_delete = {
      host_key + L"\\paired-clients\\clients",
      host_key + L"\\logging",
      host_key + L"\\peer-connection",
      host_key + L"\\crashpad",
      host_key + L"\\HostSettings",
      host_key + L"\\UrlForwarder\\Capabilities",
      Classes(kUrlForwarderProgId),
      base::StrCat({Classes(L"AppId\\"), kRdpAppId}),
      base::StrCat({Classes(L"CLSID\\"), kIRdpDesktopSessionId}),
      base::StrCat({Classes(L"CLSID\\"), kIRdpDesktopSessionEventHandlerId}),
      base::StrCat({Classes(L"Interface\\"), kIDaemonControlId}),
      base::StrCat({Classes(L"Interface\\"), kIDaemonControl2Id}),
      base::StrCat({Classes(L"Interface\\"), kIRdpDesktopSessionId}),
      base::StrCat(
          {Classes(L"Interface\\"), kIRdpDesktopSessionEventHandlerId}),
      base::StrCat({Classes(L"TypeLib\\"), kChromotingTypeLibId}),
      L"SOFTWARE\\Google\\Sawbuck\\Providers\\"
      L"{2db51ca1-4fd8-4b88-b5a2-fb8606b66b02}",
  };
  for (const std::wstring& key_path : keys_to_delete) {
    ASSERT_NO_FATAL_FAILURE(CreateKeyWithValue(key_path, L"Val", L"data"));
  }

  // Verify case-insensitive `AppID` matching for the version-derived CLSID.
  static constexpr wchar_t kLegacyRdpClsid[] =
      L"{0a1b2c3d-1111-2222-3333-444455556666}";
  static constexpr wchar_t kUnrelatedClsid[] =
      L"{0a1b2c3d-7777-8888-9999-aaaabbbbcccc}";
  std::wstring uppercase_app_id(kRdpAppId);
  std::ranges::transform(uppercase_app_id, uppercase_app_id.begin(),
                         [](wchar_t c) { return base::ToUpperASCII(c); });
  ASSERT_NO_FATAL_FAILURE(
      CreateKeyWithValue(base::StrCat({Classes(L"CLSID\\"), kLegacyRdpClsid}),
                         L"AppID", uppercase_app_id.c_str()));
  ASSERT_NO_FATAL_FAILURE(
      CreateKeyWithValue(base::StrCat({Classes(L"CLSID\\"), kUnrelatedClsid}),
                         L"AppID", L"{00000000-0000-0000-0000-000000000000}"));

  // `SOFTWARE\RegisteredApplications` has `kUrlForwarderName` as its sole value
  // to verify the key itself is retained (`delete_key_if_empty=false`), while
  // `SOFTWARE\Google\SecurityKey` is removed when emptied.
  ASSERT_NO_FATAL_FAILURE(CreateKeyWithValue(
      L"SOFTWARE\\RegisteredApplications", kUrlForwarderName, L"path"));
  ASSERT_NO_FATAL_FAILURE(CreateKeyWithValue(
      L"SOFTWARE\\Google\\SecurityKey", L"RemoteSecurityKeyPath", L"path"));

  EXPECT_TRUE(CleanUp());

  for (const std::wstring& key_path : keys_to_delete) {
    SCOPED_TRACE(key_path);
    EXPECT_FALSE(RegistryTestHelperWin::KeyExists(key_path));
  }
  EXPECT_FALSE(RegistryTestHelperWin::KeyExists(host_key));
  EXPECT_FALSE(RegistryTestHelperWin::KeyExists(
      base::StrCat({Classes(L"CLSID\\"), kLegacyRdpClsid})));
  EXPECT_TRUE(RegistryTestHelperWin::KeyExists(
      base::StrCat({Classes(L"CLSID\\"), kUnrelatedClsid})));
  EXPECT_FALSE(RegistryTestHelperWin::ReadStringValue(
                   L"SOFTWARE\\RegisteredApplications", kUrlForwarderName)
                   .has_value());
  EXPECT_TRUE(
      RegistryTestHelperWin::KeyExists(L"SOFTWARE\\RegisteredApplications"));
  EXPECT_FALSE(
      RegistryTestHelperWin::KeyExists(L"SOFTWARE\\Google\\SecurityKey"));
  // Only the leaf keys are removed.
  EXPECT_TRUE(RegistryTestHelperWin::KeyExists(L"SOFTWARE\\Google"));
}

TEST_F(LegacyMsiCleanupTest, KeepsHostKeyWithUnknownSubkeysAndValues) {
  const std::wstring host_key =
      base::StrCat({L"SOFTWARE\\", kChromotingKeyPath});
  ASSERT_NO_FATAL_FAILURE(
      CreateKeyWithValue(host_key + L"\\logging", L"LogToFile", L"1"));
  ASSERT_NO_FATAL_FAILURE(
      CreateKeyWithValue(host_key + L"\\Unknown", L"Value", L"keep-subkey"));
  ASSERT_NO_FATAL_FAILURE(CreateKeyWithValue(host_key, L"Other", L"keep-val"));

  EXPECT_TRUE(CleanUp());

  EXPECT_FALSE(RegistryTestHelperWin::KeyExists(host_key + L"\\logging"));
  EXPECT_EQ(
      RegistryTestHelperWin::ReadStringValue(host_key + L"\\Unknown", L"Value"),
      L"keep-subkey");
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(host_key, L"Other"),
            L"keep-val");
}

TEST_F(LegacyMsiCleanupTest, KeepsSecurityKeyWithOtherValues) {
  ASSERT_NO_FATAL_FAILURE(CreateKeyWithValue(
      L"SOFTWARE\\Google\\SecurityKey", L"RemoteSecurityKeyPath", L"path"));
  ASSERT_NO_FATAL_FAILURE(CreateKeyWithValue(L"SOFTWARE\\Google\\SecurityKey",
                                             L"OtherValue", L"keep"));

  EXPECT_TRUE(CleanUp());

  EXPECT_FALSE(RegistryTestHelperWin::ReadStringValue(
                   L"SOFTWARE\\Google\\SecurityKey", L"RemoteSecurityKeyPath")
                   .has_value());
  EXPECT_EQ(RegistryTestHelperWin::ReadStringValue(
                L"SOFTWARE\\Google\\SecurityKey", L"OtherValue"),
            L"keep");
}

TEST_F(LegacyMsiCleanupTest, RemovesLegacyInstallDirectory) {
  base::FilePath version_dir = legacy_dir_.Append(L"130.0.0.0");
  ASSERT_TRUE(base::CreateDirectory(version_dir));
  ASSERT_TRUE(base::WriteFile(version_dir.Append(kHostBinaryName), "data"));
  ASSERT_TRUE(base::WriteFile(legacy_dir_.Append(L"host.log"), "log"));
  ASSERT_TRUE(base::CreateDirectory(new_dir_));
  ASSERT_TRUE(base::WriteFile(new_dir_.Append(kHostBinaryName), "new"));

  EXPECT_TRUE(CleanUp());

  EXPECT_FALSE(base::PathExists(legacy_dir_));
  // The (now empty) `Google` vendor directory is removed.
  EXPECT_FALSE(base::PathExists(legacy_dir_.DirName()));
  EXPECT_TRUE(base::PathExists(new_dir_.Append(kHostBinaryName)));
}

TEST_F(LegacyMsiCleanupTest, KeepsNonEmptyVendorDirectory) {
  ASSERT_TRUE(base::CreateDirectory(legacy_dir_));
  ASSERT_TRUE(base::WriteFile(legacy_dir_.Append(kHostBinaryName), "data"));
  const base::FilePath other_product = legacy_dir_.DirName().Append(L"Other");
  ASSERT_TRUE(base::CreateDirectory(other_product));

  EXPECT_TRUE(CleanUp());

  EXPECT_FALSE(base::PathExists(legacy_dir_));
  EXPECT_TRUE(base::PathExists(other_product));
}

TEST_F(LegacyMsiCleanupTest, KeepsNonVendorParentDirectory) {
  legacy_dir_ = temp_dir_.GetPath().Append(L"x86").Append(L"Chromoting");
  ASSERT_TRUE(base::CreateDirectory(legacy_dir_));
  ASSERT_TRUE(base::WriteFile(legacy_dir_.Append(kHostBinaryName), "data"));

  EXPECT_TRUE(CleanUp());

  EXPECT_FALSE(base::PathExists(legacy_dir_));
  EXPECT_TRUE(base::PathExists(legacy_dir_.DirName()));
}

TEST_F(LegacyMsiCleanupTest,
       SchedulesLockedFilesAndDirectoriesForDeletionOnReboot) {
  base::FilePath version_dir = legacy_dir_.Append(L"130.0.0.0");
  base::FilePath locked_file = version_dir.Append(L"locked.dll");
  base::FilePath unlocked_file = legacy_dir_.Append(L"unlocked.log");
  ASSERT_TRUE(base::CreateDirectory(version_dir));
  ASSERT_TRUE(base::WriteFile(locked_file, "locked"));
  ASSERT_TRUE(base::WriteFile(unlocked_file, "unlocked"));

  // Hold `locked_file` open without `FLAG_WIN_SHARE_DELETE` so recursive
  // deletion fails and falls back to scheduling remaining entries on reboot.
  base::File lock(locked_file, base::File::FLAG_OPEN | base::File::FLAG_READ);
  ASSERT_TRUE(lock.IsValid());

  EXPECT_FALSE(CleanUp());
  lock.Close();

  ASSERT_FALSE(scheduled_deletes_.empty());
  for (const ScheduledDelete& entry : scheduled_deletes_) {
    EXPECT_TRUE(entry.new_name_is_null);
    EXPECT_EQ(entry.flags, static_cast<DWORD>(MOVEFILE_DELAY_UNTIL_REBOOT));
  }

  auto find_index = [&](const base::FilePath& path) -> std::optional<size_t> {
    for (size_t i = 0; i < scheduled_deletes_.size(); ++i) {
      if (scheduled_deletes_[i].path == path.value()) {
        return i;
      }
    }
    return std::nullopt;
  };
  std::optional<size_t> file_idx = find_index(locked_file);
  std::optional<size_t> subdir_idx = find_index(version_dir);
  std::optional<size_t> root_idx = find_index(legacy_dir_);
  ASSERT_TRUE(file_idx.has_value());
  ASSERT_TRUE(subdir_idx.has_value());
  ASSERT_TRUE(root_idx.has_value());
  EXPECT_LT(*file_idx, *subdir_idx);
  EXPECT_LT(*subdir_idx, *root_idx);
}

TEST_F(LegacyMsiCleanupTest,
       DoesNotTraverseReparsePointRootWhenSchedulingRebootDeletion) {
  base::ScopedTempDir target_dir;
  ASSERT_TRUE(target_dir.CreateUniqueTempDir());
  const base::FilePath target_file = target_dir.GetPath().Append(L"keep.txt");
  ASSERT_TRUE(base::WriteFile(target_file, "keep"));

  ASSERT_TRUE(base::CreateDirectory(legacy_dir_));
  std::optional<base::test::FilePathReparsePoint> reparse_point =
      base::test::FilePathReparsePoint::Create(legacy_dir_,
                                               target_dir.GetPath());
  ASSERT_TRUE(reparse_point.has_value());

  // Hold the reparse point open with data access (`GENERIC_READ`) and without
  // `FILE_SHARE_DELETE` so `DeletePathRecursively` fails with a sharing
  // violation and falls back to reboot-deletion scheduling. (Metadata-only
  // access such as `FILE_READ_ATTRIBUTES` does not enforce share modes.) Only
  // the reparse point itself must be scheduled, never entries inside
  // `target_dir`.
  base::win::ScopedHandle lock(::CreateFileW(
      legacy_dir_.value().c_str(), GENERIC_READ,
      FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
      FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
  ASSERT_TRUE(lock.is_valid());

  EXPECT_FALSE(CleanUp());
  lock.Close();

  ASSERT_EQ(scheduled_deletes_.size(), 1u);
  EXPECT_EQ(scheduled_deletes_[0].path, legacy_dir_.value());
  EXPECT_TRUE(scheduled_deletes_[0].new_name_is_null);
  EXPECT_EQ(scheduled_deletes_[0].flags,
            static_cast<DWORD>(MOVEFILE_DELAY_UNTIL_REBOOT));
  EXPECT_TRUE(base::PathExists(target_file));
}

TEST_F(LegacyMsiCleanupTest, RespectsNewInstallDirOverlap) {
  struct OverlapCase {
    const wchar_t* name;
    base::FilePath (*make_new_dir)(const base::FilePath& legacy_dir);
    bool expect_deleted;
  };
  constexpr auto kCases = std::to_array<OverlapCase>({
      {L"identical", [](const base::FilePath& d) { return d; }, false},
      {L"case_and_trailing_sep",
       [](const base::FilePath& d) {
         return d.DirName().Append(L"LEGACY").AsEndingWithSeparator();
       },
       false},
      {L"forward_slashes",
       [](const base::FilePath& d) {
         std::wstring value = d.value();
         std::ranges::replace(value, L'\\', L'/');
         return base::FilePath(value);
       },
       false},
      {L"new_inside_legacy",
       [](const base::FilePath& d) { return d.Append(L"130.0"); }, false},
      {L"legacy_inside_new",
       [](const base::FilePath& d) { return d.DirName(); }, false},
      {L"empty_new_dir", [](const base::FilePath&) { return base::FilePath(); },
       false},
      {L"sibling_prefix",
       [](const base::FilePath& d) { return d.DirName().Append(L"Legacy2"); },
       true},
  });

  for (const OverlapCase& tc : kCases) {
    SCOPED_TRACE(tc.name);
    base::FilePath case_legacy_dir =
        temp_dir_.GetPath().Append(tc.name).Append(L"Legacy");
    ASSERT_TRUE(base::CreateDirectory(case_legacy_dir));
    ASSERT_TRUE(base::WriteFile(case_legacy_dir.Append(kHostBinaryName), "x"));

    EXPECT_TRUE(CleanUpLegacyMsiArtifacts(case_legacy_dir,
                                          tc.make_new_dir(case_legacy_dir)));
    EXPECT_EQ(!base::PathExists(case_legacy_dir), tc.expect_deleted);
  }
}

TEST_F(LegacyMsiCleanupTest,
       GetLegacyMsiInstallDirResolvesUnderProgramFilesX86) {
  base::ScopedPathOverride program_files_x86(
      base::DIR_PROGRAM_FILESX86, temp_dir_.GetPath(), /*is_absolute=*/true,
      /*create=*/false);

  base::FilePath resolved = GetLegacyMsiInstallDir();
#if defined(OFFICIAL_BUILD)
  base::FilePath expected =
      temp_dir_.GetPath().Append(L"Google").Append(L"Chrome Remote Desktop");
#else
  base::FilePath expected = temp_dir_.GetPath().Append(L"Chromoting");
#endif
  EXPECT_EQ(resolved, expected);

  ASSERT_TRUE(base::CreateDirectory(resolved));
  ASSERT_TRUE(base::WriteFile(resolved.Append(kHostBinaryName), "legacy"));
  EXPECT_TRUE(CleanUpLegacyMsiArtifacts(resolved, new_dir_));
  EXPECT_FALSE(base::PathExists(resolved));
}

}  // namespace remoting::installer
