// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ASH_POLICY_SKYVAULT_FILE_LOCATION_UTILS_H_
#define CHROME_BROWSER_ASH_POLICY_SKYVAULT_FILE_LOCATION_UTILS_H_

#include <string>
#include <string_view>

#include "base/files/file_path.h"

namespace content {
class BrowserContext;
}  // namespace content

namespace user_manager {
class User;
}  // namespace user_manager

namespace policy::local_user_files {

// Returns a virtual path for files that should be uploaded to OneDrive, like
// screenshots. The path is used only in case if policy enforcement.
base::FilePath GetODFSVirtualPath();

// Returns true if `str` is a valid location string with optional placeholders.
bool IsValidLocationString(std::string_view str);

// Returns the root of Google Drive for `context`, or an empty path if `context`
// is null or DriveFS is not enabled.
base::FilePath GetGoogleDriveRoot(content::BrowserContext* context);

// Resolves possible path placeholders for external storages in `path_str` that
// can be set by policies, for `user`. Returns empty path if can't resolve.
base::FilePath ResolvePath(const user_manager::User& user,
                           const std::string& path_str);

}  // namespace policy::local_user_files

#endif  // CHROME_BROWSER_ASH_POLICY_SKYVAULT_FILE_LOCATION_UTILS_H_
