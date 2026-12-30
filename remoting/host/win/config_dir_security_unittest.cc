// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/win/config_dir_security.h"

#include <windows.h>

#include <aclapi.h>
#include <stdint.h>

#include <initializer_list>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "base/base_paths_win.h"
#include "base/files/file.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback_helpers.h"
#include "base/process/process_info.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/file_path_reparse_point_win.h"
#include "base/test/scoped_path_override.h"
#include "base/test/test_reg_util_win.h"
#include "base/win/access_token.h"
#include "base/win/scoped_handle.h"
#include "base/win/scoped_localalloc.h"
#include "base/win/security_descriptor.h"
#include "remoting/host/win/file_security_util.h"
#include "remoting/host/win/secure_delete.h"
#include "remoting/host/win/security_descriptor.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace remoting {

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

// Opens the directory `path` with only attribute access (sharing everything).
// Such a handle does not take part in share-mode checks, so it can be opened
// before the directory is hardened and stays usable afterwards, like a handle
// an untrusted user opened on a directory they pre-created.
base::win::ScopedHandle OpenDirectoryWithAttributeAccess(
    const base::FilePath& path) {
  return base::win::ScopedHandle(::CreateFileW(
      path.value().c_str(), FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES,
      kShareAll, nullptr, OPEN_EXISTING,
      FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
}

// Opens the directory `path` with `WRITE_DAC | FILE_READ_ATTRIBUTES` (sharing
// everything). Like an attribute-only handle, this does not take part in
// share-mode checks and is not revoked by rewriting the directory's DACL.
base::win::ScopedHandle OpenDirectoryWithWriteDacAccess(
    const base::FilePath& path) {
  return base::win::ScopedHandle(::CreateFileW(
      path.value().c_str(), WRITE_DAC | FILE_READ_ATTRIBUTES, kShareAll,
      nullptr, OPEN_EXISTING,
      FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
}

// Returns the file ID of the object open as `handle`. It identifies the
// directory object itself, so it tells a directory that was hardened in place
// from one that was deleted and recreated at the same path.
std::optional<uint64_t> GetFileId(HANDLE handle) {
  BY_HANDLE_FILE_INFORMATION info = {};
  if (!::GetFileInformationByHandle(handle, &info)) {
    return std::nullopt;
  }
  return (uint64_t{info.nFileIndexHigh} << 32) | info.nFileIndexLow;
}

std::optional<uint64_t> GetDirectoryFileId(const base::FilePath& path) {
  base::win::ScopedHandle handle = OpenDirectoryWithAttributeAccess(path);
  if (!handle.is_valid()) {
    return std::nullopt;
  }
  return GetFileId(handle.Get());
}

size_t CountSiblingDirsWithSuffix(const base::FilePath& parent_dir,
                                  std::wstring_view target_base_name,
                                  std::wstring_view suffix) {
  const std::wstring prefix =
      std::wstring(target_base_name) + std::wstring(suffix);
  size_t count = 0;
  base::FileEnumerator enumerator(parent_dir, /*recursive=*/false,
                                  base::FileEnumerator::DIRECTORIES);
  for (base::FilePath entry = enumerator.Next(); !entry.empty();
       entry = enumerator.Next()) {
    const std::wstring name = entry.BaseName().value();
    if (name.size() >= prefix.size() &&
        base::FilePath::CompareEqualIgnoreCase(
            std::wstring_view(name).substr(0, prefix.size()), prefix)) {
      ++count;
    }
  }
  return count;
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
    ASSERT_NO_FATAL_FAILURE(
        registry_override_manager_.OverrideRegistry(HKEY_LOCAL_MACHINE));
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    // `SecureConfigDirectory()` only accepts directories below
    // `%ProgramData%`, so redirect it to the temporary directory.
    program_data_override_.emplace(base::DIR_COMMON_APP_DATA,
                                   temp_dir_.GetPath(), /*is_absolute=*/true,
                                   /*create=*/false);
  }

  registry_util::RegistryOverrideManager registry_override_manager_;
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

  // Even a `BA`-owned file is discarded when the enclosing directory had a
  // permissive DACL (`Everyone:GA`), because NTFS owner/DACL on a child file
  // does not prove provenance.
  base::FilePath permissive_admin_file =
      config_dir.Append(L"host_unprivileged.json");
  ASSERT_NO_FATAL_FAILURE(CreateFileWithSddl(
      permissive_admin_file, "O:BAG:BAD:(A;;GA;;;BA)(A;;GA;;;SY)"));

  std::vector<base::FilePath> created_dirs;
  ASSERT_TRUE(
      SecureConfigDirectory(config_dir, &created_dirs,
                            UnrecordedConfigDirPolicy::kRetainVerifiedIfSafe));
  EXPECT_TRUE(created_dirs.empty());

  // The permissive ACE on the directory is gone, and all entries were purged.
  ASSERT_NO_FATAL_FAILURE(ExpectAdminOwnedAndProtectedDacl(config_dir));
  std::optional<ACCESS_MASK> dir_everyone_mask =
      GetDirectAllowMaskForWellKnownSid(config_dir, WinWorldSid);
  ASSERT_TRUE(dir_everyone_mask.has_value());
  EXPECT_EQ(*dir_everyone_mask, ACCESS_MASK{0});
  EXPECT_FALSE(base::PathExists(admin_user_owned_file));
  EXPECT_FALSE(base::PathExists(permissive_admin_file));
}

TEST_F(ConfigDirSecurityTest, RetainsVerifiedFilesInUnrecordedSafeConfigDir) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  std::vector<uint8_t> token_user_buf;
  PSID current_user_sid = GetCurrentProcessUserSid(&token_user_buf);
  ASSERT_NE(current_user_sid, nullptr);

  // Inside an admin-owned directory with a safe DACL (under
  // `kRetainVerifiedIfSafe`), an individual-user-owned file is purged while a
  // `BA`-owned file whose unprotected (`!SE_DACL_PROTECTED`) DACL only grants
  // `SY`/`BA` access is preserved untouched.
  base::FilePath safe_dir = temp_dir_.GetPath().Append(L"safe_precreated");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(safe_dir, kAdminOwnedDirSddl));
  base::FilePath user_owned_in_safe = safe_dir.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(
      CreateFileWithSddl(user_owned_in_safe, "D:P(A;;GA;;;BA)(A;;GA;;;SY)"));
  if (!IsTrustedPrincipal(current_user_sid)) {
    ASSERT_NO_FATAL_FAILURE(SetOwner(user_owned_in_safe, current_user_sid));
  }
  base::FilePath trusted_file = safe_dir.Append(L"host_unprivileged.json");
  ASSERT_NO_FATAL_FAILURE(
      CreateFileWithSddl(trusted_file, "O:BAG:BAD:(A;;GA;;;BA)(A;;GA;;;SY)"));
  std::optional<std::wstring> trusted_sddl_before =
      GetOwnerAndDaclSddl(trusted_file);
  ASSERT_TRUE(trusted_sddl_before.has_value());

  std::vector<base::FilePath> created_dirs;
  ASSERT_TRUE(
      SecureConfigDirectory(safe_dir, &created_dirs,
                            UnrecordedConfigDirPolicy::kRetainVerifiedIfSafe));
  EXPECT_TRUE(created_dirs.empty());
  if (!IsTrustedPrincipal(current_user_sid)) {
    EXPECT_FALSE(base::PathExists(user_owned_in_safe));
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

TEST_F(ConfigDirSecurityTest, ReplacesEmptyPreExistingConfigDir) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  // An unrecorded empty pre-existing directory is replaced even if it looks
  // trusted (owned by `BA` with an admin-only DACL), because its owner may have
  // been rewritten in place after an untrusted user created it.
  base::FilePath config_dir = temp_dir_.GetPath().Append(L"empty_config");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(config_dir, kAdminOwnedDirSddl));

  // Keeping this handle open also keeps the old directory's file ID from
  // being reused by the new directory.
  base::win::ScopedHandle stale_handle =
      OpenDirectoryWithAttributeAccess(config_dir);
  ASSERT_TRUE(stale_handle.is_valid());
  std::optional<uint64_t> old_file_id = GetFileId(stale_handle.Get());
  ASSERT_TRUE(old_file_id.has_value());

  std::vector<base::FilePath> created_dirs;
  ASSERT_TRUE(SecureConfigDirectory(config_dir, &created_dirs));

  // The directory existed before the call, so it is not reported as created.
  EXPECT_TRUE(created_dirs.empty());
  ASSERT_NO_FATAL_FAILURE(ExpectAdminOwnedAndProtectedDacl(config_dir));
  std::optional<uint64_t> new_file_id = GetDirectoryFileId(config_dir);
  ASSERT_TRUE(new_file_id.has_value());
  EXPECT_NE(*new_file_id, *old_file_id);
}

TEST_F(ConfigDirSecurityTest,
       ReplacesNonEmptyPreExistingConfigDirInvalidatingWriteDacHandle) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  base::FilePath config_dir = temp_dir_.GetPath().Append(L"non_empty_config");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(config_dir, kAdminOwnedDirSddl));

  base::FilePath host_json = config_dir.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(
      CreateFileWithSddl(host_json, "O:BAG:BAD:P(A;;GA;;;SY)(A;;GA;;;BA)"));
  ASSERT_TRUE(base::WriteFile(host_json, "host-secret"));
  std::optional<std::wstring> host_sddl_before = GetOwnerAndDaclSddl(host_json);
  ASSERT_TRUE(host_sddl_before.has_value());

  base::FilePath unpriv_json = config_dir.Append(L"host_unprivileged.json");
  ASSERT_NO_FATAL_FAILURE(CreateFileWithSddl(
      unpriv_json, base::WideToASCII(kUnprivilegedHostConfigFileSddl)));
  ASSERT_TRUE(base::WriteFile(unpriv_json, "unpriv-info"));
  std::optional<std::wstring> unpriv_sddl_before =
      GetOwnerAndDaclSddl(unpriv_json);
  ASSERT_TRUE(unpriv_sddl_before.has_value());

  // Open a `WRITE_DAC` handle before `SecureConfigDirectory()`. Keeping it open
  // also prevents the old directory's file ID from being reused.
  base::win::ScopedHandle stale_write_dac =
      OpenDirectoryWithWriteDacAccess(config_dir);
  ASSERT_TRUE(stale_write_dac.is_valid());
  std::optional<uint64_t> old_file_id = GetFileId(stale_write_dac.Get());
  ASSERT_TRUE(old_file_id.has_value());

  std::vector<base::FilePath> created_dirs;
  ASSERT_TRUE(SecureConfigDirectory(config_dir, &created_dirs));

  EXPECT_TRUE(created_dirs.empty());
  ASSERT_NO_FATAL_FAILURE(ExpectAdminOwnedAndProtectedDacl(config_dir));
  std::optional<uint64_t> new_file_id = GetDirectoryFileId(config_dir);
  ASSERT_TRUE(new_file_id.has_value());
  EXPECT_NE(*new_file_id, *old_file_id);
  EXPECT_EQ(CountSiblingDirsWithSuffix(temp_dir_.GetPath(), L"non_empty_config",
                                       L".new."),
            0u);
  EXPECT_EQ(CountSiblingDirsWithSuffix(temp_dir_.GetPath(), L"non_empty_config",
                                       L".old."),
            0u);

  // Retained files are preserved with their original contents and SDDLs.
  std::string host_contents;
  ASSERT_TRUE(base::ReadFileToString(host_json, &host_contents));
  EXPECT_EQ(host_contents, "host-secret");
  EXPECT_EQ(GetOwnerAndDaclSddl(host_json), host_sddl_before);

  std::string unpriv_contents;
  ASSERT_TRUE(base::ReadFileToString(unpriv_json, &unpriv_contents));
  EXPECT_EQ(unpriv_contents, "unpriv-info");
  EXPECT_EQ(GetOwnerAndDaclSddl(unpriv_json), unpriv_sddl_before);

  // Rewriting the DACL through the stale `WRITE_DAC` handle affects at most
  // the orphaned deleted directory (or fails as delete-pending) and must not
  // weaken `config_dir`.
  std::optional<base::win::SecurityDescriptor> world_sd =
      base::win::SecurityDescriptor::FromSddl(L"D:P(A;;GA;;;WD)");
  ASSERT_TRUE(world_sd.has_value());
  std::ignore = world_sd->WriteToHandle(stale_write_dac.Get(),
                                        base::win::SecurityObjectType::kFile,
                                        DACL_SECURITY_INFORMATION);
  std::optional<ACCESS_MASK> dir_everyone_mask =
      GetDirectAllowMaskForWellKnownSid(config_dir, WinWorldSid);
  ASSERT_TRUE(dir_everyone_mask.has_value());
  EXPECT_EQ(*dir_everyone_mask, ACCESS_MASK{0});
}

