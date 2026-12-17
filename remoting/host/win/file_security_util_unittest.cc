// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/win/file_security_util.h"

#include <windows.h>

#include <array>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/adapters.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback_helpers.h"
#include "base/process/process_info.h"
#include "base/strings/cstring_view.h"
#include "base/test/bind.h"
#include "base/test/file_path_reparse_point_win.h"
#include "base/types/expected.h"
#include "base/win/access_token.h"
#include "base/win/scoped_handle.h"
#include "base/win/security_descriptor.h"
#include "base/win/sid.h"
#include "remoting/host/win/security_descriptor.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace remoting {

namespace {

constexpr DWORD kShareAll =
    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
constexpr DWORD kNoFollowFlags =
    FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS;
constexpr SECURITY_INFORMATION kOwnerAndDacl =
    OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION;

constexpr wchar_t kAdminOnlySddl[] = L"O:BAG:BAD:P(A;;GA;;;SY)(A;;GA;;;BA)";
constexpr wchar_t kInheritableAdminOnlySddl[] =
    L"O:BAG:BAD:P(A;OICI;GA;;;SY)(A;OICI;GA;;;BA)";
constexpr wchar_t kDenyAdminSddl[] = L"D:P(D;;GA;;;BA)";

base::win::SecurityDescriptor SdFromSddl(base::wcstring_view sddl) {
  std::optional<base::win::SecurityDescriptor> sd =
      base::win::SecurityDescriptor::FromSddl(sddl);
  CHECK(sd.has_value());
  return std::move(*sd);
}

base::win::Sid GetCurrentUser() {
  std::optional<base::win::AccessToken> token =
      base::win::AccessToken::FromCurrentProcess();
  CHECK(token.has_value());
  return token->User();
}

// Returns an SDDL string whose owner and group are the current process user
// and whose DACL (with `dacl_flags`, e.g. `P`) grants Generic All with
// `ace_flags` (e.g. `OICI`) to `SY`, `BA`, and the current user. Setting the
// token user as owner needs no privilege, so tests using this run unelevated.
std::wstring UserOwnedSddl(std::wstring_view dacl_flags,
                           std::wstring_view ace_flags) {
  std::optional<std::wstring> user = GetCurrentUser().ToSddlString();
  CHECK(user.has_value());
  const std::wstring flags(ace_flags);
  return L"O:" + *user + L"G:" + *user + L"D:" + std::wstring(dacl_flags) +
         L"(A;" + flags + L";GA;;;SY)(A;" + flags + L";GA;;;BA)(A;" + flags +
         L";GA;;;" + *user + L")";
}

bool IsCurrentUserTrustedPrincipal() {
  const base::win::Sid user = GetCurrentUser();
  return user == base::win::Sid(base::win::WellKnownSid::kLocalSystem) ||
         user ==
             base::win::Sid(base::win::WellKnownSid::kBuiltinAdministrators);
}

bool IsPrivilegeEnabledOnProcess(const wchar_t* privilege_name) {
  std::optional<base::win::AccessToken> token =
      base::win::AccessToken::FromCurrentProcess();
  if (!token.has_value()) {
    return false;
  }
  for (const base::win::AccessToken::Privilege& privilege :
       token->Privileges()) {
    if (privilege.GetName() == privilege_name) {
      return privilege.IsEnabled();
    }
  }
  return false;
}

bool IsCurrentThreadImpersonating() {
  return base::win::AccessToken::FromCurrentThread().has_value();
}

// Returns the current process user if the test is running elevated as a
// non-BA/SY TokenUser, so that an untrusted owner can be simulated.
std::optional<base::win::Sid> GetUntrustedOwnerForTesting() {
  if (!base::IsCurrentProcessElevated() || IsCurrentUserTrustedPrincipal()) {
    return std::nullopt;
  }
  return GetCurrentUser();
}

// Sets `owner` as Owner and a protected DACL denying `BA` all access on `path`.
void ApplyDenyAdminSd(const base::FilePath& path, const base::win::Sid& owner) {
  base::win::SecurityDescriptor sd = SdFromSddl(kDenyAdminSddl);
  sd.set_owner(owner);
  ASSERT_TRUE(sd.WriteToFile(path, kOwnerAndDacl));
}

void ExpectOwnerAndProtectedDacl(const base::FilePath& path,
                                 const base::win::Sid& expected_owner) {
  std::optional<base::win::SecurityDescriptor> sd =
      base::win::SecurityDescriptor::FromFile(path, kOwnerAndDacl);
  ASSERT_TRUE(sd.has_value());
  ASSERT_TRUE(sd->owner().has_value());
  EXPECT_EQ(*sd->owner(), expected_owner);
  EXPECT_TRUE(sd->dacl_protected());
}

// Returns the owner/DACL SDDL of the object at `path`, without following a
// reparse point at `path` itself.
std::optional<std::wstring> GetOwnerAndDaclSddl(const base::FilePath& path) {
  base::win::ScopedHandle handle(
      ::CreateFileW(path.value().c_str(), READ_CONTROL, kShareAll, nullptr,
                    OPEN_EXISTING, kNoFollowFlags, nullptr));
  if (!handle.is_valid()) {
    return std::nullopt;
  }
  std::optional<base::win::SecurityDescriptor> sd =
      base::win::SecurityDescriptor::FromHandle(
          handle.Get(), base::win::SecurityObjectType::kFile, kOwnerAndDacl);
  if (!sd.has_value()) {
    return std::nullopt;
  }
  return sd->ToSddl(kOwnerAndDacl);
}

}  // namespace

class FileSecurityUtilTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    base::win::ScopedHandle root_handle(::CreateFileW(
        temp_dir_.GetPath().value().c_str(), FILE_READ_ATTRIBUTES, kShareAll,
        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    ASSERT_TRUE(root_handle.is_valid());
    std::optional<base::FilePath> canonical_temp =
        GetCanonicalPath(root_handle.Get());
    ASSERT_TRUE(canonical_temp.has_value());
    canonical_temp_ = *canonical_temp;
  }

  // Creates a directory at `name` with `sddl` and runs
  // `InspectFileSecurityDescriptor` on it with `policy`.
  void InspectNewDirectory(const wchar_t* name,
                           base::wcstring_view sddl,
                           const SecurityDescriptorPolicy& policy,
                           SecurityDescriptorInspection* out_result) {
    base::FilePath dir = temp_dir_.GetPath().Append(name);
    std::optional<base::win::SecurityDescriptor::SelfRelative> sd =
        SdFromSddl(sddl).ToSelfRelative();
    ASSERT_TRUE(sd.has_value());
    SECURITY_ATTRIBUTES sa = {sizeof(sa), sd->get(), FALSE};
    ASSERT_TRUE(::CreateDirectoryW(dir.value().c_str(), &sa));
    base::win::ScopedHandle h(::CreateFileW(
        dir.value().c_str(), READ_CONTROL | FILE_READ_ATTRIBUTES, kShareAll,
        nullptr, OPEN_EXISTING, kNoFollowFlags, nullptr));
    ASSERT_TRUE(h.is_valid());
    std::optional<SecurityDescriptorInspection> result =
        InspectFileSecurityDescriptor(h.Get(), policy);
    ASSERT_TRUE(result.has_value());
    *out_result = *result;
  }

  base::ScopedTempDir temp_dir_;
  base::FilePath canonical_temp_;
};

