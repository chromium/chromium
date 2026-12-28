// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/installer/win/setup/file_work_items.h"

#include <windows.h>

#include <aclapi.h>

#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/base_paths_win.h"
#include "base/features.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/process/process_info.h"
#include "base/test/file_path_reparse_point_win.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_path_override.h"
#include "base/test/test_reg_util_win.h"
#include "base/win/access_control_list.h"
#include "base/win/access_token.h"
#include "base/win/scoped_handle.h"
#include "base/win/scoped_localalloc.h"
#include "base/win/security_descriptor.h"
#include "base/win/sid.h"
#include "remoting/host/installer/win/setup/file_util.h"
#include "remoting/host/installer/win/setup/installer_constants.h"
#include "remoting/host/win/config_dir_security.h"
#include "remoting/host/win/security_descriptor.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace remoting::installer {

namespace {

inline constexpr wchar_t kTestBinary1[] = L"test_host.exe";
inline constexpr wchar_t kTestBinary2[] = L"test_core.dll";

inline constexpr auto kTestFiles = std::to_array<const wchar_t*>({
    kTestBinary1,
    kTestBinary2,
});

inline constexpr auto kSingleCorePayload = std::to_array<const wchar_t*>({
    kTestBinary2,
});

void ExpectAdminOwnedAndProtectedDacl(const base::FilePath& path) {
  PSID owner_sid = nullptr;
  PACL dacl = nullptr;
  PSECURITY_DESCRIPTOR raw_sd = nullptr;
  ASSERT_EQ(
      ::GetNamedSecurityInfoW(
          path.value().c_str(), SE_FILE_OBJECT,
          OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &owner_sid,
          /*ppsidGroup=*/nullptr, &dacl, /*ppSacl=*/nullptr, &raw_sd),
      static_cast<DWORD>(ERROR_SUCCESS));
  base::win::ScopedLocalAlloc scoped_sd = base::win::TakeLocalAlloc(raw_sd);
  ASSERT_NE(owner_sid, nullptr);
  ASSERT_NE(dacl, nullptr);
  EXPECT_TRUE(::IsWellKnownSid(owner_sid, WinBuiltinAdministratorsSid));

  SECURITY_DESCRIPTOR_CONTROL control = 0;
  DWORD revision = 0;
  ASSERT_TRUE(
      ::GetSecurityDescriptorControl(scoped_sd.get(), &control, &revision));
  EXPECT_NE(control & SE_DACL_PROTECTED, 0);
}

// Inspects `path`'s DACL for `ALL APPLICATION PACKAGES` (`S-1-15-2-1`) ACEs.
struct AppContainerDaclState {
  ACCESS_MASK allow_mask = 0;
  bool has_allow_rx = false;
  bool has_inheritable_allow_rx = false;
  bool has_deny = false;
  bool dacl_protected = false;
};

std::optional<AppContainerDaclState> InspectAppContainerDacl(
    const base::FilePath& path) {
  std::optional<base::win::SecurityDescriptor> sd =
      base::win::SecurityDescriptor::FromFile(path, DACL_SECURITY_INFORMATION);
  if (!sd.has_value() || !sd->dacl().has_value() || sd->dacl()->is_null()) {
    return std::nullopt;
  }

  AppContainerDaclState state;
  state.dacl_protected = sd->dacl_protected();

  PACL dacl = sd->dacl()->get();
  ACL_SIZE_INFORMATION acl_info = {};
  if (!::GetAclInformation(dacl, &acl_info, sizeof(acl_info),
                           AclSizeInformation)) {
    return std::nullopt;
  }

  const base::win::Sid app_packages_sid(
      base::win::WellKnownSid::kAllApplicationPackages);
  constexpr DWORD kRequiredRx = FILE_GENERIC_READ | FILE_GENERIC_EXECUTE;
  constexpr DWORD kOiCi = OBJECT_INHERIT_ACE | CONTAINER_INHERIT_ACE;
  constexpr GENERIC_MAPPING kFileGenericMapping = {
      FILE_GENERIC_READ, FILE_GENERIC_WRITE, FILE_GENERIC_EXECUTE,
      FILE_ALL_ACCESS};

  for (DWORD i = 0; i < acl_info.AceCount; ++i) {
    void* raw_ace = nullptr;
    if (!::GetAce(dacl, i, &raw_ace)) {
      return std::nullopt;
    }
    const auto* header = static_cast<const ACE_HEADER*>(raw_ace);
    if (header->AceType == ACCESS_DENIED_ACE_TYPE) {
      auto* deny = static_cast<ACCESS_DENIED_ACE*>(raw_ace);
      PSID sid = reinterpret_cast<SID*>(&deny->SidStart);
      if (app_packages_sid.Equal(sid)) {
        state.has_deny = true;
      }
    } else if (header->AceType == ACCESS_ALLOWED_ACE_TYPE) {
      auto* allow = static_cast<ACCESS_ALLOWED_ACE*>(raw_ace);
      PSID sid = reinterpret_cast<SID*>(&allow->SidStart);
      if (!app_packages_sid.Equal(sid)) {
        continue;
      }
      ACCESS_MASK mask = allow->Mask;
      GENERIC_MAPPING mapping = kFileGenericMapping;
      ::MapGenericMask(&mask, &mapping);
      if ((header->AceFlags & INHERIT_ONLY_ACE) == 0) {
        state.allow_mask |= mask;
      }
      if ((mask & kRequiredRx) == kRequiredRx) {
        if ((header->AceFlags & INHERIT_ONLY_ACE) == 0) {
          state.has_allow_rx = true;
        }
        if ((header->AceFlags & kOiCi) == kOiCi) {
          state.has_inheritable_allow_rx = true;
        }
      }
    }
  }
  return state;
}

base::win::SecurityDescriptor CreateProtectedAdminAndCurrentUserSd() {
  base::win::SecurityDescriptor sd;
  sd.set_dacl_protected(true);
  constexpr DWORD kOiCi = OBJECT_INHERIT_ACE | CONTAINER_INHERIT_ACE;
  EXPECT_TRUE(sd.SetDaclEntry(base::win::WellKnownSid::kLocalSystem,
                              base::win::SecurityAccessMode::kGrant,
                              FILE_ALL_ACCESS, kOiCi));
  EXPECT_TRUE(sd.SetDaclEntry(base::win::WellKnownSid::kBuiltinAdministrators,
                              base::win::SecurityAccessMode::kGrant,
                              FILE_ALL_ACCESS, kOiCi));
  std::optional<base::win::AccessToken> token =
      base::win::AccessToken::FromCurrentProcess();
  EXPECT_TRUE(token.has_value());
  if (token.has_value()) {
    EXPECT_TRUE(sd.SetDaclEntry(*token, base::win::SecurityAccessMode::kGrant,
                                FILE_ALL_ACCESS, kOiCi));
  }
  return sd;
}

}  // namespace

class FileWorkItemsTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_NO_FATAL_FAILURE(
        registry_override_manager_.OverrideRegistry(HKEY_LOCAL_MACHINE));
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    // `SecureConfigDirWorkItem` only accepts directories below
    // `%ProgramData%`, so redirect it to the temporary directory.
    program_data_override_.emplace(base::DIR_COMMON_APP_DATA,
                                   temp_dir_.GetPath(), /*is_absolute=*/true,
                                   /*create=*/false);
    source_dir_ = temp_dir_.GetPath().Append(L"source");
    install_dir_ = temp_dir_.GetPath().Append(L"install");

    ASSERT_TRUE(base::CreateDirectory(source_dir_));
    ASSERT_TRUE(base::WriteFile(source_dir_.Append(kTestBinary1), "exe_data"));
    ASSERT_TRUE(base::WriteFile(source_dir_.Append(kTestBinary2), "dll_data"));

    auto move_cb = base::BindRepeating(
        [](std::vector<base::FilePath>* scheduled, const wchar_t* existing,
           const wchar_t* new_name, DWORD flags) -> BOOL {
          if (flags & MOVEFILE_DELAY_UNTIL_REBOOT) {
            scheduled->emplace_back(existing);
            return TRUE;
          }
          return ::MoveFileExW(existing, new_name, flags);
        },
        &reboot_deleted_files_);
    SetMoveFileExCallbackForTesting(move_cb);
    SetConfigDirMoveFileExCallbackForTesting(std::move(move_cb));
  }

  void TearDown() override {
    SetCopyFileCallbackForTesting(CopyFileCallback());
    SetDeleteFileCallbackForTesting(DeleteFileCallback());
    SetMoveFileExCallbackForTesting(MoveFileExCallback());
    SetConfigDirMoveFileExCallbackForTesting({});
  }

  registry_util::RegistryOverrideManager registry_override_manager_;
  base::ScopedTempDir temp_dir_;
  std::optional<base::ScopedPathOverride> program_data_override_;
  base::FilePath source_dir_;
  base::FilePath install_dir_;
  std::vector<base::FilePath> reboot_deleted_files_;
};

TEST_F(FileWorkItemsTest, DeployFilesWorkItem_SuccessAndRollback) {
  DeployFilesWorkItem item(source_dir_, install_dir_, kTestFiles);

  EXPECT_TRUE(item.Do());
  EXPECT_TRUE(base::PathExists(install_dir_.Append(kTestBinary1)));
  EXPECT_TRUE(base::PathExists(install_dir_.Append(kTestBinary2)));

  item.Rollback();
  EXPECT_FALSE(base::PathExists(install_dir_.Append(kTestBinary1)));
  EXPECT_FALSE(base::PathExists(install_dir_.Append(kTestBinary2)));
}

TEST_F(FileWorkItemsTest, DeployFilesWorkItem_MissingSourceFileFails) {
  ASSERT_TRUE(base::DeleteFile(source_dir_.Append(kTestBinary2)));

  DeployFilesWorkItem item(source_dir_, install_dir_, kTestFiles);
  EXPECT_FALSE(item.Do());
}

TEST_F(FileWorkItemsTest, DeployFilesWorkItem_CleansUpStaleOldFiles) {
  ASSERT_TRUE(base::CreateDirectory(install_dir_));
  base::FilePath stale_old = install_dir_.Append(L"stale_file.exe.old");
  ASSERT_TRUE(base::WriteFile(stale_old, "stale"));

  DeployFilesWorkItem item(source_dir_, install_dir_, kTestFiles);
  EXPECT_TRUE(item.Do());
  EXPECT_FALSE(base::PathExists(stale_old));
}

TEST_F(FileWorkItemsTest, DeployFilesWorkItem_StagedRenameRollback) {
  ASSERT_TRUE(base::CreateDirectory(install_dir_));
  base::FilePath existing_dll = install_dir_.Append(kTestBinary2);
  ASSERT_TRUE(base::WriteFile(existing_dll, "old_version_data"));

  DeployFilesWorkItem item(source_dir_, install_dir_, kTestFiles);

  EXPECT_TRUE(item.Do());
  std::string new_content;
  EXPECT_TRUE(base::ReadFileToString(existing_dll, &new_content));
  EXPECT_EQ(new_content, "dll_data");

  base::FilePath old_file = existing_dll.AddExtension(kOldFileExtension);
  EXPECT_TRUE(base::PathExists(old_file));

  item.Rollback();
  EXPECT_FALSE(base::PathExists(install_dir_.Append(kTestBinary1)));
  EXPECT_TRUE(base::PathExists(existing_dll));
  std::string restored_content;
  EXPECT_TRUE(base::ReadFileToString(existing_dll, &restored_content));
  EXPECT_EQ(restored_content, "old_version_data");
  EXPECT_FALSE(base::PathExists(old_file));
}

TEST_F(FileWorkItemsTest, DeployFilesWorkItem_RollbackWhenStagedFilesLocked) {
  ASSERT_TRUE(base::CreateDirectory(install_dir_));
  base::FilePath existing_dll = install_dir_.Append(kTestBinary2);
  ASSERT_TRUE(base::WriteFile(existing_dll, "old_version_data"));

  DeployFilesWorkItem item(source_dir_, install_dir_, kTestFiles);
  ASSERT_TRUE(item.Do());
  reboot_deleted_files_.clear();

  // Simulate both newly created and staged files failing deletion during
  // rollback (e.g., locked by an AV scanner).
  SetDeleteFileCallbackForTesting(
      base::BindRepeating([](const base::FilePath&) { return false; }));

  item.Rollback();

  // Newly created `kTestBinary1` could not be deleted, so it must be renamed
  // out of its canonical path to `.old` and scheduled for reboot deletion.
  base::FilePath created_exe = install_dir_.Append(kTestBinary1);
  base::FilePath created_exe_old = created_exe.AddExtension(kOldFileExtension);
  EXPECT_FALSE(base::PathExists(created_exe));
  EXPECT_TRUE(base::PathExists(created_exe_old));

  // Staged `existing_dll` could not be deleted, so the locked new copy is
  // moved to `.1.old` (since `.old` holds the original binary), scheduled for
  // reboot deletion, and the original binary is restored from `.old`.
  base::FilePath staged_dll_temp_old =
      existing_dll.AddExtension(L"1").AddExtension(kOldFileExtension);
  EXPECT_TRUE(base::PathExists(staged_dll_temp_old));
  EXPECT_TRUE(base::PathExists(existing_dll));
  std::string restored_content;
  EXPECT_TRUE(base::ReadFileToString(existing_dll, &restored_content));
  EXPECT_EQ(restored_content, "old_version_data");

  ASSERT_EQ(reboot_deleted_files_.size(), 2u);
  EXPECT_EQ(reboot_deleted_files_[0], created_exe_old);
  EXPECT_EQ(reboot_deleted_files_[1], staged_dll_temp_old);
}

TEST_F(FileWorkItemsTest,
       DeployFilesWorkItem_RollbackWhenDeleteAndRenameBothFail) {
  DeployFilesWorkItem item(source_dir_, install_dir_, kTestFiles);
  ASSERT_TRUE(item.Do());
  reboot_deleted_files_.clear();

  // Simulate both DeleteFile and MoveFileEx rename failing during rollback.
  SetDeleteFileCallbackForTesting(
      base::BindRepeating([](const base::FilePath&) { return false; }));
  SetMoveFileExCallbackForTesting(base::BindRepeating(
      [](std::vector<base::FilePath>* scheduled, const wchar_t* existing,
         const wchar_t* new_name, DWORD flags) -> BOOL {
        if (flags & MOVEFILE_DELAY_UNTIL_REBOOT) {
          scheduled->emplace_back(existing);
          return TRUE;
        }
        return FALSE;
      },
      &reboot_deleted_files_));

  item.Rollback();

  // When MoveLockedFileToOldPath also fails, RollbackImpl falls back to
  // scheduling the canonical file paths for deletion on reboot.
  ASSERT_EQ(reboot_deleted_files_.size(), 2u);
  EXPECT_EQ(reboot_deleted_files_[0], install_dir_.Append(kTestBinary2));
  EXPECT_EQ(reboot_deleted_files_[1], install_dir_.Append(kTestBinary1));
}

