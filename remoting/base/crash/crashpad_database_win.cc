// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/base/crash/crashpad_database_win.h"

#include <optional>

#include "base/base_paths.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/callback_helpers.h"
#include "base/path_service.h"
#include "base/win/access_token.h"
#include "base/win/sid.h"
#include "remoting/base/branding.h"
#include "remoting/base/crash/crashpad_database_manager.h"
#include "remoting/base/crash/crashpad_database_platform.h"

namespace remoting {
namespace {

constexpr base::FilePath::CharType kChromotingCrashpadDatabasePath[] =
    FILE_PATH_LITERAL("crashpad");

}  // namespace

bool IsCurrentProcessLocalSystem() {
  auto token = base::win::AccessToken::FromCurrentProcess();
  return token.has_value() &&
         token->User() == base::win::Sid(base::win::WellKnownSid::kLocalSystem);
}

bool IsCurrentProcessLocalService() {
  auto token = base::win::AccessToken::FromCurrentProcess();
  return token.has_value() &&
         token->User() ==
             base::win::Sid(base::win::WellKnownSid::kLocalService);
}

bool IsInitializedCrashpadDatabase(const base::FilePath& database_path) {
  if (database_path.empty()) {
    return false;
  }
  const base::FilePath normalized_path =
      NormalizeCrashpadDatabasePath(database_path);
  return base::DirectoryExists(normalized_path) &&
         base::DirectoryExists(normalized_path.Append(L"reports")) &&
         base::DirectoryExists(normalized_path.Append(L"attachments"));
}

namespace internal {

base::FilePath ResolveCrashpadDatabasePath(
    [[maybe_unused]] bool allow_create_temp_dir) {
  if (IsCurrentProcessLocalSystem()) {
    // Place the LocalSystem Crashpad database under DIR_ASSETS (inside
    // Program Files, where all ancestor directories are system/admin-owned)
    // rather than GetConfigDir() (%ProgramData%\...), where intermediate
    // directories may be pre-created by unprivileged users and converted into
    // junctions (see crbug.com/501808060) that remoting_crashpad_handler.exe
    // does not validate against.
    base::FilePath path;
    base::PathService::Get(base::BasePathKey::DIR_ASSETS, &path);
    return path.empty() ? base::FilePath()
                        : path.Append(kChromotingCrashpadDatabasePath);
  }
  base::FilePath user_data_dir = GetPerUserDataDir();
  return user_data_dir.empty()
             ? base::FilePath()
             : user_data_dir.Append(kChromotingCrashpadDatabasePath);
}

std::optional<base::ScopedClosureRunner> PrepareDatabaseForInspection(
    const base::FilePath& normalized_path,
    CrashpadDatabaseManager::Logger& logger) {
  if (!base::DirectoryExists(normalized_path)) {
    logger.LogError("Crash database directory does not exist: " +
                    normalized_path.AsUTF8Unsafe());
    return std::nullopt;
  }
  return base::ScopedClosureRunner();
}

}  // namespace internal

}  // namespace remoting