TEST_F(FileSecurityUtilTest, ToExtendedLengthPath) {
  auto convert = [](const wchar_t* path) {
    return ToExtendedLengthPath(base::FilePath(path));
  };
  EXPECT_EQ(convert(L"C:\\a\\b."), base::FilePath(L"\\\\?\\C:\\a\\b."));
  EXPECT_EQ(convert(L"C:\\a\\b "), base::FilePath(L"\\\\?\\C:\\a\\b "));
  EXPECT_EQ(convert(L"C:/a/b"), base::FilePath(L"\\\\?\\C:\\a\\b"));
  EXPECT_EQ(convert(L"\\\\server\\share\\a"),
            base::FilePath(L"\\\\?\\UNC\\server\\share\\a"));

  // Already-extended drive, UNC, and volume GUID paths are accepted (with
  // separators normalized).
  EXPECT_EQ(convert(L"\\\\?\\C:\\a"), base::FilePath(L"\\\\?\\C:\\a"));
  EXPECT_EQ(convert(L"\\\\?\\C:/a/b."), base::FilePath(L"\\\\?\\C:\\a\\b."));
  EXPECT_EQ(convert(L"\\\\?\\UNC\\server\\share\\a"),
            base::FilePath(L"\\\\?\\UNC\\server\\share\\a"));
  constexpr wchar_t kVolumePath[] =
      L"\\\\?\\Volume{01234567-89ab-cdef-0123-456789ABCDEF}\\a";
  EXPECT_EQ(convert(kVolumePath), base::FilePath(kVolumePath));

  // Components made only of dots/spaces other than `.` and `..` are literal
  // names in extended-length form.
  EXPECT_EQ(convert(L"C:\\a\\..."), base::FilePath(L"\\\\?\\C:\\a\\..."));
  EXPECT_EQ(convert(L"C:\\a\\.. "), base::FilePath(L"\\\\?\\C:\\a\\.. "));
  EXPECT_EQ(convert(L"\\\\?\\C:\\a\\..."),
            base::FilePath(L"\\\\?\\C:\\a\\..."));

  // Paths that cannot be safely expressed in extended-length form fail closed.
  EXPECT_FALSE(convert(L"relative\\a").has_value());
  EXPECT_FALSE(convert(L"C:\\a\\..\\b").has_value());
  EXPECT_FALSE(convert(L"C:\\a\\.\\b").has_value());
  EXPECT_FALSE(convert(L"C:\\a\\.").has_value());
  EXPECT_FALSE(convert(L"\\\\.\\C:\\a").has_value());
  EXPECT_FALSE(convert(L"\\\\\\share\\a").has_value());

  // Already-extended paths are rejected unless they are drive, UNC, or volume
  // GUID paths without `.` or `..` components.
  EXPECT_FALSE(convert(L"\\\\?\\pipe\\x").has_value());
  EXPECT_FALSE(convert(L"\\\\?\\PhysicalDrive0").has_value());
  EXPECT_FALSE(
      convert(L"\\\\?\\GLOBALROOT\\Device\\HarddiskVolume1\\a").has_value());
  EXPECT_FALSE(convert(L"\\\\?\\C:").has_value());
  EXPECT_FALSE(convert(L"\\\\?\\UNC\\\\share").has_value());
  EXPECT_FALSE(convert(L"\\\\?\\UNC\\server").has_value());
  EXPECT_FALSE(convert(L"\\\\?\\Volume{not-a-guid}\\a").has_value());
  // Volume GUIDs of the right length with a non-hex digit, a misplaced dash, a
  // wrong closing brace, or no separator after the closing brace.
  EXPECT_FALSE(
      convert(L"\\\\?\\Volume{0123456g-89ab-cdef-0123-456789abcdef}\\a")
          .has_value());
  EXPECT_FALSE(
      convert(L"\\\\?\\Volume{012345678-9ab-cdef-0123-456789abcdef}\\a")
          .has_value());
  EXPECT_FALSE(
      convert(L"\\\\?\\Volume{01234567-89ab-cdef-0123-456789abcdef)\\a")
          .has_value());
  EXPECT_FALSE(convert(L"\\\\?\\Volume{01234567-89ab-cdef-0123-456789abcdef}a")
                   .has_value());
  EXPECT_FALSE(convert(L"\\\\?\\Volume{01234567-89ab-cdef-0123-456789abcdef}")
                   .has_value());
  EXPECT_FALSE(convert(L"\\\\?\\C:\\a\\..\\b").has_value());
  EXPECT_FALSE(convert(L"\\\\?\\C:\\a\\.\\b").has_value());
  EXPECT_FALSE(convert(L"\\\\?\\C:\\a\\.").has_value());
  EXPECT_FALSE(convert(L"\\\\?\\UNC\\server\\share\\..").has_value());
}