TEST_F(ConfigDirSecurityTest,
       SkipsReplacementOnSubsequentRunAndAllowsLockedUnprivilegedConfig) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  base::FilePath config_dir = temp_dir_.GetPath().Append(L"recorded_config");
  ASSERT_TRUE(SecureConfigDirectory(config_dir));
  std::optional<uint64_t> file_id_after_first_run =
      GetDirectoryFileId(config_dir);
  ASSERT_TRUE(file_id_after_first_run.has_value());

  base::FilePath unpriv_json = config_dir.Append(L"host_unprivileged.json");
  ASSERT_NO_FATAL_FAILURE(CreateFileWithSddl(
      unpriv_json, base::WideToASCII(kUnprivilegedHostConfigFileSddl)));
  ASSERT_TRUE(base::WriteFile(unpriv_json, "unpriv-info"));

  // Simulate `daemon_controller` applying a read/execute DACL (`GRGX`) to
  // `config_dir` (no non-admin write, delete, or metadata-write rights).
  std::optional<base::win::SecurityDescriptor> grgx_sd =
      base::win::SecurityDescriptor::FromSddl(
          L"O:BAG:BAD:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGX;;;BU)");
  ASSERT_TRUE(grgx_sd.has_value());
  ASSERT_TRUE(grgx_sd->WriteToFile(
      config_dir, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION));

  // Hold `host_unprivileged.json` open without `FILE_SHARE_DELETE`: because
  // `config_dir`'s file ID matches the HKLM record and its owner/DACL were not
  // weakened, replacement is skipped and setup succeeds without blocking on
  // the local user's read handle.
  base::File locked_unpriv(unpriv_json,
                           base::File::FLAG_OPEN | base::File::FLAG_READ);
  ASSERT_TRUE(locked_unpriv.IsValid());

  ASSERT_TRUE(SecureConfigDirectory(config_dir));
  EXPECT_EQ(GetDirectoryFileId(config_dir), file_id_after_first_run);
  ASSERT_NO_FATAL_FAILURE(ExpectAdminOwnedAndProtectedDacl(config_dir));
}

TEST_F(ConfigDirSecurityTest, ReplacesRecordedConfigDirIfDaclWasWeakened) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  base::FilePath config_dir = temp_dir_.GetPath().Append(L"weakened_config");
  ASSERT_TRUE(SecureConfigDirectory(config_dir));
  base::FilePath host_json = config_dir.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(
      CreateFileWithSddl(host_json, "O:BAG:BAD:P(A;;GA;;;SY)(A;;GA;;;BA)"));
  ASSERT_TRUE(base::WriteFile(host_json, "host-secret"));

  // Weaken `config_dir`'s DACL to grant Everyone full control (including
  // `WRITE_DAC`) and open a stale `WRITE_DAC` handle.
  std::optional<base::win::SecurityDescriptor> permissive_sd =
      base::win::SecurityDescriptor::FromSddl(
          base::ASCIIToWide(kAdminOwnedPermissiveDirSddl));
  ASSERT_TRUE(permissive_sd.has_value());
  ASSERT_TRUE(permissive_sd->WriteToFile(
      config_dir, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION));

  base::win::ScopedHandle stale_write_dac =
      OpenDirectoryWithWriteDacAccess(config_dir);
  ASSERT_TRUE(stale_write_dac.is_valid());
  std::optional<uint64_t> id_before = GetFileId(stale_write_dac.Get());
  ASSERT_TRUE(id_before.has_value());

  // Because the DACL was weakened, setup must discard its contents (owner/DACL
  // on a child file cannot prove provenance once the directory was writable by
  // non-admins), replace `config_dir` even though its file ID matched the
  // previous HKLM record, and update the record to the new directory object.
  ASSERT_TRUE(SecureConfigDirectory(config_dir));
  std::optional<uint64_t> id_after_replace = GetDirectoryFileId(config_dir);
  ASSERT_TRUE(id_after_replace.has_value());
  EXPECT_NE(*id_after_replace, *id_before);
  EXPECT_FALSE(base::PathExists(host_json));

  // A subsequent run recognizes the newly recorded directory ID and keeps it in
  // place.
  ASSERT_TRUE(SecureConfigDirectory(config_dir));
  EXPECT_EQ(GetDirectoryFileId(config_dir), id_after_replace);
}

