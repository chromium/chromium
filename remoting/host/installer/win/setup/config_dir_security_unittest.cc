// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/installer/win/setup/config_dir_security.h"

#include <windows.h>

#include <aclapi.h>

#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <vector>

#include "base/base_paths_win.h"
#include "base/containers/adapters.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback_helpers.h"
#include "base/process/process_info.h"
#include "base/strings/string_util.h"
#include "base/test/bind.h"
#include "base/test/file_path_reparse_point_win.h"
#include "base/test/scoped_path_override.h"
#include "base/win/access_token.h"
#include "base/win/scoped_handle.h"
#include "base/win/scoped_localalloc.h"
#include "base/win/security_descriptor.h"
#include "remoting/host/installer/win/setup/secure_delete.h"
#include "remoting/host/win/file_security_util.h"
#include "remoting/host/win/security_descriptor.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace remoting::installer {

namespace {

constexpr DWORD kShareAll =
    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;

// A directory owned by `BA` whose DACL only grants `SY` and `BA` access.
constexpr char kAdminOwnedDirSddl[] =
    "O:BAG:BAD:P(A;OICI;GA;;;SY)(A;OICI;GA;;;BA)";

// A directory owned by `BA` whose DACL is too permissive: Everyone has full
// control of the directory itself. Only the `SY` and `BA` ACEs are inherited
// by children, so files created in it do not get permissive ACEs.
constexpr char kAdminOwnedPermissiveDirSddl[] =
    "O:BAG:BAD:P(A;OICI;GA;;;SY)(A;OICI;GA;;;BA)(A;;GA;;;WD)";

PSID GetCurrentProcessUserSid(std::vector<uint8_t>* storage) {
  DWORD len = 0;
  ::GetTokenInformation(::GetCurrentProcessToken(), TokenUser, nullptr, 0,
                        &len);
  if (len == 0) {
    return nullptr;
  }
  storage->resize(len);
  auto* token_user = reinterpret_cast<PTOKEN_USER>(storage->data());
  if (!::GetTokenInformation(::GetCurrentProcessToken(), TokenUser, token_user,
                             len, &len)) {
    return nullptr;
  }
  return token_user->User.Sid;
}

bool IsTrustedPrincipal(PSID sid) {
  return ::IsWellKnownSid(sid, WinLocalSystemSid) ||
         ::IsWellKnownSid(sid, WinBuiltinAdministratorsSid);
}

// Creates the directory `path` with the security descriptor `sddl`. Tests use
// this instead of relying on the default owner of a new directory, so that a
// pre-existing directory is deterministically trusted (owned by `BA`).
void CreateDirectoryWithSddl(const base::FilePath& path,
                             const std::string& sddl) {
  ScopedSd sd = ConvertSddlToSd(sddl);
  ASSERT_TRUE(sd);
  SECURITY_ATTRIBUTES sa = {sizeof(sa), sd.get(), FALSE};
  ASSERT_TRUE(::CreateDirectoryW(path.value().c_str(), &sa));
}

// Creates the empty file `path` with the security descriptor `sddl`.
void CreateFileWithSddl(const base::FilePath& path, const std::string& sddl) {
  ScopedSd sd = ConvertSddlToSd(sddl);
  ASSERT_TRUE(sd);
  SECURITY_ATTRIBUTES sa = {sizeof(sa), sd.get(), FALSE};
  base::win::ScopedHandle h(::CreateFileW(path.value().c_str(), GENERIC_WRITE,
                                          0, &sa, CREATE_NEW,
                                          FILE_ATTRIBUTE_NORMAL, nullptr));
  ASSERT_TRUE(h.is_valid());
}

void SetOwner(const base::FilePath& path, PSID owner) {
  ASSERT_EQ(::SetNamedSecurityInfoW(const_cast<wchar_t*>(path.value().c_str()),
                                    SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION,
                                    owner, /*psidGroup=*/nullptr,
                                    /*pDacl=*/nullptr, /*pSacl=*/nullptr),
            static_cast<DWORD>(ERROR_SUCCESS));
}

// Opens the directory `path` with only `DELETE` access (sharing everything),
// like a handle that could later be used to rename the directory.
base::win::ScopedHandle OpenDirectoryWithDeleteAccess(
    const base::FilePath& path) {
  return base::win::ScopedHandle(
      ::CreateFileW(path.value().c_str(), DELETE, kShareAll, nullptr,
                    OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
}

std::optional<std::wstring> GetOwnerAndDaclSddl(const base::FilePath& path) {
  constexpr SECURITY_INFORMATION kOwnerAndDacl =
      OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION;
  std::optional<base::win::SecurityDescriptor> sd =
      base::win::SecurityDescriptor::FromFile(path, kOwnerAndDacl);
  if (!sd.has_value()) {
    return std::nullopt;
  }
  return sd->ToSddl(kOwnerAndDacl);
}

// Returns the bitwise OR of mapped access masks across all non-inherit-only
// `ACCESS_ALLOWED_ACE` entries for `sid_type` in `path`'s DACL (0 if none), or
// `std::nullopt` if the DACL could not be read.
std::optional<ACCESS_MASK> GetDirectAllowMaskForWellKnownSid(
    const base::FilePath& path,
    WELL_KNOWN_SID_TYPE sid_type) {
  PACL dacl = nullptr;
  PSECURITY_DESCRIPTOR raw_sd = nullptr;
  if (::GetNamedSecurityInfoW(
          path.value().c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
          /*ppsidOwner=*/nullptr, /*ppsidGroup=*/nullptr, &dacl,
          /*ppSacl=*/nullptr, &raw_sd) != ERROR_SUCCESS ||
      !dacl) {
    return std::nullopt;
  }
  base::win::ScopedLocalAlloc scoped_sd = base::win::TakeLocalAlloc(raw_sd);

  ACL_SIZE_INFORMATION acl_info = {};
  if (!::GetAclInformation(dacl, &acl_info, sizeof(acl_info),
                           AclSizeInformation)) {
    return std::nullopt;
  }

  constexpr GENERIC_MAPPING kFileGenericMapping = {
      FILE_GENERIC_READ, FILE_GENERIC_WRITE, FILE_GENERIC_EXECUTE,
      FILE_ALL_ACCESS};
  ACCESS_MASK granted_mask = 0;
  for (DWORD i = 0; i < acl_info.AceCount; ++i) {
    void* raw_ace = nullptr;
    if (!::GetAce(dacl, i, &raw_ace)) {
      return std::nullopt;
    }
    const auto* header = static_cast<const ACE_HEADER*>(raw_ace);
    if (header->AceType != ACCESS_ALLOWED_ACE_TYPE ||
        (header->AceFlags & INHERIT_ONLY_ACE) != 0) {
      continue;
    }
    const auto* allow_ace = static_cast<const ACCESS_ALLOWED_ACE*>(raw_ace);
    PSID sid =
        const_cast<SID*>(reinterpret_cast<const SID*>(&allow_ace->SidStart));
    if (::IsWellKnownSid(sid, sid_type)) {
      ACCESS_MASK mask = allow_ace->Mask;
      GENERIC_MAPPING mapping = kFileGenericMapping;
      ::MapGenericMask(&mask, &mapping);
      granted_mask |= mask;
    }
  }
  return granted_mask;
}

std::optional<bool> IsPrivilegeEnabledOnProcess(const wchar_t* privilege_name) {
  std::optional<base::win::AccessToken> token =
      base::win::AccessToken::FromCurrentProcess();
  if (!token.has_value()) {
    return std::nullopt;
  }
  for (const base::win::AccessToken::Privilege& privilege :
       token->Privileges()) {
    if (privilege.GetName() == privilege_name) {
      return privilege.IsEnabled();
    }
  }
  return false;
}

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

}  // namespace

class ConfigDirSecurityTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    // `SecureConfigDirectory()` only accepts directories below
    // `%ProgramData%`, so redirect it to the temporary directory.
    program_data_override_.emplace(base::DIR_COMMON_APP_DATA,
                                   temp_dir_.GetPath(), /*is_absolute=*/true,
                                   /*create=*/false);
  }