TEST_F(FileSecurityUtilTest, CanonicalPathResolutionAndVerification) {
  base::FilePath real_dir = temp_dir_.GetPath().Append(L"real_dir");
  ASSERT_TRUE(base::CreateDirectory(real_dir));

  base::FilePath junction_dir = temp_dir_.GetPath().Append(L"junction_dir");
  ASSERT_TRUE(base::CreateDirectory(junction_dir));
  std::optional<base::test::FilePathReparsePoint> rp =
      base::test::FilePathReparsePoint::Create(junction_dir, real_dir);
  ASSERT_TRUE(rp.has_value());

  // Opening `junction_dir` WITHOUT `FILE_FLAG_OPEN_REPARSE_POINT` resolves to
  // `real_dir`'s canonical path.
  base::win::ScopedHandle resolved_handle(::CreateFileW(
      junction_dir.value().c_str(), FILE_READ_ATTRIBUTES, kShareAll, nullptr,
      OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
  ASSERT_TRUE(resolved_handle.is_valid());

  std::optional<base::FilePath> canonical_real =
      GetCanonicalPath(resolved_handle.Get());
  ASSERT_TRUE(canonical_real.has_value());
  EXPECT_EQ(*canonical_real, canonical_temp_.Append(L"real_dir"));
  EXPECT_TRUE(IsExpectedCanonicalPath(resolved_handle.Get(), *canonical_real));
  EXPECT_FALSE(IsExpectedCanonicalPath(
      resolved_handle.Get(), canonical_real->DirName().Append(L"other_dir")));
}

TEST_F(FileSecurityUtilTest, InspectFileSecurityDescriptor_OwnerAndDaclChecks) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  SecurityDescriptorInspection result;
  ASSERT_NO_FATAL_FAILURE(
      InspectNewDirectory(L"strict", kAdminOnlySddl, {}, &result));
  EXPECT_TRUE(result.trusted_owner);
  EXPECT_TRUE(result.safe_dacl);

  ASSERT_NO_FATAL_FAILURE(InspectNewDirectory(
      L"permissive", L"O:BAG:BAD:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GW;;;BU)", {},
      &result));
  EXPECT_TRUE(result.trusted_owner);
  EXPECT_FALSE(result.safe_dacl);
}

TEST_F(FileSecurityUtilTest,
       InspectFileSecurityDescriptor_UserOwnerIsUntrusted) {
  if (IsCurrentUserTrustedPrincipal()) {
    GTEST_SKIP() << "Requires a TokenUser other than SY/BA.";
  }
  std::optional<std::wstring> user = GetCurrentUser().ToSddlString();
  ASSERT_TRUE(user.has_value());

  // The token user is not trusted as owner, even when it is a member of `BA`.
  // Setting the token user as owner needs no privilege, so this runs
  // unelevated. The user is granted only `SYNCHRONIZE` (which `CreateFileW`
  // always requests), and that is within `allowed_non_admin_mask`, so the DACL
  // itself is safe.
  const std::wstring sddl = L"O:" + *user +
                            L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;0x100000;;;" +
                            *user + L")";
  SecurityDescriptorInspection result;
  ASSERT_NO_FATAL_FAILURE(InspectNewDirectory(
      L"user_owned", sddl, {.allowed_non_admin_mask = SYNCHRONIZE}, &result));
  EXPECT_FALSE(result.trusted_owner);
  EXPECT_TRUE(result.safe_dacl);
}

// The SDDLs below have no `O:` component, so Owner defaults to the creating
// token's default owner (which depends on the bot's elevation and policy).
// Owner trust is covered by the tests above; these cases only check the DACL.
// Each DACL also grants the current user `SYNCHRONIZE` (which `CreateFileW`
// always requests) and every policy allows it, so the test runs unelevated
// without changing any expected result.
TEST_F(FileSecurityUtilTest, InspectFileSecurityDescriptor_DaclEdgeCases) {
  std::optional<std::wstring> user = GetCurrentUser().ToSddlString();
  ASSERT_TRUE(user.has_value());
  auto with_user_synchronize = [&](std::wstring_view dacl) {
    return std::wstring(dacl) + L"(A;;0x100000;;;" + *user + L")";
  };

  SecurityDescriptorInspection result;

  // Any deny ACE makes the DACL unsafe, whether it targets a broad principal,
  // a narrower one such as `LOCAL SERVICE`, or only applies to children.
  ASSERT_NO_FATAL_FAILURE(InspectNewDirectory(
      L"deny_world",
      with_user_synchronize(L"D:P(D;;0x2;;;WD)(A;;GA;;;SY)(A;;GA;;;BA)"),
      {.allowed_non_admin_mask = SYNCHRONIZE}, &result));
  EXPECT_FALSE(result.safe_dacl);
  ASSERT_NO_FATAL_FAILURE(InspectNewDirectory(
      L"deny_local_service",
      with_user_synchronize(L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(D;;GA;;;LS)"),
      {.allowed_non_admin_mask = SYNCHRONIZE}, &result));
  EXPECT_FALSE(result.safe_dacl);
  ASSERT_NO_FATAL_FAILURE(InspectNewDirectory(
      L"deny_users_inherit_only",
      with_user_synchronize(L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(D;OICIIO;GA;;;BU)"),
      {.allowed_non_admin_mask = SYNCHRONIZE}, &result));
  EXPECT_FALSE(result.safe_dacl);

  // A NULL DACL grants Everyone full access.
  ASSERT_NO_FATAL_FAILURE(
      InspectNewDirectory(L"null_dacl", L"D:NO_ACCESS_CONTROL",
                          {.allowed_non_admin_mask = SYNCHRONIZE}, &result));
  EXPECT_FALSE(result.safe_dacl);

  // An inherit-only `CREATOR OWNER` ACE is only ignored when allowed.
  const std::wstring creator_owner_sddl =
      with_user_synchronize(L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;OICIIO;GA;;;CO)");
  ASSERT_NO_FATAL_FAILURE(
      InspectNewDirectory(L"creator_owner_allowed", creator_owner_sddl,
                          {.allow_inherit_only_creator_owner = true,
                           .allowed_non_admin_mask = SYNCHRONIZE},
                          &result));
  EXPECT_TRUE(result.safe_dacl);
  ASSERT_NO_FATAL_FAILURE(
      InspectNewDirectory(L"creator_owner_denied", creator_owner_sddl,
                          {.allowed_non_admin_mask = SYNCHRONIZE}, &result));
  EXPECT_FALSE(result.safe_dacl);

  // Non-admin read access is only accepted within `allowed_non_admin_mask`.
  const std::wstring user_read_sddl =
      with_user_synchronize(L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;FR;;;AU)");
  ASSERT_NO_FATAL_FAILURE(InspectNewDirectory(
      L"user_read_allowed", user_read_sddl,
      {.allowed_non_admin_mask = FILE_GENERIC_READ | SYNCHRONIZE}, &result));
  EXPECT_TRUE(result.safe_dacl);
  ASSERT_NO_FATAL_FAILURE(
      InspectNewDirectory(L"user_read_denied", user_read_sddl,
                          {.allowed_non_admin_mask = SYNCHRONIZE}, &result));
  EXPECT_FALSE(result.safe_dacl);

  // `TrustedInstaller` is only treated as trusted when allowed.
  const std::wstring trusted_installer_sddl = with_user_synchronize(
      L"D:P(A;;GA;;;SY)(A;;GA;;;BA)"
      L"(A;;GA;;;S-1-5-80-956008885-3418522649-1831038044-1853292631-"
      L"2271478464)");
  ASSERT_NO_FATAL_FAILURE(InspectNewDirectory(
      L"ti_allowed", trusted_installer_sddl,
      {.allow_trusted_installer = true, .allowed_non_admin_mask = SYNCHRONIZE},
      &result));
  EXPECT_TRUE(result.safe_dacl);
  ASSERT_NO_FATAL_FAILURE(
      InspectNewDirectory(L"ti_denied", trusted_installer_sddl,
                          {.allowed_non_admin_mask = SYNCHRONIZE}, &result));
  EXPECT_FALSE(result.safe_dacl);
}

TEST_F(FileSecurityUtilTest,
       OpenEntryNoFollow_OpensDeniedEntryWithThreadScopedPrivileges) {
  std::optional<base::win::Sid> untrusted_owner = GetUntrustedOwnerForTesting();
  if (!untrusted_owner.has_value()) {
    GTEST_SKIP() << "Requires an elevated, non-BA/SY TokenUser.";
  }

  const bool backup_before = IsPrivilegeEnabledOnProcess(SE_BACKUP_NAME);
  const bool restore_before = IsPrivilegeEnabledOnProcess(SE_RESTORE_NAME);

  base::FilePath denied_dir = temp_dir_.GetPath().Append(L"denied_dir");
  ASSERT_TRUE(base::CreateDirectory(denied_dir));
  const base::win::SecurityDescriptor target_sd =
      SdFromSddl(kInheritableAdminOnlySddl);

  // Restore an admin-owned SD on failure so `ScopedTempDir` can clean up.
  base::ScopedClosureRunner restore_sd(base::BindLambdaForTesting([&] {
    base::expected<base::win::ScopedHandle, DWORD> h = OpenEntryNoFollow(
        denied_dir, WRITE_DAC | WRITE_OWNER | FILE_READ_ATTRIBUTES, kShareAll,
        PrivilegedRetry::kBackupRestore);
    if (h.has_value()) {
      WriteNonPropagatingSecurityDescriptor(h->Get(), target_sd);
    }
  }));

  ASSERT_NO_FATAL_FAILURE(ApplyDenyAdminSd(denied_dir, *untrusted_owner));

  constexpr DWORD kAccess = WRITE_DAC | WRITE_OWNER | READ_CONTROL;

  // Without the privileged retry, the DACL denies access.
  base::expected<base::win::ScopedHandle, DWORD> handle = OpenEntryNoFollow(
      denied_dir, kAccess, FILE_SHARE_READ, PrivilegedRetry::kDisabled);
  ASSERT_FALSE(handle.has_value());
  EXPECT_EQ(handle.error(), static_cast<DWORD>(ERROR_ACCESS_DENIED));

  handle = OpenEntryNoFollow(denied_dir, kAccess, FILE_SHARE_READ,
                             PrivilegedRetry::kBackupRestore);
  ASSERT_TRUE(handle.has_value()) << handle.error();
  EXPECT_FALSE(IsCurrentThreadImpersonating());
  EXPECT_EQ(IsPrivilegeEnabledOnProcess(SE_BACKUP_NAME), backup_before);
  EXPECT_EQ(IsPrivilegeEnabledOnProcess(SE_RESTORE_NAME), restore_before);

  ASSERT_TRUE(WriteNonPropagatingSecurityDescriptor(handle->Get(), target_sd));
  handle->Close();
  ASSERT_NO_FATAL_FAILURE(ExpectOwnerAndProtectedDacl(
      denied_dir,
      base::win::Sid(base::win::WellKnownSid::kBuiltinAdministrators)));
}

TEST_F(FileSecurityUtilTest,
       OpenEntryNoFollow_SkipsPrivilegedRetryWhenImpersonating) {
  if (IsCurrentUserTrustedPrincipal()) {
    GTEST_SKIP() << "Requires a TokenUser other than SY/BA.";
  }
  std::optional<std::wstring> user = GetCurrentUser().ToSddlString();
  ASSERT_TRUE(user.has_value());

  // A directory owned by the current user whose DACL denies it `WRITE_OWNER`
  // (and grants nothing to `BA`), so opening it for `WRITE_OWNER` fails with
  // `ERROR_ACCESS_DENIED` elevated or not, while the owner can still delete it.
  const std::wstring sddl =
      L"O:" + *user + L"D:P(D;;WO;;;" + *user + L")(A;;GA;;;" + *user + L")";
  std::optional<base::win::SecurityDescriptor::SelfRelative> sd =
      SdFromSddl(sddl).ToSelfRelative();
  ASSERT_TRUE(sd.has_value());
  SECURITY_ATTRIBUTES sa = {sizeof(sa), sd->get(), FALSE};
  base::FilePath dir = temp_dir_.GetPath().Append(L"no_write_owner");
  ASSERT_TRUE(::CreateDirectoryW(dir.value().c_str(), &sa));

  base::expected<base::win::ScopedHandle, DWORD> handle = OpenEntryNoFollow(
      dir, WRITE_OWNER, FILE_SHARE_READ, PrivilegedRetry::kDisabled);
  ASSERT_FALSE(handle.has_value());
  ASSERT_EQ(handle.error(), static_cast<DWORD>(ERROR_ACCESS_DENIED));

  ASSERT_TRUE(::ImpersonateSelf(SecurityImpersonation));
  // Revert even if an assertion fails so the shared test thread does not stay
  // impersonating.
  base::ScopedClosureRunner revert(
      base::BindLambdaForTesting([] { CHECK(::RevertToSelf()); }));

  handle = OpenEntryNoFollow(dir, WRITE_OWNER, FILE_SHARE_READ,
                             PrivilegedRetry::kBackupRestore);
  ASSERT_FALSE(handle.has_value());
  EXPECT_EQ(handle.error(), static_cast<DWORD>(ERROR_ACCESS_DENIED));
  // The caller's impersonation is left in place rather than replaced and
  // reverted.
  EXPECT_TRUE(IsCurrentThreadImpersonating());
}

TEST_F(FileSecurityUtilTest, OpenEntryNoFollow_OpensFinalReparsePointItself) {
  base::FilePath real_dir = temp_dir_.GetPath().Append(L"real_dir");
  ASSERT_TRUE(base::CreateDirectory(real_dir));
  base::FilePath junction_dir = temp_dir_.GetPath().Append(L"junction_dir");
  ASSERT_TRUE(base::CreateDirectory(junction_dir));
  std::optional<base::test::FilePathReparsePoint> rp =
      base::test::FilePathReparsePoint::Create(junction_dir, real_dir);
  ASSERT_TRUE(rp.has_value());

  base::expected<base::win::ScopedHandle, DWORD> handle =
      OpenEntryNoFollow(junction_dir, FILE_READ_ATTRIBUTES, kShareAll,
                        PrivilegedRetry::kDisabled);
  ASSERT_TRUE(handle.has_value()) << handle.error();

  BY_HANDLE_FILE_INFORMATION info = {};
  ASSERT_TRUE(::GetFileInformationByHandle(handle->Get(), &info));
  EXPECT_NE(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT, 0u);
  EXPECT_EQ(GetCanonicalPath(handle->Get()),
            canonical_temp_.Append(L"junction_dir"));
}

TEST_F(FileSecurityUtilTest, OpenEntryNoFollow_OpensTrailingDotName) {
  // A name with a trailing dot, which Win32 path normalization would strip.
  const base::FilePath trailing_dot = temp_dir_.GetPath().Append(L"file.");
  std::optional<base::FilePath> long_trailing_dot =
      ToExtendedLengthPath(trailing_dot);
  ASSERT_TRUE(long_trailing_dot.has_value());
  // `ScopedTempDir` cannot remove a trailing-dot name.
  base::ScopedClosureRunner remove_trailing_dot(base::BindLambdaForTesting(
      [&] { ::DeleteFileW(long_trailing_dot->value().c_str()); }));
  {
    base::win::ScopedHandle h(
        ::CreateFileW(long_trailing_dot->value().c_str(), GENERIC_WRITE, 0,
                      nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
    ASSERT_TRUE(h.is_valid());
  }
  ASSERT_FALSE(base::PathExists(temp_dir_.GetPath().Append(L"file")));

  base::expected<base::win::ScopedHandle, DWORD> handle =
      OpenEntryNoFollow(trailing_dot, FILE_READ_ATTRIBUTES, kShareAll,
                        PrivilegedRetry::kDisabled);
  ASSERT_TRUE(handle.has_value()) << handle.error();
  EXPECT_EQ(GetCanonicalPath(handle->Get()), canonical_temp_.Append(L"file."));
}

TEST_F(FileSecurityUtilTest, OpenEntryNoFollow_OpensPathLongerThanMaxPath) {
  std::optional<base::FilePath> long_dir =
      ToExtendedLengthPath(temp_dir_.GetPath());
  ASSERT_TRUE(long_dir.has_value());
  std::vector<base::FilePath> created_dirs;
  // `ScopedTempDir` may not be able to remove paths longer than `MAX_PATH`.
  base::ScopedClosureRunner remove_long_dirs(base::BindLambdaForTesting([&] {
    for (const base::FilePath& dir : base::Reversed(created_dirs)) {
      ::RemoveDirectoryW(dir.value().c_str());
    }
  }));

  const std::wstring segment(60, L'd');
  base::FilePath relative;
  for (int i = 0; i < 5; ++i) {
    *long_dir = long_dir->Append(segment);
    relative = relative.Append(segment);
    ASSERT_TRUE(::CreateDirectoryW(long_dir->value().c_str(), nullptr));
    created_dirs.push_back(*long_dir);
  }
  const base::FilePath long_path = temp_dir_.GetPath().Append(relative);
  ASSERT_GT(long_path.value().size(), static_cast<size_t>(MAX_PATH));

  base::expected<base::win::ScopedHandle, DWORD> handle = OpenEntryNoFollow(
      long_path, FILE_READ_ATTRIBUTES, kShareAll, PrivilegedRetry::kDisabled);
  ASSERT_TRUE(handle.has_value()) << handle.error();
  EXPECT_EQ(GetCanonicalPath(handle->Get()), canonical_temp_.Append(relative));
}

TEST_F(FileSecurityUtilTest, OpenEntryNoFollow_ReportsErrors) {
  base::expected<base::win::ScopedHandle, DWORD> handle = OpenEntryNoFollow(
      temp_dir_.GetPath().Append(L"missing"), FILE_READ_ATTRIBUTES, kShareAll,
      PrivilegedRetry::kDisabled);
  ASSERT_FALSE(handle.has_value());
  EXPECT_EQ(handle.error(), static_cast<DWORD>(ERROR_FILE_NOT_FOUND));

  handle = OpenEntryNoFollow(base::FilePath(L"relative"), FILE_READ_ATTRIBUTES,
                             kShareAll, PrivilegedRetry::kDisabled);
  ASSERT_FALSE(handle.has_value());
  EXPECT_EQ(handle.error(), static_cast<DWORD>(ERROR_INVALID_NAME));

  // Non-filesystem `\\?\` paths are rejected before any open is attempted.
  handle =
      OpenEntryNoFollow(base::FilePath(L"\\\\?\\pipe\\x"), FILE_READ_ATTRIBUTES,
                        kShareAll, PrivilegedRetry::kDisabled);
  ASSERT_FALSE(handle.has_value());
  EXPECT_EQ(handle.error(), static_cast<DWORD>(ERROR_INVALID_NAME));
}

TEST_F(FileSecurityUtilTest,
       WriteNonPropagatingSecurityDescriptor_ProtectsDaclAndSkipsChildren) {
  base::FilePath dir = temp_dir_.GetPath().Append(L"dir");
  ASSERT_TRUE(base::CreateDirectory(dir));
  base::FilePath child = dir.Append(L"child.json");
  ASSERT_TRUE(base::WriteFile(child, "data"));
  std::optional<std::wstring> child_sddl_before = GetOwnerAndDaclSddl(child);
  ASSERT_TRUE(child_sddl_before.has_value());

  // An unprotected, inheritable SD is still written as protected, and is not
  // propagated to the existing child. The inheritable `LOCAL SERVICE` ACE is
  // not present on the temp directory, so a propagating write would change
  // the child's DACL.
  base::win::ScopedHandle handle(
      ::CreateFileW(dir.value().c_str(), WRITE_DAC | WRITE_OWNER, kShareAll,
                    nullptr, OPEN_EXISTING, kNoFollowFlags, nullptr));
  ASSERT_TRUE(handle.is_valid());
  ASSERT_TRUE(WriteNonPropagatingSecurityDescriptor(
      handle.Get(),
      SdFromSddl(UserOwnedSddl(L"", L"OICI") + L"(A;OICI;FR;;;LS)")));
  handle.Close();

  ASSERT_NO_FATAL_FAILURE(ExpectOwnerAndProtectedDacl(dir, GetCurrentUser()));
  EXPECT_EQ(GetOwnerAndDaclSddl(child), child_sddl_before);
}

TEST_F(FileSecurityUtilTest,
       WriteNonPropagatingSecurityDescriptor_RejectsIncompleteSd) {
  base::FilePath dir = temp_dir_.GetPath().Append(L"dir");
  ASSERT_TRUE(base::CreateDirectory(dir));
  std::optional<std::wstring> sddl_before = GetOwnerAndDaclSddl(dir);
  ASSERT_TRUE(sddl_before.has_value());

  base::win::ScopedHandle handle(::CreateFileW(
      dir.value().c_str(), WRITE_DAC | WRITE_OWNER | READ_CONTROL, kShareAll,
      nullptr, OPEN_EXISTING, kNoFollowFlags, nullptr));
  ASSERT_TRUE(handle.is_valid());

  // No DACL (which would grant Everyone full access). The SDs below use the
  // current user as owner/group, which the token can always assign, so the
  // writes could only fail because of the fail-closed checks, even unelevated.
  std::optional<std::wstring> user = GetCurrentUser().ToSddlString();
  ASSERT_TRUE(user.has_value());
  const std::wstring owner = L"O:" + *user;
  const std::wstring group = L"G:" + *user;
  const std::wstring dacl = L"D:(A;;GA;;;" + *user + L")";
  EXPECT_FALSE(WriteNonPropagatingSecurityDescriptor(
      handle.Get(), SdFromSddl(owner + group)));
  // NULL DACL (which would grant Everyone full access).
  const std::wstring null_dacl_sddl = owner + group + L"D:NO_ACCESS_CONTROL";
  EXPECT_FALSE(WriteNonPropagatingSecurityDescriptor(
      handle.Get(), SdFromSddl(null_dacl_sddl)));
  // Missing owner or group.
  EXPECT_FALSE(WriteNonPropagatingSecurityDescriptor(handle.Get(),
                                                     SdFromSddl(group + dacl)));
  EXPECT_FALSE(WriteNonPropagatingSecurityDescriptor(handle.Get(),
                                                     SdFromSddl(owner + dacl)));
  handle.Close();

  EXPECT_EQ(GetOwnerAndDaclSddl(dir), sddl_before);

  // `ApplyNonPropagatingSdToVerifiedPath()` fails closed the same way.
  EXPECT_FALSE(ApplyNonPropagatingSdToVerifiedPath(
      dir, canonical_temp_.Append(L"dir"), kShareAll,
      SdFromSddl(null_dacl_sddl)));
  EXPECT_EQ(GetOwnerAndDaclSddl(dir), sddl_before);
}

TEST_F(FileSecurityUtilTest, ApplyNonPropagatingSdToVerifiedPath_AppliesSd) {
  base::FilePath dir = temp_dir_.GetPath().Append(L"dir");
  ASSERT_TRUE(base::CreateDirectory(dir));

  EXPECT_TRUE(ApplyNonPropagatingSdToVerifiedPath(
      dir, canonical_temp_.Append(L"dir"), kShareAll,
      SdFromSddl(UserOwnedSddl(L"P", L"OICI"))));
  ASSERT_NO_FATAL_FAILURE(ExpectOwnerAndProtectedDacl(dir, GetCurrentUser()));
}

TEST_F(FileSecurityUtilTest,
       ApplyNonPropagatingSdToVerifiedPath_RejectsRedirectedAndLinkedEntries) {
  // The SD is owned by the current user so that, if a rejection check were
  // missing, the write would succeed (and be detected below) even unelevated.
  const base::win::SecurityDescriptor sd = SdFromSddl(UserOwnedSddl(L"P", L""));

  base::FilePath real_dir = temp_dir_.GetPath().Append(L"real_dir");
  ASSERT_TRUE(base::CreateDirectory(real_dir));
  base::FilePath real_file = real_dir.Append(L"file.json");
  ASSERT_TRUE(base::WriteFile(real_file, "data"));

  base::FilePath junction_dir = temp_dir_.GetPath().Append(L"junction_dir");
  ASSERT_TRUE(base::CreateDirectory(junction_dir));
  std::optional<base::test::FilePathReparsePoint> rp =
      base::test::FilePathReparsePoint::Create(junction_dir, real_dir);
  ASSERT_TRUE(rp.has_value());

  std::optional<std::wstring> real_file_sddl = GetOwnerAndDaclSddl(real_file);
  ASSERT_TRUE(real_file_sddl.has_value());
  std::optional<std::wstring> junction_sddl = GetOwnerAndDaclSddl(junction_dir);
  ASSERT_TRUE(junction_sddl.has_value());

  // A parent component that is a junction resolves outside the expected tree.
  EXPECT_FALSE(ApplyNonPropagatingSdToVerifiedPath(
      junction_dir.Append(L"file.json"),
      canonical_temp_.Append(L"junction_dir").Append(L"file.json"), kShareAll,
      sd));
  EXPECT_EQ(GetOwnerAndDaclSddl(real_file), real_file_sddl);

  // The reparse point itself is rejected.
  EXPECT_FALSE(ApplyNonPropagatingSdToVerifiedPath(
      junction_dir, canonical_temp_.Append(L"junction_dir"), kShareAll, sd));
  EXPECT_EQ(GetOwnerAndDaclSddl(junction_dir), junction_sddl);

  // A hard link to a file elsewhere is rejected even though its canonical path
  // matches.
  base::FilePath hard_link = temp_dir_.GetPath().Append(L"link.json");
  ASSERT_TRUE(base::CreateWinHardLink(hard_link, real_file));
  EXPECT_FALSE(ApplyNonPropagatingSdToVerifiedPath(
      hard_link, canonical_temp_.Append(L"link.json"), kShareAll, sd));
  EXPECT_EQ(GetOwnerAndDaclSddl(real_file), real_file_sddl);
}

TEST_F(FileSecurityUtilTest, IsDescendantPath_MatchesAndRejectsPaths) {
  const base::FilePath root = temp_dir_.GetPath();
  EXPECT_TRUE(IsDescendantPath(root, root.Append(L"a").Append(L"b.json")));
  EXPECT_TRUE(IsDescendantPath(base::FilePath(root.value() + L"\\"),
                               root.Append(L"A").Append(L"B.JSON")));
  EXPECT_TRUE(IsDescendantPath(base::FilePath(L"C:\\"),
                               base::FilePath(L"c:\\ProgramData\\host.json")));
  EXPECT_FALSE(IsDescendantPath(root, root));
  EXPECT_FALSE(
      IsDescendantPath(root, base::FilePath(root.value() + L"_sibling\\a")));
  EXPECT_FALSE(IsDescendantPath(
      root, base::FilePath(root.value() + L"\\a\\..\\b.json")));
  EXPECT_FALSE(IsDescendantPath(
      root, base::FilePath(root.value() + L"\\host.json::$DATA")));
  EXPECT_FALSE(IsDescendantPath(base::FilePath(L"\\\\.\\pipe\\test"),
                                base::FilePath(L"\\\\.\\pipe\\test\\sub")));

  // System-level junction root (simulating redirected `%ProgramData%`) matches
  // descendants addressed via the junction's real target path.
  const base::FilePath target_root = root.Append(L"RealRoot");
  ASSERT_TRUE(base::CreateDirectory(target_root));
  const base::FilePath junction_root = root.Append(L"JunctionRoot");
  ASSERT_TRUE(base::CreateDirectory(junction_root));
  std::optional<base::test::FilePathReparsePoint> rp =
      base::test::FilePathReparsePoint::Create(junction_root, target_root);
  ASSERT_TRUE(rp.has_value());
  EXPECT_TRUE(IsDescendantPath(junction_root,
                               target_root.Append(L"Google").Append(L"h")));

  // Unrelated UNC candidate is rejected without probing the network.
  EXPECT_FALSE(IsDescendantPath(
      root, base::FilePath(L"\\\\nonexistent.invalid\\share\\a\\b")));

  // 8.3 short-name root prefix with a non-existent descendant still matches
  // when short names are enabled on the test volume.
  const base::FilePath long_root = root.Append(L"LongProgramDataRoot");
  ASSERT_TRUE(base::CreateDirectory(long_root));
  std::wstring short_root_buf(MAX_PATH, L'\0');
  DWORD short_len =
      ::GetShortPathNameW(long_root.value().c_str(), short_root_buf.data(),
                          static_cast<DWORD>(short_root_buf.size()));
  if (short_len >= short_root_buf.size()) {
    short_root_buf.resize(short_len);
    short_len =
        ::GetShortPathNameW(long_root.value().c_str(), short_root_buf.data(),
                            static_cast<DWORD>(short_root_buf.size()));
  }
  if (short_len > 0 && short_len < short_root_buf.size()) {
    short_root_buf.resize(short_len);
    EXPECT_TRUE(IsDescendantPath(long_root, base::FilePath(short_root_buf)
                                                .Append(L"MissingSubdir")
                                                .Append(L"host.json")));
  }
}

TEST_F(FileSecurityUtilTest,
       VerifyAndPinConfigDir_RejectsInvalidAndMissingPaths) {
  const base::FilePath root = temp_dir_.GetPath();

  // Missing directory returns `kNotFound`.
  base::expected<PinnedDirectoryChain, ReadConfigFileError> result =
      VerifyAndPinConfigDir(root.Append(L"Missing"), root);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), ReadConfigFileError::kNotFound);

  // Path equal to or outside `trusted_root` returns `kSecurityViolation`.
  result = VerifyAndPinConfigDir(root, root);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), ReadConfigFileError::kSecurityViolation);

  result = VerifyAndPinConfigDir(base::FilePath(root.value() + L"_other\\dir"),
                                 root);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), ReadConfigFileError::kSecurityViolation);

  // Invalid components (`..` / ADS) return `kSecurityViolation`.
  result =
      VerifyAndPinConfigDir(base::FilePath(root.value() + L"\\a\\..\\b"), root);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), ReadConfigFileError::kSecurityViolation);

  // Regular file passed as `config_dir` returns `kSecurityViolation`.
  const base::FilePath regular_file = root.Append(L"not_a_dir.txt");
  ASSERT_TRUE(base::WriteFile(regular_file, "file"));
  result = VerifyAndPinConfigDir(regular_file, root);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), ReadConfigFileError::kSecurityViolation);

  // Regular file passed as `trusted_root` returns `kSecurityViolation`.
  result = VerifyAndPinConfigDir(regular_file.Append(L"child"), regular_file);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), ReadConfigFileError::kSecurityViolation);

  // Unrelated UNC path is rejected without probing the network.
  result = VerifyAndPinConfigDir(
      base::FilePath(L"\\\\nonexistent.invalid\\share\\dir"), root);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), ReadConfigFileError::kSecurityViolation);

  // 8.3 short-name root prefix with a non-existent descendant returns
  // `kNotFound` rather than `kSecurityViolation`.
  const base::FilePath long_root = root.Append(L"LongTrustedRootDir");
  ASSERT_TRUE(base::CreateDirectory(long_root));
  std::wstring short_root_buf(MAX_PATH, L'\0');
  DWORD short_len =
      ::GetShortPathNameW(long_root.value().c_str(), short_root_buf.data(),
                          static_cast<DWORD>(short_root_buf.size()));
  if (short_len >= short_root_buf.size()) {
    short_root_buf.resize(short_len);
    short_len =
        ::GetShortPathNameW(long_root.value().c_str(), short_root_buf.data(),
                            static_cast<DWORD>(short_root_buf.size()));
  }
  if (short_len > 0 && short_len < short_root_buf.size()) {
    short_root_buf.resize(short_len);
    result = VerifyAndPinConfigDir(
        base::FilePath(short_root_buf).Append(L"MissingSubdir"), long_root);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), ReadConfigFileError::kNotFound);
  }
}

