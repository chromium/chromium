// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_HOST_WIN_FILE_SECURITY_TEST_HELPERS_H_
#define REMOTING_HOST_WIN_FILE_SECURITY_TEST_HELPERS_H_

// Shared Windows file-security test helpers for `remoting/host` unit tests:
// SDDL parsing, current-token/untrusted-owner inspection, and creating files or
// directories with explicit security descriptors. Production security helpers
// belong in `file_security_util.h`, and test-suite-specific setup stays in the
// individual `*_unittest.cc` files.

#include <optional>
#include <string>
#include <string_view>

#include "base/strings/cstring_view.h"
#include "base/win/sid.h"

namespace base {
class FilePath;
namespace win {
class SecurityDescriptor;
}  // namespace win
}  // namespace base

namespace remoting {

// Parses `sddl` into a `base::win::SecurityDescriptor`, CHECKing on failure.
base::win::SecurityDescriptor SdFromSddl(base::wcstring_view sddl);

// Returns the current process token user SID, CHECKing on failure.
base::win::Sid GetCurrentProcessUserSid();

// Returns the current process user SID when running elevated as a non-SY/BA
// TokenUser so tests can simulate an untrusted owner while still creating
// BA-owned directories and files.
std::optional<base::win::Sid> GetUntrustedOwnerForTesting();

// Returns an SDDL string whose owner and group are `user` and whose DACL (with
// `dacl_flags`, e.g. `L"P"`) grants Generic All with `ace_flags` (e.g.
// `L"OICI"` or `L""`) to `SY`, `BA`, and `user`.
std::wstring BuildUserOwnedSddl(const base::win::Sid& user,
                                std::wstring_view ace_flags,
                                std::wstring_view dacl_flags = L"P");

// Creates directory `path` with the security descriptor parsed from `sddl`,
// asserting success via GTest.
void CreateDirectoryWithSddl(const base::FilePath& path,
                             base::wcstring_view sddl);

// Creates a new file at `path` with the security descriptor parsed from `sddl`
// and writes `content` (if non-empty), asserting success via GTest.
void CreateFileWithSddl(const base::FilePath& path,
                        base::wcstring_view sddl,
                        std::string_view content = {});

// Sets `owner` as Owner and applies a protected DACL denying `BA` Generic All
// on `path`, asserting success via GTest.
void ApplyDenyAdminSd(const base::FilePath& path, const base::win::Sid& owner);

}  // namespace remoting

#endif  // REMOTING_HOST_WIN_FILE_SECURITY_TEST_HELPERS_H_
