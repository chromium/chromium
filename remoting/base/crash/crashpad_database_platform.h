// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_BASE_CRASH_CRASHPAD_DATABASE_PLATFORM_H_
#define REMOTING_BASE_CRASH_CRASHPAD_DATABASE_PLATFORM_H_

// Internal platform hooks implemented by `crashpad_database_{posix,linux,win}`
// and consumed by `CrashpadDatabaseManager` and the POSIX inspection helpers.
// Keep public APIs in `crashpad_database_manager.h` or platform-specific public
// headers rather than adding them here.

#include <optional>

#include "base/files/file_path.h"
#include "base/functional/callback_helpers.h"
#include "build/build_config.h"
#include "remoting/base/crash/crashpad_database_manager.h"

#if BUILDFLAG(IS_LINUX)
#include <stddef.h>
#include <sys/types.h>

#include "base/containers/span.h"
#endif  // BUILDFLAG(IS_LINUX)

namespace remoting::internal {

// Resolves the default Crashpad database path for the current platform. When
// `allow_create_temp_dir` is false, never creates a fallback temporary
// directory (returning an empty path instead).
base::FilePath ResolveCrashpadDatabasePath(bool allow_create_temp_dir);

// Validates `normalized_path` before read-only inspection and returns an RAII
// guard that remains live while Crashpad opens the database and loads reports
// (on POSIX, adopts the database directory owner's effective credentials when
// running as root). Returns `std::nullopt` (and logs via `logger`) on failure.
std::optional<base::ScopedClosureRunner> PrepareDatabaseForInspection(
    const base::FilePath& normalized_path,
    CrashpadDatabaseManager::Logger& logger);

#if BUILDFLAG(IS_LINUX)
// Calls `setgroups()` with platform-appropriate count type.
int SetSupplementaryGroups(base::span<const gid_t> groups);

// Returns the current process's thread count, or `std::nullopt` on error.
std::optional<size_t> GetCurrentProcessThreadCount();

// Test-only helper exposing `/proc/self/task` link-count conversion.
std::optional<size_t> ThreadCountFromProcTaskLinkCountForTesting(
    nlink_t link_count);

// Applies any platform-specific ancestor path normalization (for example,
// system root symlinks) and returns the rewritten path for ancestor
// ownership/mode verification.
base::FilePath RewritePlatformAncestorPath(
    const base::FilePath& normalized_prefix,
    const base::FilePath& normalized_path);
#endif  // BUILDFLAG(IS_LINUX)

}  // namespace remoting::internal

#endif  // REMOTING_BASE_CRASH_CRASHPAD_DATABASE_PLATFORM_H_