TEST_F(ConfigDirSecurityTest,
       FailsClosedAndRollsBackWhenRetainedFileLockedWithoutShareDelete) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  base::FilePath config_dir = temp_dir_.GetPath().Append(L"locked_retained");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(config_dir, kAdminOwnedDirSddl));

  base::FilePath host_json = config_dir.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(
      CreateFileWithSddl(host_json, "O:BAG:BAD:P(A;;GA;;;SY)(A;;GA;;;BA)"));
  ASSERT_TRUE(base::WriteFile(host_json, "host-secret"));

  base::FilePath unpriv_json = config_dir.Append(L"host_unprivileged.json");
  ASSERT_NO_FATAL_FAILURE(CreateFileWithSddl(
      unpriv_json, base::WideToASCII(kUnprivilegedHostConfigFileSddl)));
  ASSERT_TRUE(base::WriteFile(unpriv_json, "unpriv-info"));

  std::optional<uint64_t> old_file_id = GetDirectoryFileId(config_dir);
  ASSERT_TRUE(old_file_id.has_value());

  // Hold one retained file open without `FILE_SHARE_DELETE` during the initial
  // unrecorded replacement: setup must fail closed, restore any already-moved
  // sibling files back to `config_dir`, and clean up the staging directory.
  {
    base::File locked_file(unpriv_json,
                           base::File::FLAG_OPEN | base::File::FLAG_READ);
    ASSERT_TRUE(locked_file.IsValid());
    EXPECT_FALSE(SecureConfigDirectory(config_dir));
  }

  EXPECT_EQ(GetDirectoryFileId(config_dir), old_file_id);
  EXPECT_EQ(CountSiblingDirsWithSuffix(temp_dir_.GetPath(), L"locked_retained",
                                       L".new."),
            0u);
  EXPECT_EQ(CountSiblingDirsWithSuffix(temp_dir_.GetPath(), L"locked_retained",
                                       L".old."),
            0u);

  std::string host_contents;
  ASSERT_TRUE(base::ReadFileToString(host_json, &host_contents));
  EXPECT_EQ(host_contents, "host-secret");
  std::string unpriv_contents;
  ASSERT_TRUE(base::ReadFileToString(unpriv_json, &unpriv_contents));
  EXPECT_EQ(unpriv_contents, "unpriv-info");
}

TEST_F(ConfigDirSecurityTest, RollsBackAndPreservesConfigWhenFinalRenameFails) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  base::FilePath config_dir = temp_dir_.GetPath().Append(L"fail_final_rename");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(config_dir, kAdminOwnedDirSddl));

  base::FilePath host_json = config_dir.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(
      CreateFileWithSddl(host_json, "O:BAG:BAD:P(A;;GA;;;SY)(A;;GA;;;BA)"));
  ASSERT_TRUE(base::WriteFile(host_json, "host-secret"));
  std::optional<std::wstring> host_sddl_before = GetOwnerAndDaclSddl(host_json);
  ASSERT_TRUE(host_sddl_before.has_value());

  base::FilePath unpriv_json = config_dir.Append(L"host_unprivileged.json");
  ASSERT_NO_FATAL_FAILURE(CreateFileWithSddl(
      unpriv_json, base::WideToASCII(kUnprivilegedHostConfigFileSddl)));
  ASSERT_TRUE(base::WriteFile(unpriv_json, "unpriv-info"));
  std::optional<std::wstring> unpriv_sddl_before =
      GetOwnerAndDaclSddl(unpriv_json);
  ASSERT_TRUE(unpriv_sddl_before.has_value());

  bool failed_final_rename = false;
  base::ScopedClosureRunner reset_move_cb(base::BindLambdaForTesting(
      [] { SetConfigDirMoveFileExCallbackForTesting({}); }));
  SetConfigDirMoveFileExCallbackForTesting(base::BindLambdaForTesting(
      [&](const wchar_t* existing, const wchar_t* new_name,
          DWORD flags) -> BOOL {
        if (existing && new_name &&
            std::wstring_view(existing).find(L".new.") !=
                std::wstring_view::npos &&
            base::FilePath(new_name).BaseName().value() ==
                config_dir.BaseName().value()) {
          failed_final_rename = true;
          ::SetLastError(ERROR_ACCESS_DENIED);
          return FALSE;
        }
        return ::MoveFileExW(existing, new_name, flags);
      }));

  EXPECT_FALSE(SecureConfigDirectory(config_dir));
  EXPECT_TRUE(failed_final_rename);

  // Rollback restored the original directory and moved all retained files back
  // into it so nothing is stranded.
  EXPECT_TRUE(base::DirectoryExists(config_dir));
  EXPECT_EQ(CountSiblingDirsWithSuffix(temp_dir_.GetPath(),
                                       L"fail_final_rename", L".new."),
            0u);
  EXPECT_EQ(CountSiblingDirsWithSuffix(temp_dir_.GetPath(),
                                       L"fail_final_rename", L".old."),
            0u);

  std::string host_contents;
  ASSERT_TRUE(base::ReadFileToString(host_json, &host_contents));
  EXPECT_EQ(host_contents, "host-secret");
  EXPECT_EQ(GetOwnerAndDaclSddl(host_json), host_sddl_before);

  std::string unpriv_contents;
  ASSERT_TRUE(base::ReadFileToString(unpriv_json, &unpriv_contents));
  EXPECT_EQ(unpriv_contents, "unpriv-info");
  EXPECT_EQ(GetOwnerAndDaclSddl(unpriv_json), unpriv_sddl_before);
}

TEST_F(ConfigDirSecurityTest,
       LeavesStagingIntactWhenTargetBecomesReparsePointBeforeRollback) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  base::FilePath config_dir = temp_dir_.GetPath().Append(L"junction_rollback");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(config_dir, kAdminOwnedDirSddl));

  base::FilePath host_json = config_dir.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(
      CreateFileWithSddl(host_json, "O:BAG:BAD:P(A;;GA;;;SY)(A;;GA;;;BA)"));
  ASSERT_TRUE(base::WriteFile(host_json, "host-secret"));

  base::FilePath redirect_target =
      temp_dir_.GetPath().Append(L"attacker_target");
  ASSERT_TRUE(base::CreateDirectory(redirect_target));

  // Simulate an attacker holding a stale `FILE_WRITE_ATTRIBUTES` handle who
  // turns the emptied `config_dir` into a junction to `redirect_target` right
  // before the rename-aside fails with `ERROR_SHARING_VIOLATION`. Rollback
  // must detect the reparse point, refuse to restore `host.json` through the
  // junction, and leave the setup-owned `.new.<token>` directory intact.
  std::optional<base::test::FilePathReparsePoint> junction;
  bool simulated_attack = false;
  base::ScopedClosureRunner reset_move_cb(base::BindLambdaForTesting(
      [] { SetConfigDirMoveFileExCallbackForTesting({}); }));
  SetConfigDirMoveFileExCallbackForTesting(base::BindLambdaForTesting(
      [&](const wchar_t* existing, const wchar_t* new_name,
          DWORD flags) -> BOOL {
        if (existing && new_name &&
            base::FilePath(existing).BaseName().value() ==
                config_dir.BaseName().value() &&
            std::wstring_view(new_name).find(L".old.") !=
                std::wstring_view::npos) {
          if (!simulated_attack) {
            simulated_attack = true;
            junction = base::test::FilePathReparsePoint::Create(
                config_dir, redirect_target);
          }
          ::SetLastError(ERROR_SHARING_VIOLATION);
          return FALSE;
        }
        return ::MoveFileExW(existing, new_name, flags);
      }));

  EXPECT_FALSE(SecureConfigDirectory(config_dir));
  EXPECT_TRUE(simulated_attack);
  ASSERT_TRUE(junction.has_value());
  EXPECT_FALSE(base::PathExists(redirect_target.Append(L"host.json")));
  EXPECT_EQ(CountSiblingDirsWithSuffix(temp_dir_.GetPath(),
                                       L"junction_rollback", L".new."),
            1u);

  // Once the malicious junction is removed, the next setup run recovers
  // `host.json` from the preserved `.new.<token>` staging directory.
  reset_move_cb.RunAndReset();
  junction.reset();
  ASSERT_TRUE(::RemoveDirectoryW(config_dir.value().c_str()));
  ASSERT_TRUE(SecureConfigDirectory(config_dir));

  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(host_json, &contents));
  EXPECT_EQ(contents, "host-secret");
  EXPECT_EQ(CountSiblingDirsWithSuffix(temp_dir_.GetPath(),
                                       L"junction_rollback", L".new."),
            0u);
}

