// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_HOST_CRASH_CRASHPAD_TESTER_H_
#define REMOTING_HOST_CRASH_CRASHPAD_TESTER_H_

#include <string_view>

#include "base/files/file_path.h"

namespace remoting {

inline constexpr int kCrashpadTesterSuccessExitCode = 0;
inline constexpr int kCrashpadTesterUsageExitCode = 1;
inline constexpr int kCrashpadTesterErrorExitCode = 2;

// Shared helper implemented in crashpad_tester_main.cc that inspects an
// existing Crashpad database at `db_path` without creating new database
// directories in uninitialized locations, printing completed and pending
// reports. When `is_explicit_path` is true, missing or uninitialized
// directories are treated as errors.
bool PrintCrashpadDatabaseStatus(std::string_view label,
                                 const base::FilePath& db_path,
                                 bool is_explicit_path);

// Platform-specific hooks implemented by per-platform backends.
std::string_view GetCrashpadTesterElevationHint();
std::string_view GetCrashpadTesterServiceName();
// Returns platform-specific notes to append to the usage text. May be empty.
std::string_view GetCrashpadTesterUsageNotes();
// Prints the active Crashpad overrides. Returns false if the overrides exist
// but could not be read.
bool PrintCrashpadOverrideStatus();
bool PrintDefaultCrashpadDatabasesStatus();
int TriggerCrashInProcess(unsigned int pid);
bool SetCrashpadUploadUrlOverride(std::string_view url);
bool SetCrashpadDisableRateLimitOverride(bool disable);
bool ClearCrashpadOverrides();
bool RestartChromotingHostService();

}  // namespace remoting

#endif  // REMOTING_HOST_CRASH_CRASHPAD_TESTER_H_