TEST_F(FileSecurityUtilTest, VerifyAndPinConfigDir_ValidatesAndPinsChain) {
  std::optional<base::win::Sid> untrusted_owner = GetUntrustedOwnerForTesting();
  if (!untrusted_owner.has_value()) {
    GTEST_SKIP() << "Requires an elevated, non-BA/SY TokenUser.";
  }

  auto create_dir_sddl = [](const base::FilePath& path,
                            base::wcstring_view sddl) {
    std::optional<base::win::SecurityDescriptor::SelfRelative> rel =
        SdFromSddl(sddl).ToSelfRelative();
    ASSERT_TRUE(rel.has_value());
    SECURITY_ATTRIBUTES sa = {sizeof(sa), rel->get(), FALSE};
    ASSERT_TRUE(::CreateDirectoryW(path.value().c_str(), &sa));
  };

  // Valid admin-owned intermediate + leaf chain succeeds and blocks DELETE
  // opens while pinned.
  const base::FilePath parent = temp_dir_.GetPath().Append(L"Google");
  ASSERT_NO_FATAL_FAILURE(
      create_dir_sddl(parent, kHostConfigIntermediateDirSddl));
  const base::FilePath leaf = parent.Append(L"Chrome Remote Desktop");
  ASSERT_NO_FATAL_FAILURE(create_dir_sddl(leaf, kHostConfigDirSddl));

  base::expected<PinnedDirectoryChain, ReadConfigFileError> pinned =
      VerifyAndPinConfigDir(leaf, temp_dir_.GetPath());
  ASSERT_TRUE(pinned.has_value());
  EXPECT_EQ(pinned->handles.size(), 2u);
  EXPECT_EQ(pinned->canonical_dir,
            canonical_temp_.Append(L"Google").Append(L"Chrome Remote Desktop"));

  // While pinned, conflicting DELETE opens on both leaf and intermediate parent
  // must fail with sharing violation.
  base::win::ScopedHandle delete_handle(::CreateFileW(
      leaf.value().c_str(), DELETE, kShareAll, nullptr, OPEN_EXISTING,
      FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
  EXPECT_FALSE(delete_handle.is_valid());
  EXPECT_EQ(::GetLastError(), static_cast<DWORD>(ERROR_SHARING_VIOLATION));

  base::win::ScopedHandle parent_delete_handle(::CreateFileW(
      parent.value().c_str(), DELETE, kShareAll, nullptr, OPEN_EXISTING,
      FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
  EXPECT_FALSE(parent_delete_handle.is_valid());
  EXPECT_EQ(::GetLastError(), static_cast<DWORD>(ERROR_SHARING_VIOLATION));
  pinned.value().handles.clear();

  // Existing DELETE handle causes `kTransientError`.
  delete_handle.Set(::CreateFileW(
      leaf.value().c_str(), DELETE, kShareAll, nullptr, OPEN_EXISTING,
      FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
  ASSERT_TRUE(delete_handle.is_valid());
  base::expected<PinnedDirectoryChain, ReadConfigFileError> locked =
      VerifyAndPinConfigDir(leaf, temp_dir_.GetPath());
  ASSERT_FALSE(locked.has_value());
  EXPECT_EQ(locked.error(), ReadConfigFileError::kTransientError);
  delete_handle.Close();

  // System-level junction `trusted_root` (simulating redirected
  // `%ProgramData%`) is resolved and pins descendants below the canonical root.
  const base::FilePath junction_root =
      temp_dir_.GetPath().Append(L"ProgramDataJunction");
  ASSERT_TRUE(base::CreateDirectory(junction_root));
  std::optional<base::test::FilePathReparsePoint> root_rp =
      base::test::FilePathReparsePoint::Create(junction_root,
                                               temp_dir_.GetPath());
  ASSERT_TRUE(root_rp.has_value());
  base::expected<PinnedDirectoryChain, ReadConfigFileError> via_junction_root =
      VerifyAndPinConfigDir(
          junction_root.Append(L"Google").Append(L"Chrome Remote Desktop"),
          junction_root);
  ASSERT_TRUE(via_junction_root.has_value());
  EXPECT_EQ(via_junction_root->handles.size(), 2u);
  EXPECT_EQ(via_junction_root->canonical_dir,
            canonical_temp_.Append(L"Google").Append(L"Chrome Remote Desktop"));
  via_junction_root->handles.clear();

  // Admin-owned intermediate granting non-admin `FILE_ADD_SUBDIRECTORY` without
  // delete/delete-child/ACL-write rights satisfies `kAncestorDirPolicy`.
  const base::FilePath shared_parent =
      temp_dir_.GetPath().Append(L"SharedVendor");
  ASSERT_NO_FATAL_FAILURE(create_dir_sddl(
      shared_parent,
      L"O:BAG:BAD:P(A;OICI;GA;;;SY)(A;OICI;GA;;;BA)(A;;0x001200AD;;;BU)"));
  const base::FilePath shared_leaf =
      shared_parent.Append(L"Chrome Remote Desktop");
  ASSERT_NO_FATAL_FAILURE(create_dir_sddl(shared_leaf, kHostConfigDirSddl));
  base::expected<PinnedDirectoryChain, ReadConfigFileError> shared_ok =
      VerifyAndPinConfigDir(shared_leaf, temp_dir_.GetPath());
  ASSERT_TRUE(shared_ok.has_value());
  shared_ok->handles.clear();

  // Admin-owned intermediate granting non-admin `DELETE` or `WRITE_DAC` is
  // rejected by `kAncestorDirPolicy` independent of ownership.
  for (const auto& [name, sddl] :
       std::initializer_list<std::pair<const wchar_t*, base::wcstring_view>>{
           {L"DeletableParent",
            L"O:BAG:BAD:P(A;OICI;GA;;;SY)(A;OICI;GA;;;BA)(A;;SD;;;BU)"},
           {L"WriteDacParent",
            L"O:BAG:BAD:P(A;OICI;GA;;;SY)(A;OICI;GA;;;BA)(A;;WD;;;BU)"},
       }) {
    const base::FilePath bad_dacl_parent = temp_dir_.GetPath().Append(name);
    ASSERT_NO_FATAL_FAILURE(create_dir_sddl(bad_dacl_parent, sddl));
    const base::FilePath child =
        bad_dacl_parent.Append(L"Chrome Remote Desktop");
    ASSERT_NO_FATAL_FAILURE(create_dir_sddl(child, kHostConfigDirSddl));
    base::expected<PinnedDirectoryChain, ReadConfigFileError> rejected =
        VerifyAndPinConfigDir(child, temp_dir_.GetPath());
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error(), ReadConfigFileError::kSecurityViolation);
  }

  // User-owned intermediate directory is rejected.
  const base::FilePath user_parent = temp_dir_.GetPath().Append(L"UserParent");
  ASSERT_NO_FATAL_FAILURE(
      create_dir_sddl(user_parent, UserOwnedSddl(L"P", L"OICI")));
  const base::FilePath child_under_user =
      user_parent.Append(L"Chrome Remote Desktop");
  ASSERT_NO_FATAL_FAILURE(
      create_dir_sddl(child_under_user, kHostConfigDirSddl));
  base::expected<PinnedDirectoryChain, ReadConfigFileError> bad_parent =
      VerifyAndPinConfigDir(child_under_user, temp_dir_.GetPath());
  ASSERT_FALSE(bad_parent.has_value());
  EXPECT_EQ(bad_parent.error(), ReadConfigFileError::kSecurityViolation);

  // Leaf granting non-admin write access is rejected.
  const base::FilePath writable_leaf = parent.Append(L"WritableLeaf");
  ASSERT_NO_FATAL_FAILURE(create_dir_sddl(
      writable_leaf,
      L"O:BAG:BAD:P(A;OICI;GA;;;SY)(A;OICI;GA;;;BA)(A;;GA;;;BU)"));
  base::expected<PinnedDirectoryChain, ReadConfigFileError> bad_leaf =
      VerifyAndPinConfigDir(writable_leaf, temp_dir_.GetPath());
  ASSERT_FALSE(bad_leaf.has_value());
  EXPECT_EQ(bad_leaf.error(), ReadConfigFileError::kSecurityViolation);

  // Reparse point at leaf is rejected.
  const base::FilePath junction_leaf = parent.Append(L"JunctionLeaf");
  ASSERT_TRUE(base::CreateDirectory(junction_leaf));
  std::optional<base::test::FilePathReparsePoint> rp =
      base::test::FilePathReparsePoint::Create(junction_leaf, leaf);
  ASSERT_TRUE(rp.has_value());
  base::expected<PinnedDirectoryChain, ReadConfigFileError> bad_rp =
      VerifyAndPinConfigDir(junction_leaf, temp_dir_.GetPath());
  ASSERT_FALSE(bad_rp.has_value());
  EXPECT_EQ(bad_rp.error(), ReadConfigFileError::kSecurityViolation);
}

TEST_F(FileSecurityUtilTest, ReadVerifiedConfigFile_ReadsValidFile) {
  const base::FilePath file = temp_dir_.GetPath().Append(L"host.json");
  ASSERT_TRUE(base::WriteFile(file, "{\"ok\":true}"));

  base::expected<std::string, ReadConfigFileError> result =
      ReadVerifiedConfigFile(file, 1024, /*require_trusted_security=*/false);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(*result, "{\"ok\":true}");
}

TEST_F(FileSecurityUtilTest, ReadVerifiedConfigFile_ReadsEmptyFile) {
  // Empty file is allowed (used by ConfigFileWatcher before first write).
  const base::FilePath empty_file = temp_dir_.GetPath().Append(L"empty.json");
  ASSERT_TRUE(base::WriteFile(empty_file, ""));

  base::expected<std::string, ReadConfigFileError> result =
      ReadVerifiedConfigFile(empty_file, 1024,
                             /*require_trusted_security=*/false);
  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result->empty());
}

TEST_F(FileSecurityUtilTest,
       ReadVerifiedConfigFile_ReturnsNotFoundForMissingFile) {
  base::expected<std::string, ReadConfigFileError> result =
      ReadVerifiedConfigFile(temp_dir_.GetPath().Append(L"missing.json"), 1024,
                             /*require_trusted_security=*/false);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), ReadConfigFileError::kNotFound);
}

TEST_F(FileSecurityUtilTest, ReadVerifiedConfigFile_RejectsDirectory) {
  const base::FilePath dir = temp_dir_.GetPath().Append(L"cfg");
  ASSERT_TRUE(base::CreateDirectory(dir));
  base::expected<std::string, ReadConfigFileError> result =
      ReadVerifiedConfigFile(dir, 1024, /*require_trusted_security=*/false);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), ReadConfigFileError::kSecurityViolation);
}