TEST_F(ConfigDirSecurityTest, RollsBackAndPreservesConfigWhenRenameAsideFails) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  base::FilePath config_dir =
      temp_dir_.GetPath().Append(L"safe_rename_aside_rollback");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(config_dir, kAdminOwnedDirSddl));

  base::FilePath host_json = config_dir.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(
      CreateFileWithSddl(host_json, "O:BAG:BAD:P(A;;GA;;;SY)(A;;GA;;;BA)"));
  ASSERT_TRUE(base::WriteFile(host_json, "host-secret"));

  std::optional<uint64_t> original_file_id = GetDirectoryFileId(config_dir);
  ASSERT_TRUE(original_file_id.has_value());

  bool failed_rename_aside = false;
  base::ScopedClosureRunner reset_move_cb(base::BindLambdaForTesting(
      [] { SetConfigDirMoveFileExCallbackForTesting({}); }));
  SetConfigDirMoveFileExCallbackForTesting(base::BindLambdaForTesting(
      [&](const wchar_t* existing, const wchar_t* new_name,
          DWORD flags) -> BOOL {
        if (existing && new_name &&
            base::FilePath(existing).BaseName().value() ==
                config_dir.BaseName().value() &&
            std::wstring_view(new_name).find(L".old.") !=
                std::wstring_view::npos) {
          failed_rename_aside = true;
          ::SetLastError(ERROR_SHARING_VIOLATION);
          return FALSE;
        }
        return ::MoveFileExW(existing, new_name, flags);
      }));

  EXPECT_FALSE(
      SecureConfigDirectory(config_dir, /*out_created_dirs=*/nullptr,
                            UnrecordedConfigDirPolicy::kRetainVerifiedIfSafe));
  EXPECT_TRUE(failed_rename_aside);
  EXPECT_EQ(GetDirectoryFileId(config_dir), original_file_id);
  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(host_json, &contents));
  EXPECT_EQ(contents, "host-secret");
  EXPECT_EQ(CountSiblingDirsWithSuffix(temp_dir_.GetPath(),
                                       L"safe_rename_aside_rollback", L".new."),
            0u);
  EXPECT_EQ(CountSiblingDirsWithSuffix(temp_dir_.GetPath(),
                                       L"safe_rename_aside_rollback", L".old."),
            0u);
}

TEST_F(ConfigDirSecurityTest, RecoversAndCleansUpLeftoverStagingDirectories) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  const std::string host_config_dir_sddl = base::WideToUTF8(kHostConfigDirSddl);

  // Case A: Prior swap crashed after renaming `config_dir` aside and before
  // renaming `.new.<token>` into place (`config_dir` does not exist). The
  // verified setup-owned `.new.<token>` directory is recovered directly into
  // `config_dir` without a redundant second replacement and its ID is recorded
  // in HKLM.
  {
    base::FilePath config_dir = temp_dir_.GetPath().Append(L"recover_missing");
    base::FilePath leftover_new = temp_dir_.GetPath().Append(
        L"recover_missing.new.0123456789ABCDEF0123456789ABCDEF");
    base::FilePath leftover_old = temp_dir_.GetPath().Append(
        L"recover_missing.old.FEDCBA9876543210FEDCBA9876543210");
    ASSERT_NO_FATAL_FAILURE(
        CreateDirectoryWithSddl(leftover_new, host_config_dir_sddl));
    ASSERT_NO_FATAL_FAILURE(
        CreateDirectoryWithSddl(leftover_old, host_config_dir_sddl));
    std::optional<uint64_t> leftover_new_file_id =
        GetDirectoryFileId(leftover_new);
    ASSERT_TRUE(leftover_new_file_id.has_value());
    base::FilePath staged_host = leftover_new.Append(L"host.json");
    ASSERT_NO_FATAL_FAILURE(
        CreateFileWithSddl(staged_host, "O:BAG:BAD:P(A;;GA;;;SY)(A;;GA;;;BA)"));
    ASSERT_TRUE(base::WriteFile(staged_host, "recovered-secret"));

    std::vector<base::FilePath> created_dirs;
    ASSERT_TRUE(SecureConfigDirectory(config_dir, &created_dirs));
    EXPECT_TRUE(created_dirs.empty());
    EXPECT_FALSE(base::PathExists(leftover_new));
    EXPECT_FALSE(base::PathExists(leftover_old));
    EXPECT_EQ(GetDirectoryFileId(config_dir), leftover_new_file_id);

    // A subsequent run recognizes the recorded ID and keeps the recovered
    // directory in place.
    ASSERT_TRUE(SecureConfigDirectory(config_dir));
    EXPECT_EQ(GetDirectoryFileId(config_dir), leftover_new_file_id);

    std::string contents;
    ASSERT_TRUE(
        base::ReadFileToString(config_dir.Append(L"host.json"), &contents));
    EXPECT_EQ(contents, "recovered-secret");
  }

  // Case B: Prior swap crashed mid-file-move (`config_dir` still exists with
  // one file, while a setup-owned `.new.<token>` holds the other file).
  // Salvage must not move files into the unreplaced `config_dir` if
  // replacement fails; once replacement succeeds, salvage moves `host.json`
  // directly into the fresh `config_dir`.
  {
    base::FilePath config_dir = temp_dir_.GetPath().Append(L"recover_partial");
    ASSERT_NO_FATAL_FAILURE(
        CreateDirectoryWithSddl(config_dir, kAdminOwnedDirSddl));
    std::optional<uint64_t> old_config_file_id = GetDirectoryFileId(config_dir);
    ASSERT_TRUE(old_config_file_id.has_value());
    base::FilePath unpriv_json = config_dir.Append(L"host_unprivileged.json");
    ASSERT_NO_FATAL_FAILURE(CreateFileWithSddl(
        unpriv_json, base::WideToASCII(kUnprivilegedHostConfigFileSddl)));
    ASSERT_TRUE(base::WriteFile(unpriv_json, "unpriv-part"));

    base::FilePath leftover_new = temp_dir_.GetPath().Append(
        L"recover_partial.new.11111111111111112222222222222222");
    ASSERT_NO_FATAL_FAILURE(
        CreateDirectoryWithSddl(leftover_new, host_config_dir_sddl));
    base::FilePath staged_host = leftover_new.Append(L"host.json");
    ASSERT_NO_FATAL_FAILURE(
        CreateFileWithSddl(staged_host, "O:BAG:BAD:P(A;;GA;;;SY)(A;;GA;;;BA)"));
    ASSERT_TRUE(base::WriteFile(staged_host, "salvaged-secret"));

    // While `unpriv_json` is locked without `FILE_SHARE_DELETE`, replacing
    // `config_dir` fails and `leftover_new` must stay intact rather than
    // moving `host.json` into the unreplaced `config_dir`.
    {
      base::File locked_file(unpriv_json,
                             base::File::FLAG_OPEN | base::File::FLAG_READ);
      ASSERT_TRUE(locked_file.IsValid());
      EXPECT_FALSE(SecureConfigDirectory(config_dir));
    }
    EXPECT_TRUE(base::PathExists(staged_host));
    EXPECT_FALSE(base::PathExists(config_dir.Append(L"host.json")));

    ASSERT_TRUE(SecureConfigDirectory(config_dir));
    EXPECT_FALSE(base::PathExists(leftover_new));
    std::optional<uint64_t> new_config_file_id = GetDirectoryFileId(config_dir);
    ASSERT_TRUE(new_config_file_id.has_value());
    EXPECT_NE(*new_config_file_id, *old_config_file_id);

    std::string host_contents;
    ASSERT_TRUE(base::ReadFileToString(config_dir.Append(L"host.json"),
                                       &host_contents));
    EXPECT_EQ(host_contents, "salvaged-secret");
    std::string unpriv_contents;
    ASSERT_TRUE(base::ReadFileToString(unpriv_json, &unpriv_contents));
    EXPECT_EQ(unpriv_contents, "unpriv-part");
  }

  // Case C: An untrusted/permissive `.new.<token>` sibling (e.g. planted by a
  // standard user in `%ProgramData%` on Chromium-branded builds) must be
  // ignored rather than recovered into `config_dir`.
  {
    base::FilePath config_dir = temp_dir_.GetPath().Append(L"ignore_untrusted");
    base::FilePath planted_new = temp_dir_.GetPath().Append(
        L"ignore_untrusted.new.AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA");
    ASSERT_NO_FATAL_FAILURE(
        CreateDirectoryWithSddl(planted_new, kAdminOwnedPermissiveDirSddl));
    base::FilePath fake_host = planted_new.Append(L"host.json");
    ASSERT_NO_FATAL_FAILURE(
        CreateFileWithSddl(fake_host, "O:BAG:BAD:P(A;;GA;;;SY)(A;;GA;;;BA)"));
    ASSERT_TRUE(base::WriteFile(fake_host, "attacker-planted"));

    ASSERT_TRUE(SecureConfigDirectory(config_dir));
    EXPECT_FALSE(base::PathExists(config_dir.Append(L"host.json")));
    EXPECT_TRUE(base::DirectoryExists(planted_new));
  }
}