TEST_F(FileWorkItemsTest,
       DeployFilesWorkItem_PartialCopyFailureRollsBackCompletedFiles) {
  ASSERT_TRUE(base::CreateDirectory(install_dir_));
  base::FilePath existing_exe = install_dir_.Append(kTestBinary1);
  ASSERT_TRUE(base::WriteFile(existing_exe, "original_exe_data"));

  // Allow copying the first file (`kTestBinary1`) to succeed, then fail on the
  // second file (`kTestBinary2`).
  int copy_count = 0;
  SetCopyFileCallbackForTesting(base::BindRepeating(
      [](int* count, const base::FilePath& from, const base::FilePath& to) {
        if (++(*count) == 1) {
          return base::CopyFile(from, to);
        }
        return false;
      },
      &copy_count));

  DeployFilesWorkItem item(source_dir_, install_dir_, kTestFiles);
  EXPECT_FALSE(item.Do());

  item.Rollback();

  // `kTestBinary1` must be restored to its original content, and `kTestBinary2`
  // must not exist.
  EXPECT_TRUE(base::PathExists(existing_exe));
  std::string restored_exe;
  EXPECT_TRUE(base::ReadFileToString(existing_exe, &restored_exe));
  EXPECT_EQ(restored_exe, "original_exe_data");
  EXPECT_FALSE(base::PathExists(install_dir_.Append(kTestBinary2)));
}

TEST_F(FileWorkItemsTest, DeleteFilesWorkItem_DeletesInstalledFiles) {
  ASSERT_TRUE(base::CreateDirectory(install_dir_));
  ASSERT_TRUE(base::WriteFile(install_dir_.Append(kTestBinary1), "exe_data"));
  ASSERT_TRUE(base::WriteFile(install_dir_.Append(kTestBinary2), "dll_data"));

  DeleteFilesWorkItem item(install_dir_, kTestFiles);
  EXPECT_TRUE(item.Do());
  EXPECT_FALSE(base::PathExists(install_dir_.Append(kTestBinary1)));
  EXPECT_FALSE(base::PathExists(install_dir_.Append(kTestBinary2)));
  EXPECT_FALSE(base::DirectoryExists(install_dir_));
}

TEST_F(FileWorkItemsTest, DeleteFilesWorkItem_NonExistentDirectorySucceeds) {
  base::FilePath non_existent = temp_dir_.GetPath().Append(L"does_not_exist");
  DeleteFilesWorkItem item(non_existent, kTestFiles);
  EXPECT_TRUE(item.Do());
}

TEST_F(FileWorkItemsTest,
       DeleteFilesWorkItem_PreservesDirectoryWithExtraFiles) {
  DeployFilesWorkItem deploy_item(source_dir_, install_dir_,
                                  kSingleCorePayload);
  ASSERT_TRUE(deploy_item.Do());
  reboot_deleted_files_.clear();

  // Add an untracked file in `install_dir_`. DeleteFilesWorkItem should delete
  // the payload file and schedule `install_dir_` for reboot removal when
  // RemoveDirectoryW returns ERROR_DIR_NOT_EMPTY.
  base::FilePath extra_file = install_dir_.Append(L"extra_file.txt");
  ASSERT_TRUE(base::WriteFile(extra_file, "extra"));

  DeleteFilesWorkItem delete_item(install_dir_, kSingleCorePayload);
  EXPECT_TRUE(delete_item.Do());
  EXPECT_FALSE(base::PathExists(install_dir_.Append(kTestBinary2)));
  EXPECT_TRUE(base::PathExists(extra_file));
  ASSERT_EQ(reboot_deleted_files_.size(), 1u);
  EXPECT_EQ(reboot_deleted_files_[0], install_dir_);
}

TEST_F(FileWorkItemsTest, DeleteFilesWorkItem_LockedFileScheduledForReboot) {
  DeployFilesWorkItem deploy_item(source_dir_, install_dir_,
                                  kSingleCorePayload);
  ASSERT_TRUE(deploy_item.Do());
  reboot_deleted_files_.clear();

  base::FilePath installed_file = install_dir_.Append(kTestBinary2);
  base::FilePath old_file = installed_file.AddExtension(kOldFileExtension);

  SetDeleteFileCallbackForTesting(
      base::BindRepeating([](const base::FilePath&) { return false; }));

  DeleteFilesWorkItem delete_item(install_dir_, kSingleCorePayload);
  EXPECT_TRUE(delete_item.Do());
  // Both the renamed `.old` file and `install_dir_` should be scheduled for
  // reboot removal.
  ASSERT_EQ(reboot_deleted_files_.size(), 2u);
  EXPECT_EQ(reboot_deleted_files_[0], old_file);
  EXPECT_EQ(reboot_deleted_files_[1], install_dir_);
  EXPECT_FALSE(base::PathExists(installed_file));
  EXPECT_TRUE(base::PathExists(old_file));
}

TEST_F(FileWorkItemsTest,
       DeleteFilesWorkItem_ExclusiveLockedFileScheduledForReboot) {
  DeployFilesWorkItem deploy_item(source_dir_, install_dir_,
                                  kSingleCorePayload);
  ASSERT_TRUE(deploy_item.Do());
  reboot_deleted_files_.clear();

  base::FilePath installed_file = install_dir_.Append(kTestBinary2);

  // Lock the file exclusively without FILE_SHARE_DELETE so
  // MoveLockedFileToOldPath fails, triggering the fallback to
  // ScheduleDeleteOnReboot(file_path).
  base::File locked_file(installed_file,
                         base::File::FLAG_OPEN | base::File::FLAG_READ);
  ASSERT_TRUE(locked_file.IsValid());

  DeleteFilesWorkItem delete_item(install_dir_, kSingleCorePayload);
  EXPECT_FALSE(delete_item.Do());
  // Both the locked original file and `install_dir_` should be scheduled for
  // reboot removal.
  ASSERT_EQ(reboot_deleted_files_.size(), 2u);
  EXPECT_EQ(reboot_deleted_files_[0], installed_file);
  EXPECT_EQ(reboot_deleted_files_[1], install_dir_);
  EXPECT_TRUE(base::PathExists(installed_file));

  locked_file.Close();
}

TEST_F(FileWorkItemsTest,
       DeleteFilesWorkItem_LockedSetupBinaryRelocatedToSystemTemp) {
  base::FilePath fake_system_temp =
      temp_dir_.GetPath().Append(L"fake_system_temp");
  ASSERT_TRUE(base::CreateDirectory(fake_system_temp));
  fake_system_temp = base::MakeLongFilePath(fake_system_temp);
  ASSERT_FALSE(fake_system_temp.empty());
  base::ScopedPathOverride system_temp_override(
      base::DIR_SYSTEM_TEMP, fake_system_temp, /*is_absolute=*/true,
      /*create=*/false);

  ASSERT_TRUE(base::CreateDirectory(install_dir_));
  base::FilePath setup_exe = install_dir_.Append(kSetupBinaryName);
  ASSERT_TRUE(base::WriteFile(setup_exe, "setup_binary"));

  // Simulate `remoting_setup.exe` failing in-place deletion because it is the
  // currently running executable.
  SetDeleteFileCallbackForTesting(
      base::BindRepeating([](const base::FilePath&) { return false; }));

  constexpr auto kSetupPayload = std::to_array<const wchar_t*>({
      kSetupBinaryName,
  });
  DeleteFilesWorkItem delete_item(install_dir_, kSetupPayload);
  EXPECT_TRUE(delete_item.Do());

  // `install_dir_` should be removed immediately with no `.old` file left.
  EXPECT_FALSE(base::PathExists(setup_exe));
  EXPECT_FALSE(base::DirectoryExists(install_dir_));

  // The relocated copy in `DIR_SYSTEM_TEMP` should use the `remoting_setup_`
  // prefix, exist on disk, and be scheduled for deletion on reboot.
  ASSERT_EQ(reboot_deleted_files_.size(), 1u);
  EXPECT_EQ(reboot_deleted_files_[0].DirName(), fake_system_temp);
  EXPECT_TRUE(reboot_deleted_files_[0].BaseName().value().starts_with(
      L"remoting_setup_"));
  EXPECT_TRUE(base::PathExists(reboot_deleted_files_[0]));
  std::string relocated_content;
  EXPECT_TRUE(
      base::ReadFileToString(reboot_deleted_files_[0], &relocated_content));
  EXPECT_EQ(relocated_content, "setup_binary");
}