  base::ScopedTempDir temp_dir_;
  std::optional<base::ScopedPathOverride> program_data_override_;
};

// Note: Windows CQ bots (`win-rel`) execute Swarming tasks with UAC disabled
// (`EnableLUA=0`), so `base::IsCurrentProcessElevated()` is true on CQ.
TEST_F(ConfigDirSecurityTest,
       CreatesWithProtectedDaclAndNonInheritableUsersTraverse) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  base::FilePath config_dir = temp_dir_.GetPath().Append(L"config");
  std::vector<base::FilePath> created_dirs;
  ASSERT_TRUE(SecureConfigDirectory(config_dir, &created_dirs));
  EXPECT_TRUE(base::DirectoryExists(config_dir));
  ASSERT_EQ(created_dirs.size(), 1u);
  EXPECT_EQ(created_dirs[0], config_dir);
  ASSERT_NO_FATAL_FAILURE(ExpectAdminOwnedAndProtectedDacl(config_dir));

  std::optional<ACCESS_MASK> dir_bu_mask =
      GetDirectAllowMaskForWellKnownSid(config_dir, WinBuiltinUsersSid);
  ASSERT_TRUE(dir_bu_mask.has_value());
  EXPECT_EQ(*dir_bu_mask, static_cast<ACCESS_MASK>(FILE_TRAVERSE));

  base::FilePath child_file = config_dir.Append(L"probe.json");
  ASSERT_TRUE(base::WriteFile(child_file, "{}"));
  std::optional<ACCESS_MASK> child_bu_mask =
      GetDirectAllowMaskForWellKnownSid(child_file, WinBuiltinUsersSid);
  ASSERT_TRUE(child_bu_mask.has_value());
  EXPECT_EQ(*child_bu_mask, ACCESS_MASK{0});
}