TEST_F(ConfigDirSecurityTest,
       DiscardsTrustedFilesInConfigDirWithUntrustedOwner) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  std::vector<uint8_t> token_user_buf;
  PSID current_user_sid = GetCurrentProcessUserSid(&token_user_buf);
  ASSERT_NE(current_user_sid, nullptr);
  if (IsTrustedPrincipal(current_user_sid)) {
    GTEST_SKIP() << "Requires non-BA/SY TokenUser to simulate untrusted owner.";
  }

  // A configuration directory owned by an untrusted user with an otherwise safe
  // SY/BA-only DACL, holding a planted `BA`-owned config file (e.g. a renamed
  // donor file whose DACL was stripped via `WRITE_DAC`). Even under
  // `kRetainVerifiedIfSafe`, the planted file must be discarded and the
  // directory replaced with a fresh object.
  base::FilePath config_dir =
      temp_dir_.GetPath().Append(L"untrusted_owner_config");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(config_dir, kAdminOwnedDirSddl));
  base::FilePath admin_owned_file = config_dir.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(CreateFileWithSddl(
      admin_owned_file, "O:BAG:BAD:P(A;;GA;;;BA)(A;;GA;;;SY)"));
  ASSERT_TRUE(base::WriteFile(admin_owned_file, "planted-data"));
  ASSERT_NO_FATAL_FAILURE(SetOwner(config_dir, current_user_sid));

  base::win::ScopedHandle stale_write_dac =
      OpenDirectoryWithWriteDacAccess(config_dir);
  ASSERT_TRUE(stale_write_dac.is_valid());
  std::optional<uint64_t> old_file_id = GetFileId(stale_write_dac.Get());
  ASSERT_TRUE(old_file_id.has_value());

  std::vector<base::FilePath> created_dirs;
  ASSERT_TRUE(
      SecureConfigDirectory(config_dir, &created_dirs,
                            UnrecordedConfigDirPolicy::kRetainVerifiedIfSafe));

  EXPECT_TRUE(created_dirs.empty());
  ASSERT_NO_FATAL_FAILURE(ExpectAdminOwnedAndProtectedDacl(config_dir));
  std::optional<uint64_t> new_file_id = GetDirectoryFileId(config_dir);
  ASSERT_TRUE(new_file_id.has_value());
  EXPECT_NE(*new_file_id, *old_file_id);
  EXPECT_FALSE(base::PathExists(admin_owned_file));
}

TEST_F(ConfigDirSecurityTest,
       DiscardsTrustedFilesInUnrecordedSafeConfigDirWhenPolicyDiscards) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  base::FilePath config_dir =
      temp_dir_.GetPath().Append(L"unrecorded_safe_discard");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(config_dir, kAdminOwnedDirSddl));
  base::FilePath host_json = config_dir.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(
      CreateFileWithSddl(host_json, "O:BAG:BAD:P(A;;GA;;;SY)(A;;GA;;;BA)"));
  ASSERT_TRUE(base::WriteFile(host_json, "donor-data"));

  base::win::ScopedHandle stale_handle =
      OpenDirectoryWithAttributeAccess(config_dir);
  ASSERT_TRUE(stale_handle.is_valid());
  std::optional<uint64_t> old_file_id = GetFileId(stale_handle.Get());
  ASSERT_TRUE(old_file_id.has_value());

  ASSERT_TRUE(
      SecureConfigDirectory(config_dir, /*out_created_dirs=*/nullptr,
                            UnrecordedConfigDirPolicy::kDiscardEntries));
  std::optional<uint64_t> new_file_id = GetDirectoryFileId(config_dir);
  ASSERT_TRUE(new_file_id.has_value());
  EXPECT_NE(*new_file_id, *old_file_id);
  EXPECT_FALSE(base::PathExists(host_json));

  // Once recorded in HKLM, a subsequent call with `kDiscardEntries` retains
  // verified files in the recorded directory.
  ASSERT_NO_FATAL_FAILURE(
      CreateFileWithSddl(host_json, "O:BAG:BAD:P(A;;GA;;;SY)(A;;GA;;;BA)"));
  ASSERT_TRUE(base::WriteFile(host_json, "real-data"));
  ASSERT_TRUE(
      SecureConfigDirectory(config_dir, /*out_created_dirs=*/nullptr,
                            UnrecordedConfigDirPolicy::kDiscardEntries));
  EXPECT_EQ(GetDirectoryFileId(config_dir), new_file_id);
  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(host_json, &contents));
  EXPECT_EQ(contents, "real-data");
}

TEST_F(ConfigDirSecurityTest, ReplacesConfigDirAfterPurgeFailedOnLockedFile) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  std::vector<uint8_t> token_user_buf;
  PSID current_user_sid = GetCurrentProcessUserSid(&token_user_buf);
  ASSERT_NE(current_user_sid, nullptr);
  if (IsTrustedPrincipal(current_user_sid)) {
    GTEST_SKIP() << "Requires non-BA/SY TokenUser to simulate untrusted owner.";
  }

  // A configuration directory that an untrusted user pre-created with a
  // planted file in it. The user keeps a handle to the directory.
  base::FilePath config_dir = temp_dir_.GetPath().Append(L"retried_config");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(config_dir, kAdminOwnedPermissiveDirSddl));
  base::FilePath planted_file = config_dir.Append(L"host.json");
  ASSERT_TRUE(base::WriteFile(planted_file, "planted"));
  ASSERT_NO_FATAL_FAILURE(SetOwner(planted_file, current_user_sid));
  ASSERT_NO_FATAL_FAILURE(SetOwner(config_dir, current_user_sid));

  base::win::ScopedHandle stale_handle =
      OpenDirectoryWithAttributeAccess(config_dir);
  ASSERT_TRUE(stale_handle.is_valid());
  std::optional<uint64_t> old_file_id = GetFileId(stale_handle.Get());
  ASSERT_TRUE(old_file_id.has_value());

  // The first call fails because the planted file is held open without
  // `FILE_SHARE_DELETE`. It leaves the same directory behind, now owned by
  // `BA`, so its owner no longer shows that an untrusted user created it.
  {
    base::File locked_handle(planted_file,
                             base::File::FLAG_OPEN | base::File::FLAG_READ);
    ASSERT_TRUE(locked_handle.IsValid());
    EXPECT_FALSE(SecureConfigDirectory(config_dir));
  }
  ASSERT_NO_FATAL_FAILURE(ExpectAdminOwnedAndProtectedDacl(config_dir));
  EXPECT_EQ(GetDirectoryFileId(config_dir), old_file_id);

  // The second call removes the planted file and, since nothing is left and the
  // directory is not recorded in HKLM, replaces the directory so `stale_handle`
  // no longer refers to it.
  ASSERT_TRUE(SecureConfigDirectory(config_dir));

  EXPECT_FALSE(base::PathExists(planted_file));
  ASSERT_NO_FATAL_FAILURE(ExpectAdminOwnedAndProtectedDacl(config_dir));
  std::optional<uint64_t> new_file_id = GetDirectoryFileId(config_dir);
  ASSERT_TRUE(new_file_id.has_value());
  EXPECT_NE(*new_file_id, *old_file_id);
}