TEST_F(FileSecurityUtilTest, ReadVerifiedConfigFile_RejectsHardLink) {
  const base::FilePath file = temp_dir_.GetPath().Append(L"host.json");
  ASSERT_TRUE(base::WriteFile(file, "{\"ok\":true}"));
  const base::FilePath link = temp_dir_.GetPath().Append(L"link.json");
  ASSERT_TRUE(base::CreateWinHardLink(link, file));

  base::expected<std::string, ReadConfigFileError> result =
      ReadVerifiedConfigFile(link, 1024, /*require_trusted_security=*/false);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), ReadConfigFileError::kSecurityViolation);
}

TEST_F(FileSecurityUtilTest,
       ReadVerifiedConfigFile_RejectsAlternateDataStream) {
  const base::FilePath file = temp_dir_.GetPath().Append(L"host.json");
  ASSERT_TRUE(base::WriteFile(file, "{\"ok\":true}"));

  base::expected<std::string, ReadConfigFileError> result =
      ReadVerifiedConfigFile(base::FilePath(file.value() + L"::$DATA"), 1024,
                             /*require_trusted_security=*/false);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), ReadConfigFileError::kSecurityViolation);
}

TEST_F(FileSecurityUtilTest, ReadVerifiedConfigFile_RejectsTrailingBackslash) {
  const base::FilePath file = temp_dir_.GetPath().Append(L"host.json");
  ASSERT_TRUE(base::WriteFile(file, "{\"ok\":true}"));

  base::expected<std::string, ReadConfigFileError> result =
      ReadVerifiedConfigFile(base::FilePath(file.value() + L"\\"), 1024,
                             /*require_trusted_security=*/false);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), ReadConfigFileError::kSecurityViolation);
}