TEST_F(FileWorkItemsTest,
       DeleteFilesWorkItem_LockedSetupBinaryFallsBackToOldOnMoveFailure) {
  base::FilePath fake_system_temp =
      temp_dir_.GetPath().Append(L"fake_system_temp");
  ASSERT_TRUE(base::CreateDirectory(fake_system_temp));
  fake_system_temp = base::MakeLongFilePath(fake_system_temp);
  ASSERT_FALSE(fake_system_temp.empty());
  base::ScopedPathOverride system_temp_override(
      base::DIR_SYSTEM_TEMP, fake_system_temp, /*is_absolute=*/true,
      /*create=*/false);

  ASSERT_TRUE(base::CreateDirectory(install_dir_));
  base::FilePath setup_exe = install_dir_.Append(kSetupBinaryName);
  ASSERT_TRUE(base::WriteFile(setup_exe, "setup_binary"));

  SetDeleteFileCallbackForTesting(
      base::BindRepeating([](const base::FilePath&) { return false; }));
  // Fail moves into `fake_system_temp` (simulating cross-volume
  // `ERROR_NOT_SAME_DEVICE`), while allowing same-directory `.old` rename.
  SetMoveFileExCallbackForTesting(base::BindRepeating(
      [](std::vector<base::FilePath>* scheduled,
         const base::FilePath& system_temp, const wchar_t* existing,
         const wchar_t* new_name, DWORD flags) -> BOOL {
        if (flags & MOVEFILE_DELAY_UNTIL_REBOOT) {
          scheduled->emplace_back(existing);
          return TRUE;
        }
        if (new_name && base::FilePath(new_name).DirName() == system_temp) {
          ::SetLastError(ERROR_NOT_SAME_DEVICE);
          return FALSE;
        }
        return ::MoveFileExW(existing, new_name, flags);
      },
      &reboot_deleted_files_, fake_system_temp));

  constexpr auto kSetupPayload = std::to_array<const wchar_t*>({
      kSetupBinaryName,
  });
  DeleteFilesWorkItem delete_item(install_dir_, kSetupPayload);
  EXPECT_TRUE(delete_item.Do());

  base::FilePath old_setup = setup_exe.AddExtension(kOldFileExtension);
  EXPECT_FALSE(base::PathExists(setup_exe));
  EXPECT_TRUE(base::PathExists(old_setup));
  EXPECT_TRUE(base::IsDirectoryEmpty(fake_system_temp));
  ASSERT_EQ(reboot_deleted_files_.size(), 2u);
  EXPECT_EQ(reboot_deleted_files_[0], old_setup);
  EXPECT_EQ(reboot_deleted_files_[1], install_dir_);
}

TEST_F(
    FileWorkItemsTest,
    DeleteFilesWorkItem_LockedSetupBinaryFallsBackToOldOnRebootScheduleFail) {
  base::FilePath fake_system_temp =
      temp_dir_.GetPath().Append(L"fake_system_temp");
  ASSERT_TRUE(base::CreateDirectory(fake_system_temp));
  fake_system_temp = base::MakeLongFilePath(fake_system_temp);
  ASSERT_FALSE(fake_system_temp.empty());
  base::ScopedPathOverride system_temp_override(
      base::DIR_SYSTEM_TEMP, fake_system_temp, /*is_absolute=*/true,
      /*create=*/false);

  ASSERT_TRUE(base::CreateDirectory(install_dir_));
  base::FilePath setup_exe = install_dir_.Append(kSetupBinaryName);
  ASSERT_TRUE(base::WriteFile(setup_exe, "setup_binary"));

  SetDeleteFileCallbackForTesting(
      base::BindRepeating([](const base::FilePath&) { return false; }));
  // Fail `MOVEFILE_DELAY_UNTIL_REBOOT` for the relocated copy in
  // `fake_system_temp` so it must be moved back and fall back to `.old`.
  SetMoveFileExCallbackForTesting(base::BindRepeating(
      [](std::vector<base::FilePath>* scheduled,
         const base::FilePath& system_temp, const wchar_t* existing,
         const wchar_t* new_name, DWORD flags) -> BOOL {
        if (flags & MOVEFILE_DELAY_UNTIL_REBOOT) {
          if (base::FilePath(existing).DirName() == system_temp) {
            ::SetLastError(ERROR_ACCESS_DENIED);
            return FALSE;
          }
          scheduled->emplace_back(existing);
          return TRUE;
        }
        return ::MoveFileExW(existing, new_name, flags);
      },
      &reboot_deleted_files_, fake_system_temp));

  constexpr auto kSetupPayload = std::to_array<const wchar_t*>({
      kSetupBinaryName,
  });
  DeleteFilesWorkItem delete_item(install_dir_, kSetupPayload);
  EXPECT_TRUE(delete_item.Do());

  base::FilePath old_setup = setup_exe.AddExtension(kOldFileExtension);
  EXPECT_FALSE(base::PathExists(setup_exe));
  EXPECT_TRUE(base::PathExists(old_setup));
  EXPECT_TRUE(base::IsDirectoryEmpty(fake_system_temp));
  ASSERT_EQ(reboot_deleted_files_.size(), 2u);
  EXPECT_EQ(reboot_deleted_files_[0], old_setup);
  EXPECT_EQ(reboot_deleted_files_[1], install_dir_);
}

TEST_F(FileWorkItemsTest,
       DeleteFilesWorkItem_StepsCwdOutOfInstallDirBeforeRemoval) {
  base::FilePath original_cwd;
  ASSERT_TRUE(base::GetCurrentDirectory(&original_cwd));
  base::ScopedClosureRunner restore_cwd(base::BindOnce(
      [](const base::FilePath& dir) { base::SetCurrentDirectory(dir); },
      original_cwd));

  base::FilePath fake_system_dir =
      temp_dir_.GetPath().Append(L"fake_system_dir");
  ASSERT_TRUE(base::CreateDirectory(fake_system_dir));
  fake_system_dir = base::MakeLongFilePath(fake_system_dir);
  ASSERT_FALSE(fake_system_dir.empty());
  base::ScopedPathOverride system_dir_override(
      base::DIR_SYSTEM, fake_system_dir, /*is_absolute=*/true,
      /*create=*/false);

  ASSERT_TRUE(base::CreateDirectory(install_dir_));
  ASSERT_TRUE(base::WriteFile(install_dir_.Append(kTestBinary1), "exe_data"));
  ASSERT_TRUE(base::SetCurrentDirectory(install_dir_));

  // Pass `install_dir_` with a trailing separator to verify normalized CWD
  // matching.
  DeleteFilesWorkItem delete_item(install_dir_.AsEndingWithSeparator(),
                                  kTestFiles);
  EXPECT_TRUE(delete_item.Do());

  EXPECT_FALSE(base::DirectoryExists(install_dir_));
  EXPECT_TRUE(reboot_deleted_files_.empty());
  base::FilePath after_cwd;
  ASSERT_TRUE(base::GetCurrentDirectory(&after_cwd));
  EXPECT_TRUE(IsSameDirectoryPath(after_cwd, fake_system_dir));
}