TEST_F(ConfigDirSecurityTest,
       ReplacesEmptyIntermediateDirectoryAndKeepsNonEmptyInPlace) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  std::vector<uint8_t> token_user_buf;
  PSID current_user_sid = GetCurrentProcessUserSid(&token_user_buf);
  ASSERT_NE(current_user_sid, nullptr);

  // Empty pre-existing `%ProgramData%\Google` with a stale `WRITE_DAC` handle
  // is replaced with a fresh directory object.
  base::FilePath empty_program_data =
      temp_dir_.GetPath().Append(L"empty_vendor_program_data");
  ASSERT_TRUE(base::CreateDirectory(empty_program_data));
  {
    base::ScopedPathOverride override_dir(
        base::DIR_COMMON_APP_DATA, empty_program_data, /*is_absolute=*/true,
        /*create=*/false);
    base::FilePath vendor_dir = empty_program_data.Append(L"Google");
    ASSERT_NO_FATAL_FAILURE(
        CreateDirectoryWithSddl(vendor_dir, "D:P(A;;FA;;;WD)"));
    if (!IsTrustedPrincipal(current_user_sid)) {
      ASSERT_NO_FATAL_FAILURE(SetOwner(vendor_dir, current_user_sid));
    }
    base::win::ScopedHandle stale_vendor_write_dac =
        OpenDirectoryWithWriteDacAccess(vendor_dir);
    ASSERT_TRUE(stale_vendor_write_dac.is_valid());
    std::optional<uint64_t> old_vendor_file_id =
        GetFileId(stale_vendor_write_dac.Get());
    ASSERT_TRUE(old_vendor_file_id.has_value());

    base::FilePath crd_config_dir = vendor_dir.Append(L"Chrome Remote Desktop");
    std::vector<base::FilePath> created_dirs;
    ASSERT_TRUE(SecureConfigDirectory(crd_config_dir, &created_dirs));
    ASSERT_EQ(created_dirs.size(), 1u);
    EXPECT_EQ(created_dirs[0], crd_config_dir);

    ASSERT_NO_FATAL_FAILURE(ExpectAdminOwnedAndProtectedDacl(vendor_dir));
    std::optional<uint64_t> new_vendor_file_id = GetDirectoryFileId(vendor_dir);
    ASSERT_TRUE(new_vendor_file_id.has_value());
    EXPECT_NE(*new_vendor_file_id, *old_vendor_file_id);
  }

  // Non-empty pre-existing `%ProgramData%\Google` holding another product's
  // subdirectory is hardened in place without disrupting the sibling product.
  base::FilePath shared_program_data =
      temp_dir_.GetPath().Append(L"shared_program_data");
  ASSERT_TRUE(base::CreateDirectory(shared_program_data));
  {
    base::ScopedPathOverride shared_override(
        base::DIR_COMMON_APP_DATA, shared_program_data, /*is_absolute=*/true,
        /*create=*/false);
    base::FilePath vendor_dir = shared_program_data.Append(L"Google");
    ASSERT_NO_FATAL_FAILURE(
        CreateDirectoryWithSddl(vendor_dir, "D:P(A;;FA;;;WD)"));
    base::FilePath sibling_dir = vendor_dir.Append(L"OtherProduct");
    ASSERT_TRUE(base::CreateDirectory(sibling_dir));
    base::FilePath sibling_file = sibling_dir.Append(L"state.txt");
    ASSERT_TRUE(base::WriteFile(sibling_file, "sibling"));
    std::optional<uint64_t> old_vendor_file_id = GetDirectoryFileId(vendor_dir);
    ASSERT_TRUE(old_vendor_file_id.has_value());

    base::FilePath crd_config_dir = vendor_dir.Append(L"Chrome Remote Desktop");
    std::vector<base::FilePath> created_dirs;
    ASSERT_TRUE(SecureConfigDirectory(crd_config_dir, &created_dirs));
    ASSERT_EQ(created_dirs.size(), 1u);
    EXPECT_EQ(created_dirs[0], crd_config_dir);

    EXPECT_EQ(GetDirectoryFileId(vendor_dir), old_vendor_file_id);
    ASSERT_NO_FATAL_FAILURE(ExpectAdminOwnedAndProtectedDacl(vendor_dir));
    std::optional<ACCESS_MASK> vendor_everyone_mask =
        GetDirectAllowMaskForWellKnownSid(vendor_dir, WinWorldSid);
    ASSERT_TRUE(vendor_everyone_mask.has_value());
    EXPECT_EQ(*vendor_everyone_mask, ACCESS_MASK{0});
    std::string sibling_contents;
    ASSERT_TRUE(base::ReadFileToString(sibling_file, &sibling_contents));
    EXPECT_EQ(sibling_contents, "sibling");
  }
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

    for (const auto& dir : std::views::reverse(created_dirs)) {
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

TEST_F(ConfigDirSecurityTest,
       SchedulesDeleteOnRebootWhenRenamedAsideDirCannotBeDeleted) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  base::FilePath config_dir = temp_dir_.GetPath().Append(L"reboot_delete_old");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(config_dir, kAdminOwnedDirSddl));
  base::FilePath host_json = config_dir.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(
      CreateFileWithSddl(host_json, "O:BAG:BAD:P(A;;GA;;;SY)(A;;GA;;;BA)"));
  ASSERT_TRUE(base::WriteFile(host_json, "host-secret"));

  // Hold a `FILE_ADD_FILE` handle with `kShareAll` on the unrecorded
  // `config_dir`: pinning (`kShareNoDelete`) and rename-aside (`MoveFileExW`)
  // both succeed, while `DeleteUntrustedEntrySafely(old_dir)` opens `old_dir`
  // with `FILE_SHARE_READ` only, gets `ERROR_SHARING_VIOLATION`, and falls back
  // to `ScheduleConfigDirDeleteOnReboot()`.
  base::win::ScopedHandle blocking_write_handle(::CreateFileW(
      config_dir.value().c_str(), FILE_ADD_FILE, kShareAll, nullptr,
      OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
  ASSERT_TRUE(blocking_write_handle.is_valid());

  std::vector<base::FilePath> scheduled_for_reboot;
  base::ScopedClosureRunner reset_move_cb(base::BindLambdaForTesting(
      [] { SetConfigDirMoveFileExCallbackForTesting({}); }));
  SetConfigDirMoveFileExCallbackForTesting(base::BindLambdaForTesting(
      [&](const wchar_t* existing, const wchar_t* new_name,
          DWORD flags) -> BOOL {
        if ((flags & MOVEFILE_DELAY_UNTIL_REBOOT) != 0) {
          EXPECT_EQ(new_name, nullptr);
          if (existing) {
            scheduled_for_reboot.emplace_back(existing);
          }
          return TRUE;
        }
        return ::MoveFileExW(existing, new_name, flags);
      }));

  ASSERT_TRUE(SecureConfigDirectory(config_dir));
  ASSERT_EQ(scheduled_for_reboot.size(), 1u);
  EXPECT_NE(scheduled_for_reboot[0].BaseName().value().find(L".old."),
            std::wstring::npos);

  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(host_json, &contents));
  EXPECT_EQ(contents, "host-secret");

  // Release the handle so `ScopedTempDir` cleanup removes the leftover `.old.`
  // directory cleanly.
  blocking_write_handle.Close();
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

TEST_F(ConfigDirSecurityTest,
       FailsClosedWhenNewlyCreatedConfigDirIsSwappedBeforePinning) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  base::FilePath config_dir = temp_dir_.GetPath().Append(L"swapped_new_config");
  base::FilePath aside_dir = temp_dir_.GetPath().Append(L"swapped_new_aside");
  base::FilePath permissive_dir =
      temp_dir_.GetPath().Append(L"permissive_new_config");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(permissive_dir, kAdminOwnedPermissiveDirSddl));
  std::optional<uint64_t> permissive_file_id =
      GetDirectoryFileId(permissive_dir);
  ASSERT_TRUE(permissive_file_id.has_value());
  std::optional<std::wstring> permissive_sddl_before =
      GetOwnerAndDaclSddl(permissive_dir);
  ASSERT_TRUE(permissive_sddl_before.has_value());

  bool swapped = false;
  base::ScopedClosureRunner reset_create_cb(base::BindLambdaForTesting(
      [] { SetConfigDirAfterCreateDirectoryCallbackForTesting({}); }));
  SetConfigDirAfterCreateDirectoryCallbackForTesting(
      base::BindLambdaForTesting([&](const base::FilePath& path) {
        if (!swapped &&
            path.BaseName().value() == config_dir.BaseName().value()) {
          swapped = true;
          EXPECT_TRUE(::MoveFileExW(config_dir.value().c_str(),
                                    aside_dir.value().c_str(), 0));
          EXPECT_TRUE(::MoveFileExW(permissive_dir.value().c_str(),
                                    config_dir.value().c_str(), 0));
        }
      }));

  EXPECT_FALSE(SecureConfigDirectory(config_dir));
  EXPECT_TRUE(swapped);
  EXPECT_TRUE(base::DirectoryExists(config_dir));
  EXPECT_EQ(GetDirectoryFileId(config_dir), permissive_file_id);
  EXPECT_EQ(GetOwnerAndDaclSddl(config_dir), permissive_sddl_before);
}