TEST_F(FileSecurityUtilTest,
       ReadVerifiedConfigFile_RejectsUncPathWhenTrustedRequired) {
  base::expected<std::string, ReadConfigFileError> result =
      ReadVerifiedConfigFile(
          base::FilePath(L"\\\\server\\share\\dir\\host.json"), 1024,
          /*require_trusted_security=*/true);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), ReadConfigFileError::kSecurityViolation);
}

TEST_F(FileSecurityUtilTest,
       ReadVerifiedConfigFile_RejectsExtendedUncPathWhenTrustedRequired) {
  base::expected<std::string, ReadConfigFileError> result =
      ReadVerifiedConfigFile(
          base::FilePath(L"\\\\?\\unc\\server\\share\\dir\\host.json"), 1024,
          /*require_trusted_security=*/true);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), ReadConfigFileError::kSecurityViolation);
}

TEST_F(FileSecurityUtilTest, ReadVerifiedConfigFile_RejectsUntrustedJunction) {
  const base::FilePath dir = temp_dir_.GetPath().Append(L"cfg");
  ASSERT_TRUE(base::CreateDirectory(dir));
  ASSERT_TRUE(base::WriteFile(dir.Append(L"host.json"), "{\"ok\":true}"));

  const base::FilePath junction = temp_dir_.GetPath().Append(L"junc");
  ASSERT_TRUE(base::CreateDirectory(junction));
  std::optional<base::test::FilePathReparsePoint> rp =
      base::test::FilePathReparsePoint::Create(junction, dir);
  ASSERT_TRUE(rp.has_value());

  base::expected<std::string, ReadConfigFileError> result =
      ReadVerifiedConfigFile(junction.Append(L"host.json"), 1024,
                             /*require_trusted_security=*/false);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), ReadConfigFileError::kSecurityViolation);
}