TEST_F(FileWorkItemsTest, DeleteFilesWorkItem_StepsCwdOutOfInstallDirSubdir) {
  base::FilePath original_cwd;
  ASSERT_TRUE(base::GetCurrentDirectory(&original_cwd));
  base::ScopedClosureRunner restore_cwd(base::BindOnce(
      [](const base::FilePath& dir) { base::SetCurrentDirectory(dir); },
      original_cwd));

  base::FilePath fake_system_dir =
      temp_dir_.GetPath().Append(L"fake_system_dir");
  ASSERT_TRUE(base::CreateDirectory(fake_system_dir));
  fake_system_dir = base::MakeLongFilePath(fake_system_dir);
  ASSERT_FALSE(fake_system_dir.empty());
  base::ScopedPathOverride system_dir_override(
      base::DIR_SYSTEM, fake_system_dir, /*is_absolute=*/true,
      /*create=*/false);

  base::FilePath nested_dir = install_dir_.Append(L"nested");
  ASSERT_TRUE(base::CreateDirectory(nested_dir));
  ASSERT_TRUE(base::SetCurrentDirectory(nested_dir));

  DeleteFilesWorkItem delete_item(install_dir_, kTestFiles);
  EXPECT_TRUE(delete_item.Do());

  base::FilePath after_cwd;
  ASSERT_TRUE(base::GetCurrentDirectory(&after_cwd));
  EXPECT_TRUE(IsSameDirectoryPath(after_cwd, fake_system_dir));
}

TEST_F(FileWorkItemsTest, DeleteFilesWorkItem_CleansUpRuntimeLogsAndCrashDirs) {
  ASSERT_TRUE(base::CreateDirectory(install_dir_));
  ASSERT_TRUE(base::WriteFile(install_dir_.Append(kTestBinary1), "exe_data"));
  ASSERT_TRUE(base::WriteFile(
      install_dir_.Append(L"chrome_remote_desktop_20261217.log"), "log"));
  ASSERT_TRUE(base::WriteFile(install_dir_.Append(L"latest.log"), "log"));

  base::FilePath minidumps_dir = install_dir_.Append(L"minidumps");
  base::FilePath crashpad_reports =
      install_dir_.Append(L"crashpad").Append(L"reports");
  ASSERT_TRUE(base::CreateDirectory(minidumps_dir));
  ASSERT_TRUE(base::CreateDirectory(crashpad_reports));
  ASSERT_TRUE(base::WriteFile(minidumps_dir.Append(L"dump.dmp"), "dmp"));
  ASSERT_TRUE(base::WriteFile(crashpad_reports.Append(L"r.dmp"), "dmp"));
  ASSERT_TRUE(base::WriteFile(
      install_dir_.Append(L"crashpad").Append(L"settings.dat"), "settings"));

  DeleteFilesWorkItem item(install_dir_, kTestFiles);
  EXPECT_TRUE(item.Do());
  EXPECT_FALSE(base::DirectoryExists(install_dir_));
  EXPECT_TRUE(reboot_deleted_files_.empty());
}

TEST_F(FileWorkItemsTest,
       DeleteFilesWorkItem_PreservesNonLogExtensionAndRegularRuntimeNamedFile) {
  ASSERT_TRUE(base::CreateDirectory(install_dir_));
  base::FilePath lookalike_file = install_dir_.Append(L"notes.logbook");
  base::FilePath regular_minidumps_file = install_dir_.Append(L"minidumps");
  ASSERT_TRUE(base::WriteFile(lookalike_file, "user_notes"));
  ASSERT_TRUE(base::WriteFile(regular_minidumps_file, "not_a_dir"));

  DeleteFilesWorkItem item(install_dir_, kTestFiles);
  EXPECT_TRUE(item.Do());

  EXPECT_TRUE(base::PathExists(lookalike_file));
  EXPECT_TRUE(base::PathExists(regular_minidumps_file));
  ASSERT_EQ(reboot_deleted_files_.size(), 1u);
  EXPECT_EQ(reboot_deleted_files_[0], install_dir_);
}

TEST_F(FileWorkItemsTest,
       DeleteFilesWorkItem_RuntimeLogSymlinkUnlinkedWithoutDeletingTarget) {
  base::ScopedTempDir external_target;
  ASSERT_TRUE(external_target.CreateUniqueTempDir());
  base::FilePath external_file = external_target.GetPath().Append(L"keep.log");
  ASSERT_TRUE(base::WriteFile(external_file, "external_log"));

  ASSERT_TRUE(base::CreateDirectory(install_dir_));
  base::FilePath latest_log = install_dir_.Append(L"latest.log");
  if (!::CreateSymbolicLinkW(latest_log.value().c_str(),
                             external_file.value().c_str(),
                             /*dwFlags=*/0)) {
    DWORD err = ::GetLastError();
    if (err == ERROR_PRIVILEGE_NOT_HELD) {
      GTEST_SKIP() << "Requires SeCreateSymbolicLinkPrivilege.";
    }
    FAIL() << "CreateSymbolicLinkW failed with error " << err;
  }

  DeleteFilesWorkItem item(install_dir_, kTestFiles);
  EXPECT_TRUE(item.Do());

  EXPECT_FALSE(base::PathExists(latest_log));
  EXPECT_FALSE(base::DirectoryExists(install_dir_));
  EXPECT_TRUE(base::PathExists(external_file));
  std::string content;
  EXPECT_TRUE(base::ReadFileToString(external_file, &content));
  EXPECT_EQ(content, "external_log");
}

TEST_F(FileWorkItemsTest,
       DeleteFilesWorkItem_LockedRuntimeLogMovedToOldAndScheduledForReboot) {
  ASSERT_TRUE(base::CreateDirectory(install_dir_));
  base::FilePath log_file = install_dir_.Append(L"host.log");
  ASSERT_TRUE(base::WriteFile(log_file, "log_data"));

  SetDeleteFileCallbackForTesting(
      base::BindRepeating([](const base::FilePath&) { return false; }));

  DeleteFilesWorkItem item(install_dir_, kTestFiles);
  EXPECT_TRUE(item.Do());

  base::FilePath old_log = log_file.AddExtension(kOldFileExtension);
  EXPECT_FALSE(base::PathExists(log_file));
  EXPECT_TRUE(base::PathExists(old_log));
  ASSERT_EQ(reboot_deleted_files_.size(), 2u);
  EXPECT_EQ(reboot_deleted_files_[0], old_log);
  EXPECT_EQ(reboot_deleted_files_[1], install_dir_);
}

TEST_F(
    FileWorkItemsTest,
    DeleteFilesWorkItem_UnmovableLockedRuntimeLogScheduledDirectlyForReboot) {
  ASSERT_TRUE(base::CreateDirectory(install_dir_));
  base::FilePath log_file = install_dir_.Append(L"host.log");
  ASSERT_TRUE(base::WriteFile(log_file, "log_data"));

  // Lock without FILE_SHARE_DELETE so both DeleteFile and MoveFileEx fail.
  base::File lock(log_file, base::File::FLAG_OPEN | base::File::FLAG_READ);
  ASSERT_TRUE(lock.IsValid());

  DeleteFilesWorkItem item(install_dir_, kTestFiles);
  EXPECT_TRUE(item.Do());

  EXPECT_TRUE(base::PathExists(log_file));
  ASSERT_EQ(reboot_deleted_files_.size(), 2u);
  EXPECT_EQ(reboot_deleted_files_[0], log_file);
  EXPECT_EQ(reboot_deleted_files_[1], install_dir_);

  lock.Close();
}

TEST_F(FileWorkItemsTest,
       DeleteFilesWorkItem_RuntimeSubdirJunctionDoesNotDeleteTarget) {
  // Disable `//base`'s own reparse-point guard so this test specifically
  // exercises `CleanupRuntimeArtifacts()`'s explicit reparse-point handling.
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      base::features::kPreventReparsePointTraversal);

  base::ScopedTempDir external_target;
  ASSERT_TRUE(external_target.CreateUniqueTempDir());
  base::FilePath external_file = external_target.GetPath().Append(L"keep.txt");
  ASSERT_TRUE(base::WriteFile(external_file, "important"));

  ASSERT_TRUE(base::CreateDirectory(install_dir_));
  base::FilePath crashpad_junction = install_dir_.Append(L"crashpad");
  ASSERT_TRUE(base::CreateDirectory(crashpad_junction));
  std::optional<base::test::FilePathReparsePoint> reparse_point =
      base::test::FilePathReparsePoint::Create(crashpad_junction,
                                               external_target.GetPath());
  ASSERT_TRUE(reparse_point.has_value());

  DeleteFilesWorkItem item(install_dir_, kTestFiles);
  EXPECT_TRUE(item.Do());

  // The junction itself is unlinked while the external target stays intact.
  // (`reparse_point` holds an open directory handle for its lifetime, so
  // `install_dir_` removal may defer until the handle closes.)
  EXPECT_FALSE(base::PathExists(crashpad_junction));
  EXPECT_TRUE(base::PathExists(external_file));
  for (const base::FilePath& scheduled : reboot_deleted_files_) {
    EXPECT_NE(scheduled, crashpad_junction);
  }
}