TEST_F(ConfigDirSecurityTest,
       FailsClosedWhenNewlyCreatedConfigDirIsSwappedWithUntrustedOwner) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  std::vector<uint8_t> token_user_buf;
  PSID current_user_sid = GetCurrentProcessUserSid(&token_user_buf);
  ASSERT_NE(current_user_sid, nullptr);
  if (IsTrustedPrincipal(current_user_sid)) {
    GTEST_SKIP() << "Requires non-BA/SY TokenUser to simulate untrusted owner.";
  }

  base::FilePath config_dir =
      temp_dir_.GetPath().Append(L"swapped_untrusted_new_config");
  base::FilePath aside_dir =
      temp_dir_.GetPath().Append(L"swapped_untrusted_new_aside");
  // Safe SY/BA-only DACL, but owned by an untrusted SID so only the
  // `trusted_owner` check rejects the swap.
  base::FilePath untrusted_dir =
      temp_dir_.GetPath().Append(L"untrusted_owner_new_config");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(untrusted_dir, kAdminOwnedDirSddl));
  ASSERT_NO_FATAL_FAILURE(SetOwner(untrusted_dir, current_user_sid));
  std::optional<uint64_t> untrusted_file_id = GetDirectoryFileId(untrusted_dir);
  ASSERT_TRUE(untrusted_file_id.has_value());
  std::optional<std::wstring> untrusted_sddl_before =
      GetOwnerAndDaclSddl(untrusted_dir);
  ASSERT_TRUE(untrusted_sddl_before.has_value());

  bool swapped = false;
  base::ScopedClosureRunner reset_create_cb(base::BindLambdaForTesting(
      [] { SetConfigDirAfterCreateDirectoryCallbackForTesting({}); }));
  SetConfigDirAfterCreateDirectoryCallbackForTesting(
      base::BindLambdaForTesting([&](const base::FilePath& path) {
        if (!swapped &&
            path.BaseName().value() == config_dir.BaseName().value()) {
          swapped = true;
          EXPECT_TRUE(::MoveFileExW(config_dir.value().c_str(),
                                    aside_dir.value().c_str(), 0));
          EXPECT_TRUE(::MoveFileExW(untrusted_dir.value().c_str(),
                                    config_dir.value().c_str(), 0));
        }
      }));

  EXPECT_FALSE(SecureConfigDirectory(config_dir));
  EXPECT_TRUE(swapped);
  EXPECT_TRUE(base::DirectoryExists(config_dir));
  EXPECT_EQ(GetDirectoryFileId(config_dir), untrusted_file_id);
  EXPECT_EQ(GetOwnerAndDaclSddl(config_dir), untrusted_sddl_before);
}

TEST_F(ConfigDirSecurityTest,
       FailsClosedWhenNewlyCreatedIntermediateDirIsSwappedBeforePinning) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  base::FilePath vendor_dir = temp_dir_.GetPath().Append(L"swapped_vendor");
  base::FilePath config_dir = vendor_dir.Append(L"Chrome Remote Desktop");
  base::FilePath aside_dir =
      temp_dir_.GetPath().Append(L"swapped_vendor_aside");
  base::FilePath permissive_dir =
      temp_dir_.GetPath().Append(L"permissive_vendor");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(permissive_dir, kAdminOwnedPermissiveDirSddl));
  std::optional<uint64_t> permissive_file_id =
      GetDirectoryFileId(permissive_dir);
  ASSERT_TRUE(permissive_file_id.has_value());
  std::optional<std::wstring> permissive_sddl_before =
      GetOwnerAndDaclSddl(permissive_dir);
  ASSERT_TRUE(permissive_sddl_before.has_value());

  bool swapped = false;
  base::ScopedClosureRunner reset_create_cb(base::BindLambdaForTesting(
      [] { SetConfigDirAfterCreateDirectoryCallbackForTesting({}); }));
  SetConfigDirAfterCreateDirectoryCallbackForTesting(
      base::BindLambdaForTesting([&](const base::FilePath& path) {
        if (!swapped &&
            path.BaseName().value() == vendor_dir.BaseName().value()) {
          swapped = true;
          EXPECT_TRUE(::MoveFileExW(vendor_dir.value().c_str(),
                                    aside_dir.value().c_str(), 0));
          EXPECT_TRUE(::MoveFileExW(permissive_dir.value().c_str(),
                                    vendor_dir.value().c_str(), 0));
        }
      }));

  EXPECT_FALSE(SecureConfigDirectory(config_dir));
  EXPECT_TRUE(swapped);
  EXPECT_TRUE(base::DirectoryExists(vendor_dir));
  EXPECT_EQ(GetDirectoryFileId(vendor_dir), permissive_file_id);
  EXPECT_EQ(GetOwnerAndDaclSddl(vendor_dir), permissive_sddl_before);
  EXPECT_FALSE(base::PathExists(config_dir));
}

TEST_F(ConfigDirSecurityTest,
       FailsClosedWhenRecreatedEmptyIntermediateDirIsSwappedBeforePinning) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  base::FilePath vendor_dir =
      temp_dir_.GetPath().Append(L"recreated_empty_vendor");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(vendor_dir, kAdminOwnedPermissiveDirSddl));
  base::FilePath config_dir = vendor_dir.Append(L"Chrome Remote Desktop");
  base::FilePath aside_dir =
      temp_dir_.GetPath().Append(L"recreated_empty_vendor_aside");
  base::FilePath permissive_dir =
      temp_dir_.GetPath().Append(L"permissive_recreated_vendor");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(permissive_dir, kAdminOwnedPermissiveDirSddl));
  std::optional<uint64_t> permissive_file_id =
      GetDirectoryFileId(permissive_dir);
  ASSERT_TRUE(permissive_file_id.has_value());
  std::optional<std::wstring> permissive_sddl_before =
      GetOwnerAndDaclSddl(permissive_dir);
  ASSERT_TRUE(permissive_sddl_before.has_value());

  bool swapped = false;
  base::ScopedClosureRunner reset_create_cb(base::BindLambdaForTesting(
      [] { SetConfigDirAfterCreateDirectoryCallbackForTesting({}); }));
  SetConfigDirAfterCreateDirectoryCallbackForTesting(
      base::BindLambdaForTesting([&](const base::FilePath& path) {
        if (!swapped &&
            path.BaseName().value() == vendor_dir.BaseName().value()) {
          swapped = true;
          EXPECT_TRUE(::MoveFileExW(vendor_dir.value().c_str(),
                                    aside_dir.value().c_str(), 0));
          EXPECT_TRUE(::MoveFileExW(permissive_dir.value().c_str(),
                                    vendor_dir.value().c_str(), 0));
        }
      }));

  EXPECT_FALSE(SecureConfigDirectory(config_dir));
  EXPECT_TRUE(swapped);
  EXPECT_TRUE(base::DirectoryExists(vendor_dir));
  EXPECT_EQ(GetDirectoryFileId(vendor_dir), permissive_file_id);
  EXPECT_EQ(GetOwnerAndDaclSddl(vendor_dir), permissive_sddl_before);
  EXPECT_FALSE(base::PathExists(config_dir));
}

TEST_F(ConfigDirSecurityTest,
       FailsClosedWhenRecreatedEmptyConfigDirIsSwappedBeforePinning) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  base::FilePath config_dir =
      temp_dir_.GetPath().Append(L"recreated_empty_config");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(config_dir, kAdminOwnedDirSddl));
  base::FilePath aside_dir =
      temp_dir_.GetPath().Append(L"recreated_empty_config_aside");
  base::FilePath permissive_dir =
      temp_dir_.GetPath().Append(L"permissive_recreated_config");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(permissive_dir, kAdminOwnedPermissiveDirSddl));
  std::optional<uint64_t> permissive_file_id =
      GetDirectoryFileId(permissive_dir);
  ASSERT_TRUE(permissive_file_id.has_value());
  std::optional<std::wstring> permissive_sddl_before =
      GetOwnerAndDaclSddl(permissive_dir);
  ASSERT_TRUE(permissive_sddl_before.has_value());

  bool swapped = false;
  base::ScopedClosureRunner reset_create_cb(base::BindLambdaForTesting(
      [] { SetConfigDirAfterCreateDirectoryCallbackForTesting({}); }));
  SetConfigDirAfterCreateDirectoryCallbackForTesting(
      base::BindLambdaForTesting([&](const base::FilePath& path) {
        if (!swapped &&
            path.BaseName().value() == config_dir.BaseName().value()) {
          swapped = true;
          EXPECT_TRUE(::MoveFileExW(config_dir.value().c_str(),
                                    aside_dir.value().c_str(), 0));
          EXPECT_TRUE(::MoveFileExW(permissive_dir.value().c_str(),
                                    config_dir.value().c_str(), 0));
        }
      }));

  EXPECT_FALSE(SecureConfigDirectory(config_dir));
  EXPECT_TRUE(swapped);
  EXPECT_TRUE(base::DirectoryExists(config_dir));
  EXPECT_EQ(GetDirectoryFileId(config_dir), permissive_file_id);
  EXPECT_EQ(GetOwnerAndDaclSddl(config_dir), permissive_sddl_before);
}

