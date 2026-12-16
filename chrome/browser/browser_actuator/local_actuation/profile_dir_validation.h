// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_BROWSER_ACTUATOR_LOCAL_ACTUATION_PROFILE_DIR_VALIDATION_H_
#define CHROME_BROWSER_BROWSER_ACTUATOR_LOCAL_ACTUATION_PROFILE_DIR_VALIDATION_H_

#include <optional>
#include <string_view>

#include "base/files/file_path.h"

namespace browser_actuator {

// Returns `profile_dir` as a single-component relative `base::FilePath` safe
// to append to Chrome's user data directory, or `std::nullopt` if
// `profile_dir` is invalid.
//
// This check is syntactic only: reserved non-user profile directories such as
// `chrome::kSystemProfileDir` and `chrome::kGuestProfileDir` are accepted and
// must be filtered by callers that require a regular user profile.
std::optional<base::FilePath> ValidateProfileDirectoryName(
    std::string_view profile_dir);

}  // namespace browser_actuator

#endif  // CHROME_BROWSER_BROWSER_ACTUATOR_LOCAL_ACTUATION_PROFILE_DIR_VALIDATION_H_
