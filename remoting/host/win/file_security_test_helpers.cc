// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/win/file_security_test_helpers.h"

#include <windows.h>

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/files/file_path.h"
#include "base/numerics/safe_conversions.h"
#include "base/process/process_info.h"
#include "base/strings/cstring_view.h"
#include "base/strings/strcat.h"
#include "base/win/access_token.h"
#include "base/win/scoped_handle.h"
#include "base/win/security_descriptor.h"
#include "base/win/sid.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace remoting {

base::win::SecurityDescriptor SdFromSddl(base::wcstring_view sddl) {
  std::optional<base::win::SecurityDescriptor> sd =
      base::win::SecurityDescriptor::FromSddl(sddl);
  CHECK(sd.has_value());
  return std::move(*sd);
}

base::win::Sid GetCurrentProcessUserSid() {
  std::optional<base::win::AccessToken> token =
      base::win::AccessToken::FromCurrentProcess();
  CHECK(token.has_value());
  return token->User();
}

std::optional<base::win::Sid> GetUntrustedOwnerForTesting() {
  if (!base::IsCurrentProcessElevated()) {
    return std::nullopt;
  }
  std::optional<base::win::AccessToken> token =
      base::win::AccessToken::FromCurrentProcess();
  if (!token.has_value()) {
    return std::nullopt;
  }
  base::win::Sid user = token->User();
  if (user == base::win::Sid(base::win::WellKnownSid::kLocalSystem) ||
      user == base::win::Sid(base::win::WellKnownSid::kBuiltinAdministrators)) {
    return std::nullopt;
  }
  return user;
}

std::wstring BuildUserOwnedSddl(const base::win::Sid& user,
                                std::wstring_view ace_flags,
                                std::wstring_view dacl_flags) {
  std::optional<std::wstring> user_str = user.ToSddlString();
  CHECK(user_str.has_value());
  return base::StrCat({L"O:", *user_str, L"G:", *user_str, L"D:", dacl_flags,
                       L"(A;", ace_flags, L";GA;;;SY)(A;", ace_flags,
                       L";GA;;;BA)(A;", ace_flags, L";GA;;;", *user_str, L")"});
}

void CreateDirectoryWithSddl(const base::FilePath& path,
                             base::wcstring_view sddl) {
  std::optional<base::win::SecurityDescriptor::SelfRelative> rel =
      SdFromSddl(sddl).ToSelfRelative();
  ASSERT_TRUE(rel.has_value());
  SECURITY_ATTRIBUTES sa = {sizeof(sa), rel->get(), FALSE};
  ASSERT_TRUE(::CreateDirectoryW(path.value().c_str(), &sa));
}

void CreateFileWithSddl(const base::FilePath& path,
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
  if (!content.empty()) {
    DWORD written = 0;
    const DWORD size = base::checked_cast<DWORD>(content.size());
    ASSERT_TRUE(
        ::WriteFile(handle.Get(), content.data(), size, &written, nullptr));
    ASSERT_EQ(written, size);
  }
}

void ApplyDenyAdminSd(const base::FilePath& path, const base::win::Sid& owner) {
  static constexpr wchar_t kDenyAdminSddl[] = L"D:P(D;;GA;;;BA)";
  base::win::SecurityDescriptor sd = SdFromSddl(kDenyAdminSddl);
  sd.set_owner(owner);
  ASSERT_TRUE(sd.WriteToFile(
      path, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION));
}

}  // namespace remoting