TEST_F(FileWorkItemsTest,
       DeleteFilesWorkItem_ReadOnlyRuntimeSubdirJunctionUnlinked) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      base::features::kPreventReparsePointTraversal);

  base::ScopedTempDir external_target;
  ASSERT_TRUE(external_target.CreateUniqueTempDir());
  base::FilePath external_file = external_target.GetPath().Append(L"keep.txt");
  ASSERT_TRUE(base::WriteFile(external_file, "important"));

  ASSERT_TRUE(base::CreateDirectory(install_dir_));
  base::FilePath crashpad_junction = install_dir_.Append(L"crashpad");
  ASSERT_TRUE(base::CreateDirectory(crashpad_junction));
  std::optional<base::test::FilePathReparsePoint> reparse_point =
      base::test::FilePathReparsePoint::Create(crashpad_junction,
                                               external_target.GetPath());
  ASSERT_TRUE(reparse_point.has_value());

  const DWORD attrs = ::GetFileAttributesW(crashpad_junction.value().c_str());
  ASSERT_NE(attrs, INVALID_FILE_ATTRIBUTES);
  ASSERT_TRUE(::SetFileAttributesW(crashpad_junction.value().c_str(),
                                   attrs | FILE_ATTRIBUTE_READONLY));

  DeleteFilesWorkItem item(install_dir_, kTestFiles);
  EXPECT_TRUE(item.Do());

  EXPECT_FALSE(base::PathExists(crashpad_junction));
  EXPECT_TRUE(base::PathExists(external_file));
  for (const base::FilePath& scheduled : reboot_deleted_files_) {
    EXPECT_NE(scheduled, crashpad_junction);
  }
}

TEST_F(FileWorkItemsTest,
       DeleteFilesWorkItem_StepsCwdOutOfRuntimeSubdirBeforeCleanup) {
  base::FilePath original_cwd;
  ASSERT_TRUE(base::GetCurrentDirectory(&original_cwd));
  base::ScopedClosureRunner restore_cwd(base::BindOnce(
      [](const base::FilePath& dir) { base::SetCurrentDirectory(dir); },
      original_cwd));

  base::FilePath fake_system_dir =
      temp_dir_.GetPath().Append(L"fake_system_dir");
  ASSERT_TRUE(base::CreateDirectory(fake_system_dir));
  fake_system_dir = base::MakeLongFilePath(fake_system_dir);
  ASSERT_FALSE(fake_system_dir.empty());
  base::ScopedPathOverride system_dir_override(
      base::DIR_SYSTEM, fake_system_dir, /*is_absolute=*/true,
      /*create=*/false);

  base::FilePath crashpad_reports =
      install_dir_.Append(L"crashpad").Append(L"reports");
  ASSERT_TRUE(base::CreateDirectory(crashpad_reports));
  ASSERT_TRUE(base::WriteFile(crashpad_reports.Append(L"r.dmp"), "dmp"));
  ASSERT_TRUE(base::SetCurrentDirectory(crashpad_reports));

  DeleteFilesWorkItem delete_item(install_dir_, kTestFiles);
  EXPECT_TRUE(delete_item.Do());

  EXPECT_FALSE(base::DirectoryExists(install_dir_));
  EXPECT_TRUE(reboot_deleted_files_.empty());
  base::FilePath after_cwd;
  ASSERT_TRUE(base::GetCurrentDirectory(&after_cwd));
  EXPECT_TRUE(IsSameDirectoryPath(after_cwd, fake_system_dir));
}

TEST_F(FileWorkItemsTest,
       DeleteFilesWorkItem_LockedRuntimeCrashpadFileScheduledForReboot) {
  ASSERT_TRUE(base::CreateDirectory(install_dir_));
  base::FilePath crashpad_dir = install_dir_.Append(L"crashpad");
  base::FilePath reports_dir = crashpad_dir.Append(L"reports");
  base::FilePath pending_dir = reports_dir.Append(L"pending");
  ASSERT_TRUE(base::CreateDirectory(pending_dir));
  base::FilePath locked_report = pending_dir.Append(L"locked.dmp");
  ASSERT_TRUE(base::WriteFile(locked_report, "dmp"));

  // Lock the file without FILE_SHARE_DELETE so DeletePathRecursively fails.
  base::File lock(locked_report, base::File::FLAG_OPEN | base::File::FLAG_READ);
  ASSERT_TRUE(lock.IsValid());

  DeleteFilesWorkItem item(install_dir_, kTestFiles);
  EXPECT_TRUE(item.Do());

  // Remaining locked file, nested subdirs (deepest first), and `install_dir_`
  // should all be scheduled for reboot deletion in exact order.
  ASSERT_EQ(reboot_deleted_files_.size(), 5u);
  EXPECT_EQ(reboot_deleted_files_[0], locked_report);
  EXPECT_EQ(reboot_deleted_files_[1], pending_dir);
  EXPECT_EQ(reboot_deleted_files_[2], reports_dir);
  EXPECT_EQ(reboot_deleted_files_[3], crashpad_dir);
  EXPECT_EQ(reboot_deleted_files_[4], install_dir_);

  lock.Close();
}

// Note: Windows CQ bots (`win-rel`) execute Swarming tasks with UAC disabled
// (`EnableLUA=0`), so `base::IsCurrentProcessElevated()` is true on CQ.
TEST_F(FileWorkItemsTest,
       SecureConfigDirWorkItem_CreatesDirectoriesAndRollsBackInReverseOrder) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  base::FilePath fake_program_data =
      temp_dir_.GetPath().Append(L"fake_program_data");
  ASSERT_TRUE(base::CreateDirectory(fake_program_data));
  base::ScopedPathOverride program_data_override(
      base::DIR_COMMON_APP_DATA, fake_program_data, /*is_absolute=*/true,
      /*create=*/false);

  base::FilePath vendor_dir = fake_program_data.Append(L"Google");
  base::FilePath crd_config_dir = vendor_dir.Append(L"Chrome Remote Desktop");
  SecureConfigDirWorkItem item(crd_config_dir);

  ASSERT_TRUE(item.Do());
  EXPECT_TRUE(base::DirectoryExists(vendor_dir));
  EXPECT_TRUE(base::DirectoryExists(crd_config_dir));
  ASSERT_NO_FATAL_FAILURE(ExpectAdminOwnedAndProtectedDacl(vendor_dir));
  ASSERT_NO_FATAL_FAILURE(ExpectAdminOwnedAndProtectedDacl(crd_config_dir));

  item.Rollback();
  EXPECT_FALSE(base::DirectoryExists(crd_config_dir));
  EXPECT_FALSE(base::DirectoryExists(vendor_dir));
}

