// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/local_actuation/profile_dir_validation.h"

#include <optional>
#include <string_view>

#include "base/files/file_path.h"
#include "chrome/browser/profiles/profiles_state.h"

namespace browser_actuator {

std::optional<base::FilePath> ValidateProfileDirectoryName(
    std::string_view profile_dir) {
  // Reject embedded NULs before `FromUTF8Unsafe()`:
  // `profiles::IsValidProfileDirectoryName()` uses
  // `IsStringUTF8AllowingNoncharacters()`, which allows `'\0'`, while POSIX
  // syscalls truncate paths at the first NUL byte.
  if (profile_dir.empty() || profile_dir.find('\0') != std::string_view::npos) {
    return std::nullopt;
  }

  const base::FilePath base_name = base::FilePath::FromUTF8Unsafe(profile_dir);
  if (!profiles::IsValidProfileDirectoryName(base_name)) {
    return std::nullopt;
  }

  return base_name;
}

}  // namespace browser_actuator