TEST_F(ConfigDirSecurityTest, RejectsDirectoryOutsideProgramData) {
  base::ScopedTempDir other_dir;
  ASSERT_TRUE(other_dir.CreateUniqueTempDir());

  base::FilePath config_dir = other_dir.GetPath().Append(L"config");
  EXPECT_FALSE(SecureConfigDirectory(config_dir));
  EXPECT_FALSE(base::PathExists(config_dir));

  // `%ProgramData%` itself and paths that escape it are rejected as well.
  EXPECT_FALSE(SecureConfigDirectory(temp_dir_.GetPath()));
  EXPECT_FALSE(SecureConfigDirectory(
      temp_dir_.GetPath().Append(L"..").Append(L"escaped_config")));
  EXPECT_FALSE(base::PathExists(
      temp_dir_.GetPath().DirName().Append(L"escaped_config")));
}

TEST_F(ConfigDirSecurityTest, AcceptsProgramDataPathWithDifferentCase) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  // At least one of these spells `%ProgramData%` differently from
  // `DIR_COMMON_APP_DATA` (unless the path has no ASCII letters at all).
  const base::FilePath upper_root(
      base::ToUpperASCII(temp_dir_.GetPath().value()));
  const base::FilePath lower_root(
      base::ToLowerASCII(temp_dir_.GetPath().value()));

  ASSERT_TRUE(SecureConfigDirectory(upper_root.Append(L"config_upper")));
  ASSERT_NO_FATAL_FAILURE(ExpectAdminOwnedAndProtectedDacl(
      temp_dir_.GetPath().Append(L"config_upper")));

  ASSERT_TRUE(SecureConfigDirectory(lower_root.Append(L"config_lower")));
  ASSERT_NO_FATAL_FAILURE(ExpectAdminOwnedAndProtectedDacl(
      temp_dir_.GetPath().Append(L"config_lower")));
}