TEST_F(FileWorkItemsTest,
       SecureConfigDirWorkItem_RollbackPreservesPreExistingDirectory) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  // A pre-existing configuration directory containing a `BA`-owned config file.
  // `SecureConfigDirectory()` replaces unrecorded pre-existing directories
  // while preserving trusted files, and omits replaced pre-existing directories
  // from `out_created_dirs`, so `Rollback()` must leave both `config_dir` and
  // `trusted_file` intact.
  base::FilePath config_dir = temp_dir_.GetPath().Append(L"precreated_config");
  ScopedSd config_dir_sd =
      ConvertSddlToSd("O:BAG:BAD:P(A;OICI;GA;;;SY)(A;OICI;GA;;;BA)");
  ASSERT_TRUE(config_dir_sd);
  SECURITY_ATTRIBUTES config_dir_sa = {sizeof(config_dir_sa),
                                       config_dir_sd.get(), FALSE};
  ASSERT_TRUE(::CreateDirectoryW(config_dir.value().c_str(), &config_dir_sa));

  base::FilePath trusted_file = config_dir.Append(L"host_unprivileged.json");
  ScopedSd trusted_sd = ConvertSddlToSd("O:BAG:BAD:(A;;GA;;;BA)(A;;GA;;;SY)");
  ASSERT_TRUE(trusted_sd);
  SECURITY_ATTRIBUTES trusted_sa = {sizeof(trusted_sa), trusted_sd.get(),
                                    FALSE};
  {
    base::win::ScopedHandle h(
        ::CreateFileW(trusted_file.value().c_str(), GENERIC_WRITE, 0,
                      &trusted_sa, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
    ASSERT_TRUE(h.is_valid());
  }

  SecureConfigDirWorkItem item(config_dir);
  ASSERT_TRUE(item.Do());
  EXPECT_TRUE(base::PathExists(trusted_file));

  item.Rollback();
  EXPECT_TRUE(base::DirectoryExists(config_dir));
  EXPECT_TRUE(base::PathExists(trusted_file));
}

TEST_F(FileWorkItemsTest,
       SecureConfigDirWorkItem_FailsWhenConfigDirIsReparsePoint) {
  base::ScopedTempDir target_dir;
  ASSERT_TRUE(target_dir.CreateUniqueTempDir());

  base::FilePath junction_dir = temp_dir_.GetPath().Append(L"junction_config");
  ASSERT_TRUE(base::CreateDirectory(junction_dir));

  std::optional<base::test::FilePathReparsePoint> reparse_point =
      base::test::FilePathReparsePoint::Create(junction_dir,
                                               target_dir.GetPath());
  ASSERT_TRUE(reparse_point.has_value());

  SecureConfigDirWorkItem item(junction_dir);
  EXPECT_FALSE(item.Do());
}

TEST_F(
    FileWorkItemsTest,
    GrantInstallDirAppContainerAccess_GrantsInheritableRxWithoutPropagating) {
  constexpr ACCESS_MASK kExpectedRx = FILE_GENERIC_READ | FILE_GENERIC_EXECUTE;
  ASSERT_TRUE(base::CreateDirectory(install_dir_));
  base::win::SecurityDescriptor protected_sd =
      CreateProtectedAdminAndCurrentUserSd();
  ASSERT_TRUE(
      protected_sd.WriteToFile(install_dir_, DACL_SECURITY_INFORMATION));

  // Create a pre-existing child with an unprotected (auto-inherited) DACL so
  // `SE_FILE_OBJECT` propagation would add the AppContainer ACE to it, proving
  // that `SecurityObjectType::kKernel` updates `install_dir_` non-propagating.
  base::FilePath existing_child = install_dir_.Append(kTestBinary1);
  ASSERT_TRUE(base::WriteFile(existing_child, "existing"));
  std::optional<AppContainerDaclState> before_existing_child =
      InspectAppContainerDacl(existing_child);
  ASSERT_TRUE(before_existing_child.has_value());
  EXPECT_FALSE(before_existing_child->dacl_protected);
  EXPECT_FALSE(before_existing_child->has_allow_rx);

  std::optional<AppContainerDaclState> before_dir =
      InspectAppContainerDacl(install_dir_);
  ASSERT_TRUE(before_dir.has_value());
  EXPECT_TRUE(before_dir->dacl_protected);
  EXPECT_FALSE(before_dir->has_allow_rx);
  EXPECT_FALSE(before_dir->has_inheritable_allow_rx);

  GrantInstallDirAppContainerAccessWorkItem item(install_dir_);
  ASSERT_TRUE(item.Do());

  std::optional<AppContainerDaclState> after_dir =
      InspectAppContainerDacl(install_dir_);
  ASSERT_TRUE(after_dir.has_value());
  EXPECT_TRUE(after_dir->dacl_protected);
  EXPECT_TRUE(after_dir->has_allow_rx);
  EXPECT_TRUE(after_dir->has_inheritable_allow_rx);
  EXPECT_EQ(after_dir->allow_mask, kExpectedRx);

  // Non-propagating write leaves pre-existing auto-inherited child untouched.
  std::optional<AppContainerDaclState> after_existing_child =
      InspectAppContainerDacl(existing_child);
  ASSERT_TRUE(after_existing_child.has_value());
  EXPECT_FALSE(after_existing_child->has_allow_rx);
  EXPECT_EQ(after_existing_child->allow_mask, 0u);

  // Newly deployed child inherits the exact RX ACE from `install_dir_`.
  base::FilePath new_child = install_dir_.Append(kTestBinary2);
  ASSERT_TRUE(base::CopyFile(source_dir_.Append(kTestBinary2), new_child));
  std::optional<AppContainerDaclState> after_new_child =
      InspectAppContainerDacl(new_child);
  ASSERT_TRUE(after_new_child.has_value());
  EXPECT_TRUE(after_new_child->has_allow_rx);
  EXPECT_EQ(after_new_child->allow_mask, kExpectedRx);
}

TEST_F(FileWorkItemsTest,
       GrantInstallDirAppContainerAccess_RollbackRestoresPreviousDacl) {
  ASSERT_TRUE(base::CreateDirectory(install_dir_));
  base::win::SecurityDescriptor protected_sd =
      CreateProtectedAdminAndCurrentUserSd();
  ASSERT_TRUE(
      protected_sd.WriteToFile(install_dir_, DACL_SECURITY_INFORMATION));

  GrantInstallDirAppContainerAccessWorkItem item(install_dir_);
  ASSERT_TRUE(item.Do());
  item.Rollback();

  std::optional<AppContainerDaclState> rolled_back_dir =
      InspectAppContainerDacl(install_dir_);
  ASSERT_TRUE(rolled_back_dir.has_value());
  EXPECT_TRUE(rolled_back_dir->dacl_protected);
  EXPECT_FALSE(rolled_back_dir->has_allow_rx);
  EXPECT_FALSE(rolled_back_dir->has_inheritable_allow_rx);
  EXPECT_EQ(rolled_back_dir->allow_mask, 0u);
}

TEST_F(FileWorkItemsTest, GrantInstallDirAppContainerAccess_ReplacesDenyAce) {
  constexpr ACCESS_MASK kExpectedRx = FILE_GENERIC_READ | FILE_GENERIC_EXECUTE;
  ASSERT_TRUE(base::CreateDirectory(install_dir_));
  base::win::SecurityDescriptor sd = CreateProtectedAdminAndCurrentUserSd();
  ASSERT_TRUE(sd.SetDaclEntry(base::win::WellKnownSid::kAllApplicationPackages,
                              base::win::SecurityAccessMode::kDeny,
                              FILE_ALL_ACCESS,
                              OBJECT_INHERIT_ACE | CONTAINER_INHERIT_ACE));
  ASSERT_TRUE(sd.WriteToFile(install_dir_, DACL_SECURITY_INFORMATION));

  std::optional<AppContainerDaclState> before =
      InspectAppContainerDacl(install_dir_);
  ASSERT_TRUE(before.has_value());
  EXPECT_TRUE(before->has_deny);

  GrantInstallDirAppContainerAccessWorkItem item(install_dir_);
  ASSERT_TRUE(item.Do());

  std::optional<AppContainerDaclState> after =
      InspectAppContainerDacl(install_dir_);
  ASSERT_TRUE(after.has_value());
  EXPECT_FALSE(after->has_deny);
  EXPECT_TRUE(after->has_allow_rx);
  EXPECT_TRUE(after->has_inheritable_allow_rx);
  EXPECT_EQ(after->allow_mask, kExpectedRx);
}

TEST_F(
    FileWorkItemsTest,
    GrantInstallDirAppContainerAccess_IsIdempotentAndRollbackPreservesPriorGrant) {
  constexpr ACCESS_MASK kExpectedRx = FILE_GENERIC_READ | FILE_GENERIC_EXECUTE;
  ASSERT_TRUE(base::CreateDirectory(install_dir_));
  base::win::SecurityDescriptor protected_sd =
      CreateProtectedAdminAndCurrentUserSd();
  ASSERT_TRUE(
      protected_sd.WriteToFile(install_dir_, DACL_SECURITY_INFORMATION));

  GrantInstallDirAppContainerAccessWorkItem first(install_dir_);
  ASSERT_TRUE(first.Do());

  GrantInstallDirAppContainerAccessWorkItem second(install_dir_);
  ASSERT_TRUE(second.Do());
  std::optional<AppContainerDaclState> after_second =
      InspectAppContainerDacl(install_dir_);
  ASSERT_TRUE(after_second.has_value());
  EXPECT_TRUE(after_second->has_allow_rx);
  EXPECT_TRUE(after_second->has_inheritable_allow_rx);
  EXPECT_EQ(after_second->allow_mask, kExpectedRx);

  // Rolling back the second run restores the prior granted DACL.
  second.Rollback();
  std::optional<AppContainerDaclState> after_rollback =
      InspectAppContainerDacl(install_dir_);
  ASSERT_TRUE(after_rollback.has_value());
  EXPECT_TRUE(after_rollback->has_allow_rx);
  EXPECT_TRUE(after_rollback->has_inheritable_allow_rx);
  EXPECT_EQ(after_rollback->allow_mask, kExpectedRx);
}

TEST_F(FileWorkItemsTest,
       GrantInstallDirAppContainerAccess_PreservesUnprotectedInheritance) {
  constexpr ACCESS_MASK kExpectedRx = FILE_GENERIC_READ | FILE_GENERIC_EXECUTE;
  // Create a protected parent without AppContainer access so `install_dir_`
  // starts with an unprotected, auto-inherited DACL and no AppContainer ACE.
  base::FilePath protected_parent =
      temp_dir_.GetPath().Append(L"protected_parent");
  ASSERT_TRUE(base::CreateDirectory(protected_parent));
  base::win::SecurityDescriptor parent_sd =
      CreateProtectedAdminAndCurrentUserSd();
  ASSERT_TRUE(
      parent_sd.WriteToFile(protected_parent, DACL_SECURITY_INFORMATION));

  base::FilePath unprotected_install = protected_parent.Append(L"install");
  ASSERT_TRUE(base::CreateDirectory(unprotected_install));

  std::optional<AppContainerDaclState> before =
      InspectAppContainerDacl(unprotected_install);
  ASSERT_TRUE(before.has_value());
  EXPECT_FALSE(before->dacl_protected);
  EXPECT_FALSE(before->has_allow_rx);

  GrantInstallDirAppContainerAccessWorkItem item(unprotected_install);
  ASSERT_TRUE(item.Do());

  std::optional<AppContainerDaclState> after =
      InspectAppContainerDacl(unprotected_install);
  ASSERT_TRUE(after.has_value());
  EXPECT_FALSE(after->dacl_protected);
  EXPECT_TRUE(after->has_allow_rx);
  EXPECT_TRUE(after->has_inheritable_allow_rx);
  EXPECT_EQ(after->allow_mask, kExpectedRx);

  base::FilePath new_child = unprotected_install.Append(kTestBinary1);
  ASSERT_TRUE(base::CopyFile(source_dir_.Append(kTestBinary1), new_child));
  std::optional<AppContainerDaclState> child_state =
      InspectAppContainerDacl(new_child);
  ASSERT_TRUE(child_state.has_value());
  EXPECT_TRUE(child_state->has_allow_rx);
  EXPECT_EQ(child_state->allow_mask, kExpectedRx);
}

TEST_F(FileWorkItemsTest, GrantInstallDirAppContainerAccess_RejectsMissingDir) {
  GrantInstallDirAppContainerAccessWorkItem missing_item(install_dir_);
  EXPECT_FALSE(missing_item.Do());
}

TEST_F(FileWorkItemsTest,
       GrantInstallDirAppContainerAccess_RejectsRegularFile) {
  ASSERT_TRUE(base::WriteFile(install_dir_, "not_a_directory"));
  base::win::SecurityDescriptor protected_sd =
      CreateProtectedAdminAndCurrentUserSd();
  ASSERT_TRUE(
      protected_sd.WriteToFile(install_dir_, DACL_SECURITY_INFORMATION));

  GrantInstallDirAppContainerAccessWorkItem item(install_dir_);
  EXPECT_FALSE(item.Do());

  std::optional<AppContainerDaclState> state =
      InspectAppContainerDacl(install_dir_);
  ASSERT_TRUE(state.has_value());
  EXPECT_FALSE(state->has_allow_rx);
}

TEST_F(FileWorkItemsTest,
       GrantInstallDirAppContainerAccess_RejectsReparsePoint) {
  base::ScopedTempDir target_dir;
  ASSERT_TRUE(target_dir.CreateUniqueTempDir());
  base::win::SecurityDescriptor protected_sd =
      CreateProtectedAdminAndCurrentUserSd();
  ASSERT_TRUE(protected_sd.WriteToFile(target_dir.GetPath(),
                                       DACL_SECURITY_INFORMATION));

  base::FilePath junction_dir = temp_dir_.GetPath().Append(L"junction_install");
  ASSERT_TRUE(base::CreateDirectory(junction_dir));
  std::optional<base::test::FilePathReparsePoint> reparse_point =
      base::test::FilePathReparsePoint::Create(junction_dir,
                                               target_dir.GetPath());
  ASSERT_TRUE(reparse_point.has_value());

  GrantInstallDirAppContainerAccessWorkItem junction_item(junction_dir);
  EXPECT_FALSE(junction_item.Do());

  // Target directory must not have been modified through the junction.
  std::optional<AppContainerDaclState> target_state =
      InspectAppContainerDacl(target_dir.GetPath());
  ASSERT_TRUE(target_state.has_value());
  EXPECT_FALSE(target_state->has_allow_rx);
}

TEST_F(FileWorkItemsTest, GrantInstallDirAppContainerAccess_RejectsNullDacl) {
  ASSERT_TRUE(base::CreateDirectory(install_dir_));
  std::wstring path_str = install_dir_.value();
  ASSERT_EQ(::SetNamedSecurityInfoW(
                path_str.data(), SE_FILE_OBJECT,
                DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
                /*psidOwner=*/nullptr, /*psidGroup=*/nullptr, /*pDacl=*/nullptr,
                /*pSacl=*/nullptr),
            static_cast<DWORD>(ERROR_SUCCESS));

  std::optional<base::win::SecurityDescriptor> before =
      base::win::SecurityDescriptor::FromFile(install_dir_,
                                              DACL_SECURITY_INFORMATION);
  ASSERT_TRUE(before.has_value());
  ASSERT_TRUE(before->dacl().has_value());
  ASSERT_TRUE(before->dacl()->is_null());

  GrantInstallDirAppContainerAccessWorkItem item(install_dir_);
  EXPECT_FALSE(item.Do());

  // NULL DACL must remain untouched rather than being replaced with an ACL
  // containing only the AppContainer ACE.
  std::optional<base::win::SecurityDescriptor> after =
      base::win::SecurityDescriptor::FromFile(install_dir_,
                                              DACL_SECURITY_INFORMATION);
  ASSERT_TRUE(after.has_value());
  ASSERT_TRUE(after->dacl().has_value());
  EXPECT_TRUE(after->dacl()->is_null());
}

}  // namespace remoting::installer