TEST_F(FileSecurityUtilTest,
       ReadVerifiedConfigFile_AllowsJunctionWhenPassedAsTrustedRoot) {
  const base::FilePath dir = temp_dir_.GetPath().Append(L"cfg");
  ASSERT_TRUE(base::CreateDirectory(dir));
  ASSERT_TRUE(base::WriteFile(dir.Append(L"host.json"), "{\"ok\":true}"));

  const base::FilePath junction = temp_dir_.GetPath().Append(L"junc");
  ASSERT_TRUE(base::CreateDirectory(junction));
  std::optional<base::test::FilePathReparsePoint> rp =
      base::test::FilePathReparsePoint::Create(junction, dir);
  ASSERT_TRUE(rp.has_value());

  base::expected<std::string, ReadConfigFileError> result =
      ReadVerifiedConfigFile(junction.Append(L"host.json"), 1024,
                             /*require_trusted_security=*/false, junction);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(*result, "{\"ok\":true}");
}

TEST_F(FileSecurityUtilTest,
       ReadVerifiedConfigFile_ReadsDriveMountedVolumeGuidPath) {
  const base::FilePath dir = temp_dir_.GetPath().Append(L"cfg");
  ASSERT_TRUE(base::CreateDirectory(dir));
  ASSERT_TRUE(base::WriteFile(dir.Append(L"host.json"), "{\"ok\":true}"));

  const base::FilePath canonical_file =
      canonical_temp_.Append(L"cfg").Append(L"host.json");
  if (canonical_file.value().size() <= 3 || canonical_file.value()[1] != L':' ||
      canonical_file.value()[2] != L'\\') {
    GTEST_SKIP() << "Requires a drive-letter temp directory.";
  }

  const std::wstring drive_root = canonical_file.value().substr(0, 3);
  std::array<wchar_t, MAX_PATH> volume_guid = {};
  ASSERT_TRUE(::GetVolumeNameForVolumeMountPointW(
      drive_root.c_str(), volume_guid.data(),
      static_cast<DWORD>(volume_guid.size())));

  const base::FilePath volume_file(std::wstring(volume_guid.data()) +
                                   canonical_file.value().substr(3));
  base::expected<std::string, ReadConfigFileError> result =
      ReadVerifiedConfigFile(volume_file, 1024,
                             /*require_trusted_security=*/false);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(*result, "{\"ok\":true}");
}

TEST_F(FileSecurityUtilTest,
       ReadVerifiedConfigFile_ReadsMultiChunkFileAtMaxSize) {
  const std::string large_payload(10 * 1024, 'x');
  const base::FilePath large_file = temp_dir_.GetPath().Append(L"large.json");
  ASSERT_TRUE(base::WriteFile(large_file, large_payload));

  base::expected<std::string, ReadConfigFileError> result =
      ReadVerifiedConfigFile(large_file, large_payload.size(),
                             /*require_trusted_security=*/false);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(*result, large_payload);
}