TEST_F(ConfigDirSecurityTest, ResetsPreCreatedAclAndPurgesAdminUserOwnedFiles) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  base::FilePath config_dir = temp_dir_.GetPath().Append(L"precreated_config");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(config_dir, kAdminOwnedPermissiveDirSddl));

  std::vector<uint8_t> token_user_buf;
  PSID current_user_sid = GetCurrentProcessUserSid(&token_user_buf);
  ASSERT_NE(current_user_sid, nullptr);

  // Create a file with a strict admin/system DACL whose Owner is an individual
  // admin user SID (`current_user_sid`) rather than `BA` or `SY`.
  base::FilePath admin_user_owned_file = config_dir.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(
      CreateFileWithSddl(admin_user_owned_file, "D:P(A;;GA;;;BA)(A;;GA;;;SY)"));
  if (!IsTrustedPrincipal(current_user_sid)) {
    ASSERT_NO_FATAL_FAILURE(SetOwner(admin_user_owned_file, current_user_sid));
  }

  // A `BA`-owned file whose unprotected (`!SE_DACL_PROTECTED`) DACL only
  // grants `SY`/`BA` access must be left untouched: applying the directory's
  // security descriptor must not propagate ACEs onto it, and it must not be
  // rewritten with the default `host_unprivileged.json` DACL.
  base::FilePath trusted_file = config_dir.Append(L"host_unprivileged.json");
  ASSERT_NO_FATAL_FAILURE(
      CreateFileWithSddl(trusted_file, "O:BAG:BAD:(A;;GA;;;BA)(A;;GA;;;SY)"));
  std::optional<std::wstring> trusted_sddl_before =
      GetOwnerAndDaclSddl(trusted_file);
  ASSERT_TRUE(trusted_sddl_before.has_value());

  std::vector<base::FilePath> created_dirs;
  ASSERT_TRUE(SecureConfigDirectory(config_dir, &created_dirs));
  EXPECT_TRUE(created_dirs.empty());

  // The permissive ACE on the directory is gone.
  ASSERT_NO_FATAL_FAILURE(ExpectAdminOwnedAndProtectedDacl(config_dir));
  std::optional<ACCESS_MASK> dir_everyone_mask =
      GetDirectAllowMaskForWellKnownSid(config_dir, WinWorldSid);
  ASSERT_TRUE(dir_everyone_mask.has_value());
  EXPECT_EQ(*dir_everyone_mask, ACCESS_MASK{0});

  if (!IsTrustedPrincipal(current_user_sid)) {
    EXPECT_FALSE(base::PathExists(admin_user_owned_file));
  }
  EXPECT_TRUE(base::PathExists(trusted_file));
  EXPECT_EQ(GetOwnerAndDaclSddl(trusted_file), trusted_sddl_before);
  std::optional<ACCESS_MASK> trusted_bu_mask =
      GetDirectAllowMaskForWellKnownSid(trusted_file, WinBuiltinUsersSid);
  ASSERT_TRUE(trusted_bu_mask.has_value());
  EXPECT_EQ(*trusted_bu_mask, ACCESS_MASK{0});
}