TEST_F(ConfigDirSecurityTest, FailsClosedWhenStagingDirIsSwappedBeforePinning) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  base::FilePath config_dir =
      temp_dir_.GetPath().Append(L"swapped_staging_config");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(config_dir, kAdminOwnedDirSddl));
  base::FilePath host_json = config_dir.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(
      CreateFileWithSddl(host_json, "O:BAG:BAD:P(A;;GA;;;SY)(A;;GA;;;BA)"));
  ASSERT_TRUE(base::WriteFile(host_json, "host-secret"));

  base::FilePath aside_dir =
      temp_dir_.GetPath().Append(L"swapped_staging_aside");
  base::FilePath permissive_dir =
      temp_dir_.GetPath().Append(L"permissive_staging");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(permissive_dir, kAdminOwnedPermissiveDirSddl));
  std::optional<uint64_t> permissive_file_id =
      GetDirectoryFileId(permissive_dir);
  ASSERT_TRUE(permissive_file_id.has_value());
  std::optional<std::wstring> permissive_sddl_before =
      GetOwnerAndDaclSddl(permissive_dir);
  ASSERT_TRUE(permissive_sddl_before.has_value());

  bool swapped = false;
  base::FilePath swapped_staging_path;
  base::ScopedClosureRunner reset_create_cb(base::BindLambdaForTesting(
      [] { SetConfigDirAfterCreateDirectoryCallbackForTesting({}); }));
  SetConfigDirAfterCreateDirectoryCallbackForTesting(
      base::BindLambdaForTesting([&](const base::FilePath& path) {
        if (!swapped &&
            path.BaseName().value().find(L".new.") != std::wstring::npos) {
          swapped = true;
          swapped_staging_path = temp_dir_.GetPath().Append(path.BaseName());
          EXPECT_TRUE(::MoveFileExW(swapped_staging_path.value().c_str(),
                                    aside_dir.value().c_str(), 0));
          EXPECT_TRUE(::MoveFileExW(permissive_dir.value().c_str(),
                                    swapped_staging_path.value().c_str(), 0));
        }
      }));

  EXPECT_FALSE(SecureConfigDirectory(config_dir));
  EXPECT_TRUE(swapped);
  EXPECT_TRUE(base::DirectoryExists(swapped_staging_path));
  EXPECT_EQ(GetDirectoryFileId(swapped_staging_path), permissive_file_id);
  EXPECT_EQ(GetOwnerAndDaclSddl(swapped_staging_path), permissive_sddl_before);

  std::string host_contents;
  ASSERT_TRUE(base::ReadFileToString(host_json, &host_contents));
  EXPECT_EQ(host_contents, "host-secret");
}

TEST_F(ConfigDirSecurityTest,
       FailsClosedWhenStagingDirIsSwappedWithUntrustedOwner) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  std::vector<uint8_t> token_user_buf;
  PSID current_user_sid = GetCurrentProcessUserSid(&token_user_buf);
  ASSERT_NE(current_user_sid, nullptr);
  if (IsTrustedPrincipal(current_user_sid)) {
    GTEST_SKIP() << "Requires non-BA/SY TokenUser to simulate untrusted owner.";
  }

  base::FilePath config_dir =
      temp_dir_.GetPath().Append(L"swapped_untrusted_staging_config");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(config_dir, kAdminOwnedDirSddl));
  base::FilePath host_json = config_dir.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(
      CreateFileWithSddl(host_json, "O:BAG:BAD:P(A;;GA;;;SY)(A;;GA;;;BA)"));
  ASSERT_TRUE(base::WriteFile(host_json, "host-secret"));

  base::FilePath aside_dir =
      temp_dir_.GetPath().Append(L"swapped_untrusted_staging_aside");
  // Safe SY/BA-only DACL, but owned by an untrusted SID so only the
  // `trusted_owner` check rejects the swap.
  base::FilePath untrusted_dir =
      temp_dir_.GetPath().Append(L"untrusted_owner_staging");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(untrusted_dir, kAdminOwnedDirSddl));
  ASSERT_NO_FATAL_FAILURE(SetOwner(untrusted_dir, current_user_sid));
  std::optional<uint64_t> untrusted_file_id = GetDirectoryFileId(untrusted_dir);
  ASSERT_TRUE(untrusted_file_id.has_value());
  std::optional<std::wstring> untrusted_sddl_before =
      GetOwnerAndDaclSddl(untrusted_dir);
  ASSERT_TRUE(untrusted_sddl_before.has_value());

  bool swapped = false;
  base::FilePath swapped_staging_path;
  base::ScopedClosureRunner reset_create_cb(base::BindLambdaForTesting(
      [] { SetConfigDirAfterCreateDirectoryCallbackForTesting({}); }));
  SetConfigDirAfterCreateDirectoryCallbackForTesting(
      base::BindLambdaForTesting([&](const base::FilePath& path) {
        if (!swapped &&
            path.BaseName().value().find(L".new.") != std::wstring::npos) {
          swapped = true;
          swapped_staging_path = temp_dir_.GetPath().Append(path.BaseName());
          EXPECT_TRUE(::MoveFileExW(swapped_staging_path.value().c_str(),
                                    aside_dir.value().c_str(), 0));
          EXPECT_TRUE(::MoveFileExW(untrusted_dir.value().c_str(),
                                    swapped_staging_path.value().c_str(), 0));
        }
      }));

  EXPECT_FALSE(SecureConfigDirectory(config_dir));
  EXPECT_TRUE(swapped);
  EXPECT_TRUE(base::DirectoryExists(swapped_staging_path));
  EXPECT_EQ(GetDirectoryFileId(swapped_staging_path), untrusted_file_id);
  EXPECT_EQ(GetOwnerAndDaclSddl(swapped_staging_path), untrusted_sddl_before);

  std::string host_contents;
  ASSERT_TRUE(base::ReadFileToString(host_json, &host_contents));
  EXPECT_EQ(host_contents, "host-secret");
}

TEST_F(ConfigDirSecurityTest,
       FailsClosedWhenStagedConfigDirIsSwappedBeforeReopen) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  base::FilePath config_dir =
      temp_dir_.GetPath().Append(L"swapped_post_replace_config");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(config_dir, kAdminOwnedDirSddl));
  base::FilePath host_json = config_dir.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(
      CreateFileWithSddl(host_json, "O:BAG:BAD:P(A;;GA;;;SY)(A;;GA;;;BA)"));
  ASSERT_TRUE(base::WriteFile(host_json, "host-secret"));

  // Use a `BA`-owned, admin-only decoy directory so ownership and DACL checks
  // pass and only the file-object identity check catches the swap.
  base::FilePath decoy_dir =
      temp_dir_.GetPath().Append(L"decoy_post_replace_config");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(decoy_dir, kAdminOwnedDirSddl));
  base::win::ScopedHandle decoy_handle =
      OpenDirectoryWithAttributeAccess(decoy_dir);
  ASSERT_TRUE(decoy_handle.is_valid());
  std::optional<uint64_t> decoy_file_id = GetFileId(decoy_handle.Get());
  ASSERT_TRUE(decoy_file_id.has_value());

  base::FilePath aside_dir =
      temp_dir_.GetPath().Append(L"swapped_post_replace_aside");

  bool swapped = false;
  base::ScopedClosureRunner reset_move_cb(base::BindLambdaForTesting(
      [] { SetConfigDirMoveFileExCallbackForTesting({}); }));
  SetConfigDirMoveFileExCallbackForTesting(base::BindLambdaForTesting(
      [&](const wchar_t* existing, const wchar_t* new_name,
          DWORD flags) -> BOOL {
        BOOL result = ::MoveFileExW(existing, new_name, flags);
        if (result && !swapped && existing && new_name &&
            std::wstring_view(existing).find(L".new.") !=
                std::wstring_view::npos &&
            base::FilePath(new_name).BaseName().value() ==
                config_dir.BaseName().value()) {
          swapped = true;
          EXPECT_TRUE(::MoveFileExW(config_dir.value().c_str(),
                                    aside_dir.value().c_str(), 0));
          EXPECT_TRUE(::MoveFileExW(decoy_dir.value().c_str(),
                                    config_dir.value().c_str(), 0));
        }
        return result;
      }));

  EXPECT_FALSE(SecureConfigDirectory(config_dir));
  EXPECT_TRUE(swapped);
  EXPECT_EQ(GetDirectoryFileId(config_dir), decoy_file_id);

  // Confirm the decoy directory's file ID was not recorded in HKLM: a
  // subsequent run must replace it rather than keeping it in place.
  reset_move_cb.RunAndReset();
  ASSERT_TRUE(SecureConfigDirectory(config_dir));
  std::optional<uint64_t> new_file_id = GetDirectoryFileId(config_dir);
  ASSERT_TRUE(new_file_id.has_value());
  EXPECT_NE(*new_file_id, *decoy_file_id);
}

}  // namespace remoting
