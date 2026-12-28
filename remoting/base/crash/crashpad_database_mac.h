// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_BASE_CRASH_CRASHPAD_DATABASE_MAC_H_
#define REMOTING_BASE_CRASH_CRASHPAD_DATABASE_MAC_H_

#include <sys/types.h>

#include "base/containers/span.h"

namespace base {
class FilePath;
}  // namespace base

namespace remoting::internal {

// Resolves the Crashpad database directory under `config_dir` for testing,
// returning an empty path if `config_dir` is empty.
base::FilePath ResolveCrashpadDatabasePathFromConfigDirForTesting(
    const base::FilePath& config_dir);

// Exposes macOS `NGROUPS_MAX` supplementary-group clamping for testing.
base::span<const gid_t> ClampSupplementaryGroupsForTesting(
    base::span<const gid_t> groups);

}  // namespace remoting::internal

#endif  // REMOTING_BASE_CRASH_CRASHPAD_DATABASE_MAC_H_