TEST_F(ConfigDirSecurityTest, ReclaimsOwnershipWhenDeniedAdminAccess) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token and backup/restore privileges.";
  }

  std::vector<uint8_t> token_user_buf;
  PSID current_user_sid = GetCurrentProcessUserSid(&token_user_buf);
  ASSERT_NE(current_user_sid, nullptr);
  if (IsTrustedPrincipal(current_user_sid)) {
    GTEST_SKIP() << "Requires non-BA/SY TokenUser to simulate untrusted owner.";
  }

  const std::optional<bool> take_ownership_before =
      IsPrivilegeEnabledOnProcess(SE_TAKE_OWNERSHIP_NAME);
  const std::optional<bool> backup_before =
      IsPrivilegeEnabledOnProcess(SE_BACKUP_NAME);
  const std::optional<bool> restore_before =
      IsPrivilegeEnabledOnProcess(SE_RESTORE_NAME);
  ASSERT_TRUE(take_ownership_before.has_value());
  ASSERT_TRUE(backup_before.has_value());
  ASSERT_TRUE(restore_before.has_value());

  base::FilePath config_dir = temp_dir_.GetPath().Append(L"denied_config");
  ASSERT_TRUE(base::CreateDirectory(config_dir));

  std::optional<base::win::SecurityDescriptor> admin_only_sd =
      base::win::SecurityDescriptor::FromSddl(kAdminOnlyProtectedSddl);
  ASSERT_TRUE(admin_only_sd.has_value());
  base::win::ScopedHandle temp_root_handle(::CreateFileW(
      temp_dir_.GetPath().value().c_str(), FILE_READ_ATTRIBUTES, kShareAll,
      nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
  ASSERT_TRUE(temp_root_handle.is_valid());
  std::optional<base::FilePath> canonical_temp =
      GetCanonicalPath(temp_root_handle.Get());
  ASSERT_TRUE(canonical_temp.has_value());
  temp_root_handle.Close();
  // Best-effort cleanup so an early assertion failure does not leave an
  // undeletable read-only/access-denied tree behind in `%TEMP%`.
  base::ScopedClosureRunner cleanup_denied(base::BindLambdaForTesting([&] {
    DeleteUntrustedEntrySafely(
        config_dir, canonical_temp->Append(L"denied_config"), *admin_only_sd);
  }));

  base::FilePath denied_file = config_dir.Append(L"planted.json");
  ASSERT_TRUE(base::WriteFile(denied_file, "planted"));
  ASSERT_TRUE(
      ::SetFileAttributesW(denied_file.value().c_str(),
                           FILE_ATTRIBUTE_NORMAL | FILE_ATTRIBUTE_READONLY));

  base::FilePath denied_subdir = config_dir.Append(L"planted_subdir");
  ASSERT_TRUE(base::CreateDirectory(denied_subdir));
  base::FilePath nested_file = denied_subdir.Append(L"nested.txt");
  ASSERT_TRUE(base::WriteFile(nested_file, "nested"));
  ASSERT_TRUE(
      ::SetFileAttributesW(nested_file.value().c_str(),
                           FILE_ATTRIBUTE_NORMAL | FILE_ATTRIBUTE_READONLY));

  ScopedSd deny_ba_sd = ConvertSddlToSd("D:P(D;;GA;;;BA)");
  ASSERT_TRUE(deny_ba_sd);
  PACL deny_dacl = nullptr;
  BOOL dacl_present = FALSE;
  BOOL dacl_defaulted = FALSE;
  ASSERT_TRUE(::GetSecurityDescriptorDacl(deny_ba_sd.get(), &dacl_present,
                                          &deny_dacl, &dacl_defaulted));

  for (const base::FilePath& p : {denied_file, denied_subdir, config_dir}) {
    ASSERT_EQ(::SetNamedSecurityInfoW(
                  const_cast<wchar_t*>(p.value().c_str()), SE_FILE_OBJECT,
                  OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION |
                      PROTECTED_DACL_SECURITY_INFORMATION,
                  current_user_sid, /*psidGroup=*/nullptr, deny_dacl,
                  /*pSacl=*/nullptr),
              static_cast<DWORD>(ERROR_SUCCESS));
  }

  ASSERT_TRUE(SecureConfigDirectory(config_dir));

  ASSERT_NO_FATAL_FAILURE(ExpectAdminOwnedAndProtectedDacl(config_dir));
  EXPECT_FALSE(base::PathExists(denied_file));
  EXPECT_FALSE(base::PathExists(denied_subdir));
  const bool has_thread_token =
      base::win::AccessToken::FromCurrentThread().has_value();
  const DWORD thread_token_error = ::GetLastError();
  EXPECT_FALSE(has_thread_token);
  EXPECT_EQ(thread_token_error, static_cast<DWORD>(ERROR_NO_TOKEN));
  EXPECT_EQ(IsPrivilegeEnabledOnProcess(SE_TAKE_OWNERSHIP_NAME),
            take_ownership_before);
  EXPECT_EQ(IsPrivilegeEnabledOnProcess(SE_BACKUP_NAME), backup_before);
  EXPECT_EQ(IsPrivilegeEnabledOnProcess(SE_RESTORE_NAME), restore_before);
}

TEST_F(ConfigDirSecurityTest, KeepsTrustedFilesInConfigDirWithUntrustedOwner) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  std::vector<uint8_t> token_user_buf;
  PSID current_user_sid = GetCurrentProcessUserSid(&token_user_buf);
  ASSERT_NE(current_user_sid, nullptr);
  if (IsTrustedPrincipal(current_user_sid)) {
    GTEST_SKIP() << "Requires non-BA/SY TokenUser to simulate untrusted owner.";
  }

  // A configuration directory owned by an untrusted user that holds a
  // `BA`-owned config file: the directory is hardened while the trusted file
  // is preserved.
  base::FilePath config_dir =
      temp_dir_.GetPath().Append(L"untrusted_owner_config");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(config_dir, kAdminOwnedPermissiveDirSddl));
  base::FilePath admin_owned_file = config_dir.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(CreateFileWithSddl(
      admin_owned_file, "O:BAG:BAD:P(A;;GA;;;BA)(A;;GA;;;SY)"));
  ASSERT_TRUE(base::WriteFile(admin_owned_file, "trusted-data"));
  ASSERT_NO_FATAL_FAILURE(SetOwner(config_dir, current_user_sid));
  std::optional<std::wstring> file_sddl_before =
      GetOwnerAndDaclSddl(admin_owned_file);
  ASSERT_TRUE(file_sddl_before.has_value());

  std::vector<base::FilePath> created_dirs;
  ASSERT_TRUE(SecureConfigDirectory(config_dir, &created_dirs));

  EXPECT_TRUE(created_dirs.empty());
  ASSERT_NO_FATAL_FAILURE(ExpectAdminOwnedAndProtectedDacl(config_dir));
  std::optional<ACCESS_MASK> dir_everyone_mask =
      GetDirectAllowMaskForWellKnownSid(config_dir, WinWorldSid);
  ASSERT_TRUE(dir_everyone_mask.has_value());
  EXPECT_EQ(*dir_everyone_mask, ACCESS_MASK{0});

  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(admin_owned_file, &contents));
  EXPECT_EQ(contents, "trusted-data");
  EXPECT_EQ(GetOwnerAndDaclSddl(admin_owned_file), file_sddl_before);
}