TEST_F(FileSecurityUtilTest,
       ReadVerifiedConfigFile_RejectsFileExceedingMaxSize) {
  const std::string large_payload(10 * 1024, 'x');
  const base::FilePath large_file = temp_dir_.GetPath().Append(L"large.json");
  ASSERT_TRUE(base::WriteFile(large_file, large_payload));

  base::expected<std::string, ReadConfigFileError> result =
      ReadVerifiedConfigFile(large_file, large_payload.size() - 1,
                             /*require_trusted_security=*/false);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), ReadConfigFileError::kIoError);
}

TEST_F(FileSecurityUtilTest,
       ReadVerifiedConfigFile_ReturnsTransientErrorWhenLockedExclusively) {
  const base::FilePath file = temp_dir_.GetPath().Append(L"host.json");
  ASSERT_TRUE(base::WriteFile(file, "{\"ok\":true}"));

  base::win::ScopedHandle exclusive(
      ::CreateFileW(file.value().c_str(), GENERIC_READ, 0, nullptr,
                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
  ASSERT_TRUE(exclusive.is_valid());

  base::expected<std::string, ReadConfigFileError> result =
      ReadVerifiedConfigFile(file, 1024, /*require_trusted_security=*/false);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), ReadConfigFileError::kTransientError);
}

TEST_F(FileSecurityUtilTest,
       ReadVerifiedConfigFile_ReturnsTransientErrorWhenOpenForWrite) {
  const base::FilePath file = temp_dir_.GetPath().Append(L"host.json");
  ASSERT_TRUE(base::WriteFile(file, "{\"ok\":true}"));

  // Open writer (even with full share mode) reports `kTransientError` because
  // `ReadVerifiedConfigFile()` omits `FILE_SHARE_WRITE`.
  base::win::ScopedHandle writer(
      ::CreateFileW(file.value().c_str(), FILE_WRITE_DATA, kShareAll, nullptr,
                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
  ASSERT_TRUE(writer.is_valid());

  base::expected<std::string, ReadConfigFileError> result =
      ReadVerifiedConfigFile(file, 1024, /*require_trusted_security=*/false);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), ReadConfigFileError::kTransientError);
}

class ReadVerifiedConfigFileTrustedTest : public FileSecurityUtilTest {
 protected:
  void SetUp() override {
    FileSecurityUtilTest::SetUp();
    if (!GetUntrustedOwnerForTesting().has_value()) {
      GTEST_SKIP() << "Requires an elevated, non-BA/SY TokenUser.";
    }
    const base::FilePath parent = temp_dir_.GetPath().Append(L"Google");
    ASSERT_NO_FATAL_FAILURE(
        CreateDirectoryWithSddl(parent, kHostConfigIntermediateDirSddl));
    config_dir_ = parent.Append(L"Chrome Remote Desktop");
    ASSERT_NO_FATAL_FAILURE(
        CreateDirectoryWithSddl(config_dir_, kHostConfigDirSddl));
  }

  static void CreateDirectoryWithSddl(const base::FilePath& path,
                                      base::wcstring_view sddl) {
    std::optional<base::win::SecurityDescriptor::SelfRelative> rel =
        SdFromSddl(sddl).ToSelfRelative();
    ASSERT_TRUE(rel.has_value());
    SECURITY_ATTRIBUTES sa = {sizeof(sa), rel->get(), FALSE};
    ASSERT_TRUE(::CreateDirectoryW(path.value().c_str(), &sa));
  }

  static void CreateFileWithSddl(const base::FilePath& path,
                                 base::wcstring_view sddl,
                                 std::string_view content) {
    std::optional<base::win::SecurityDescriptor::SelfRelative> rel =
        SdFromSddl(sddl).ToSelfRelative();
    ASSERT_TRUE(rel.has_value());
    SECURITY_ATTRIBUTES sa = {sizeof(sa), rel->get(), FALSE};
    base::win::ScopedHandle handle(
        ::CreateFileW(path.value().c_str(), GENERIC_WRITE, 0, &sa, CREATE_NEW,
                      FILE_ATTRIBUTE_NORMAL, nullptr));
    ASSERT_TRUE(handle.is_valid());
    DWORD written = 0;
    ASSERT_TRUE(::WriteFile(handle.Get(), content.data(),
                            static_cast<DWORD>(content.size()), &written,
                            nullptr));
    ASSERT_EQ(written, content.size());
  }

  base::FilePath config_dir_;
};

TEST_F(ReadVerifiedConfigFileTrustedTest, AcceptsAdminOnlyHostConfigFile) {
  const base::FilePath host_file = config_dir_.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(CreateFileWithSddl(host_file, kAdminOnlyProtectedSddl,
                                             "{\"id\":\"ok\"}"));

  base::expected<std::string, ReadConfigFileError> result =
      ReadVerifiedConfigFile(host_file, 1024,
                             /*require_trusted_security=*/true,
                             temp_dir_.GetPath());
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(*result, "{\"id\":\"ok\"}");
}

TEST_F(ReadVerifiedConfigFileTrustedTest, AcceptsUnprivilegedHostConfigFile) {
  const base::FilePath unpriv_file =
      config_dir_.Append(L"host_unprivileged.json");
  ASSERT_NO_FATAL_FAILURE(CreateFileWithSddl(
      unpriv_file, kUnprivilegedHostConfigFileSddl, "{\"id\":\"unpriv\"}"));

  base::expected<std::string, ReadConfigFileError> result =
      ReadVerifiedConfigFile(unpriv_file, 1024,
                             /*require_trusted_security=*/true,
                             temp_dir_.GetPath());
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(*result, "{\"id\":\"unpriv\"}");
}

TEST_F(ReadVerifiedConfigFileTrustedTest, RejectsUserOwnedFile) {
  const base::FilePath user_file = config_dir_.Append(L"user_host.json");
  ASSERT_NO_FATAL_FAILURE(CreateFileWithSddl(
      user_file, UserOwnedSddl(L"P", L""), "{\"id\":\"user\"}"));

  base::expected<std::string, ReadConfigFileError> result =
      ReadVerifiedConfigFile(user_file, 1024,
                             /*require_trusted_security=*/true,
                             temp_dir_.GetPath());
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), ReadConfigFileError::kSecurityViolation);
}

TEST_F(ReadVerifiedConfigFileTrustedTest, RejectsFileWritableByNonAdmins) {
  const base::FilePath writable_file = config_dir_.Append(L"writable.json");
  ASSERT_NO_FATAL_FAILURE(CreateFileWithSddl(
      writable_file, L"O:BAG:BAD:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GW;;;BU)",
      "{\"id\":\"writable\"}"));

  base::expected<std::string, ReadConfigFileError> result =
      ReadVerifiedConfigFile(writable_file, 1024,
                             /*require_trusted_security=*/true,
                             temp_dir_.GetPath());
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), ReadConfigFileError::kSecurityViolation);
}

TEST_F(ReadVerifiedConfigFileTrustedTest, RejectsFinalComponentFileSymlink) {
  const base::FilePath valid_file = config_dir_.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(CreateFileWithSddl(
      valid_file, kAdminOnlyProtectedSddl, "{\"id\":\"ok\"}"));

  const base::FilePath file_symlink = config_dir_.Append(L"symlink_host.json");
  ASSERT_TRUE(::CreateSymbolicLinkW(file_symlink.value().c_str(),
                                    valid_file.value().c_str(), 0));

  base::expected<std::string, ReadConfigFileError> result =
      ReadVerifiedConfigFile(file_symlink, 1024,
                             /*require_trusted_security=*/true,
                             temp_dir_.GetPath());
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), ReadConfigFileError::kSecurityViolation);
}

TEST_F(ReadVerifiedConfigFileTrustedTest,
       RejectsAdminOwnedFileUnderUserOwnedParent) {
  const base::FilePath user_parent = temp_dir_.GetPath().Append(L"UserParent");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(user_parent, UserOwnedSddl(L"P", L"OICI")));
  const base::FilePath nested_dir =
      user_parent.Append(L"Chrome Remote Desktop");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(nested_dir, kHostConfigDirSddl));
  const base::FilePath nested_file = nested_dir.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(CreateFileWithSddl(
      nested_file, kAdminOnlyProtectedSddl, "{\"id\":\"nested\"}"));

  base::expected<std::string, ReadConfigFileError> result =
      ReadVerifiedConfigFile(nested_file, 1024,
                             /*require_trusted_security=*/true,
                             temp_dir_.GetPath());
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), ReadConfigFileError::kSecurityViolation);
}

}  // namespace remoting
