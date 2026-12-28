// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_BASE_CRASH_CRASHPAD_DATABASE_PLATFORM_H_
#define REMOTING_BASE_CRASH_CRASHPAD_DATABASE_PLATFORM_H_

// Cross-platform internal hooks implemented by
// `crashpad_database_{posix,linux,mac,win}` and consumed by
// `CrashpadDatabaseManager`. Keep public APIs in `crashpad_database_manager.h`
// or platform-specific headers, and keep POSIX-only OS hooks in
// `crashpad_database_posix.h`.

#include <optional>

#include "base/files/file_path.h"
#include "base/functional/callback_helpers.h"
#include "remoting/base/crash/crashpad_database_manager.h"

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

}  // namespace remoting::internal

#endif  // REMOTING_BASE_CRASH_CRASHPAD_DATABASE_PLATFORM_H_