TEST_F(ConfigDirSecurityTest,
       HardensVendorAncestorAndSupportsRelocatedProgramData) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  std::vector<uint8_t> token_user_buf;
  PSID current_user_sid = GetCurrentProcessUserSid(&token_user_buf);
  ASSERT_NE(current_user_sid, nullptr);

  // Case A: `%ProgramData%\Google` was pre-created with permissive ACLs and an
  // untrusted owner.
  base::FilePath fake_program_data =
      temp_dir_.GetPath().Append(L"fake_program_data");
  ASSERT_TRUE(base::CreateDirectory(fake_program_data));
  {
    base::ScopedPathOverride program_data_override(
        base::DIR_COMMON_APP_DATA, fake_program_data, /*is_absolute=*/true,
        /*create=*/false);

    base::FilePath vendor_dir = fake_program_data.Append(L"Google");
    ASSERT_NO_FATAL_FAILURE(
        CreateDirectoryWithSddl(vendor_dir, "D:P(A;;FA;;;WD)"));
    if (!IsTrustedPrincipal(current_user_sid)) {
      ASSERT_NO_FATAL_FAILURE(SetOwner(vendor_dir, current_user_sid));
    }

    base::FilePath crd_config_dir = vendor_dir.Append(L"Chrome Remote Desktop");
    std::vector<base::FilePath> created_dirs;
    ASSERT_TRUE(SecureConfigDirectory(crd_config_dir, &created_dirs));
    ASSERT_EQ(created_dirs.size(), 1u);
    EXPECT_EQ(created_dirs[0], crd_config_dir);

    ASSERT_NO_FATAL_FAILURE(ExpectAdminOwnedAndProtectedDacl(vendor_dir));
    ASSERT_NO_FATAL_FAILURE(ExpectAdminOwnedAndProtectedDacl(crd_config_dir));

    // The shared vendor directory stays readable by Users (unlike the
    // configuration directory), but Everyone no longer has full control.
    constexpr ACCESS_MASK kReadExecuteMask =
        FILE_GENERIC_READ | FILE_GENERIC_EXECUTE;
    std::optional<ACCESS_MASK> vendor_bu_mask =
        GetDirectAllowMaskForWellKnownSid(vendor_dir, WinBuiltinUsersSid);
    ASSERT_TRUE(vendor_bu_mask.has_value());
    EXPECT_EQ(*vendor_bu_mask, kReadExecuteMask);
    std::optional<ACCESS_MASK> vendor_everyone_mask =
        GetDirectAllowMaskForWellKnownSid(vendor_dir, WinWorldSid);
    ASSERT_TRUE(vendor_everyone_mask.has_value());
    EXPECT_EQ(*vendor_everyone_mask, ACCESS_MASK{0});

    // Files that other products create in the vendor directory inherit read
    // access for Users.
    base::FilePath other_product_file = vendor_dir.Append(L"other_product.txt");
    ASSERT_TRUE(base::WriteFile(other_product_file, "data"));
    std::optional<ACCESS_MASK> other_file_bu_mask =
        GetDirectAllowMaskForWellKnownSid(other_product_file,
                                          WinBuiltinUsersSid);
    ASSERT_TRUE(other_file_bu_mask.has_value());
    EXPECT_EQ(*other_file_bu_mask, kReadExecuteMask);
  }

  // Case B: `%ProgramData%` itself is a junction relocating to another path.
  base::FilePath real_program_data =
      temp_dir_.GetPath().Append(L"real_program_data");
  ASSERT_TRUE(base::CreateDirectory(real_program_data));
  base::FilePath relocated_program_data =
      temp_dir_.GetPath().Append(L"relocated_program_data");
  ASSERT_TRUE(base::CreateDirectory(relocated_program_data));
  std::optional<base::test::FilePathReparsePoint> program_data_junction =
      base::test::FilePathReparsePoint::Create(relocated_program_data,
                                               real_program_data);
  ASSERT_TRUE(program_data_junction.has_value());

  {
    base::ScopedPathOverride relocated_override(
        base::DIR_COMMON_APP_DATA, relocated_program_data,
        /*is_absolute=*/true, /*create=*/false);

    base::FilePath relocated_crd =
        relocated_program_data.Append(L"Google").Append(
            L"Chrome Remote Desktop");
    std::vector<base::FilePath> created_dirs;
    ASSERT_TRUE(SecureConfigDirectory(relocated_crd, &created_dirs));
    ASSERT_EQ(created_dirs.size(), 2u);

    ASSERT_NO_FATAL_FAILURE(
        ExpectAdminOwnedAndProtectedDacl(real_program_data.Append(L"Google")));
    ASSERT_NO_FATAL_FAILURE(ExpectAdminOwnedAndProtectedDacl(
        real_program_data.Append(L"Google").Append(L"Chrome Remote Desktop")));

    // The vendor directory created by setup is readable by Users as well.
    std::optional<ACCESS_MASK> vendor_bu_mask =
        GetDirectAllowMaskForWellKnownSid(real_program_data.Append(L"Google"),
                                          WinBuiltinUsersSid);
    ASSERT_TRUE(vendor_bu_mask.has_value());
    EXPECT_EQ(*vendor_bu_mask, static_cast<ACCESS_MASK>(FILE_GENERIC_READ |
                                                        FILE_GENERIC_EXECUTE));

    for (const auto& dir : base::Reversed(created_dirs)) {
      EXPECT_TRUE(::RemoveDirectoryW(dir.value().c_str()));
    }
    EXPECT_FALSE(base::DirectoryExists(real_program_data.Append(L"Google")));
  }
}

TEST_F(ConfigDirSecurityTest,
       PreservesTrustedVendorAncestorWithProgramDataPermissions) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  // Standard `%ProgramData%` permissions on an admin-owned vendor directory:
  // `SY` and `BA` full control, inherit-only `CREATOR OWNER` full control,
  // `Users` read/execute, and `Users` container-inherit create-files /
  // create-folders / write-EA / write-attributes (`0x116`, with no delete,
  // delete-child, `WRITE_DAC`, or `WRITE_OWNER`).
  constexpr char kProgramDataVendorSddl[] =
      "O:BAG:BAD:P(A;OICI;GA;;;SY)(A;OICI;GA;;;BA)(A;OICIIO;GA;;;CO)"
      "(A;OICI;GRGX;;;BU)(A;CI;0x116;;;BU)";

  base::FilePath vendor_dir = temp_dir_.GetPath().Append(L"Google");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(vendor_dir, kProgramDataVendorSddl));
  // Keep a sibling product directory in `vendor_dir` to match a shared
  // `%ProgramData%\Google` directory.
  ASSERT_TRUE(base::CreateDirectory(vendor_dir.Append(L"OtherProduct")));
  std::optional<std::wstring> vendor_sddl_before =
      GetOwnerAndDaclSddl(vendor_dir);
  ASSERT_TRUE(vendor_sddl_before.has_value());

  base::FilePath crd_config_dir = vendor_dir.Append(L"Chrome Remote Desktop");
  std::vector<base::FilePath> created_dirs;
  ASSERT_TRUE(SecureConfigDirectory(crd_config_dir, &created_dirs));
  ASSERT_EQ(created_dirs.size(), 1u);
  EXPECT_EQ(created_dirs[0], crd_config_dir);

  EXPECT_EQ(GetOwnerAndDaclSddl(vendor_dir), vendor_sddl_before);
  ASSERT_NO_FATAL_FAILURE(ExpectAdminOwnedAndProtectedDacl(crd_config_dir));
  std::optional<ACCESS_MASK> config_dir_bu_mask =
      GetDirectAllowMaskForWellKnownSid(crd_config_dir, WinBuiltinUsersSid);
  ASSERT_TRUE(config_dir_bu_mask.has_value());
  EXPECT_EQ(*config_dir_bu_mask, static_cast<ACCESS_MASK>(FILE_TRAVERSE));
}

TEST_F(ConfigDirSecurityTest, FailsWhenDirectoryHeldOpenWithDeleteAccess) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  base::FilePath vendor_dir = temp_dir_.GetPath().Append(L"Google");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(vendor_dir, kAdminOwnedDirSddl));
  base::FilePath config_dir = vendor_dir.Append(L"Chrome Remote Desktop");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(config_dir, kAdminOwnedDirSddl));

  // A handle with delete access that was opened before setup could be used to
  // rename the directory after it has been hardened, so setup fails closed.
  {
    base::win::ScopedHandle delete_handle =
        OpenDirectoryWithDeleteAccess(config_dir);
    ASSERT_TRUE(delete_handle.is_valid());
    EXPECT_FALSE(SecureConfigDirectory(config_dir));
  }
  {
    base::win::ScopedHandle delete_handle =
        OpenDirectoryWithDeleteAccess(vendor_dir);
    ASSERT_TRUE(delete_handle.is_valid());
    EXPECT_FALSE(SecureConfigDirectory(config_dir));
  }

  // Positive control: the same directories are accepted once the handles are
  // closed.
  EXPECT_TRUE(SecureConfigDirectory(config_dir));
}

TEST_F(ConfigDirSecurityTest, FailsWhenConfigDirIsReparsePoint) {
  base::ScopedTempDir target_dir;
  ASSERT_TRUE(target_dir.CreateUniqueTempDir());

  base::FilePath junction_dir = temp_dir_.GetPath().Append(L"junction_config");
  ASSERT_TRUE(base::CreateDirectory(junction_dir));
  std::optional<base::test::FilePathReparsePoint> reparse_point =
      base::test::FilePathReparsePoint::Create(junction_dir,
                                               target_dir.GetPath());
  ASSERT_TRUE(reparse_point.has_value());

  EXPECT_FALSE(SecureConfigDirectory(junction_dir));
}

TEST_F(ConfigDirSecurityTest, FailsWhenIntermediateDirIsReparsePoint) {
  base::ScopedTempDir target_dir;
  ASSERT_TRUE(target_dir.CreateUniqueTempDir());

  // `%ProgramData%\Google` is a junction to a directory outside
  // `%ProgramData%`.
  base::FilePath vendor_dir = temp_dir_.GetPath().Append(L"Google");
  ASSERT_TRUE(base::CreateDirectory(vendor_dir));
  std::optional<base::test::FilePathReparsePoint> reparse_point =
      base::test::FilePathReparsePoint::Create(vendor_dir,
                                               target_dir.GetPath());
  ASSERT_TRUE(reparse_point.has_value());

  EXPECT_FALSE(
      SecureConfigDirectory(vendor_dir.Append(L"Chrome Remote Desktop")));
  EXPECT_FALSE(
      base::PathExists(target_dir.GetPath().Append(L"Chrome Remote Desktop")));
}

}  // namespace remoting::installer
