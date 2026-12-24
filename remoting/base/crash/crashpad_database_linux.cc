// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/base/crash/crashpad_database_linux.h"

#include <grp.h>
#include <stddef.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <optional>
#include <string>

#include "base/check_is_test.h"
#include "base/containers/span.h"
#include "base/environment.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/logging.h"
#include "base/strings/stringprintf.h"
#include "remoting/base/branding.h"
#include "remoting/base/crash/crashpad_database_platform.h"
#include "remoting/base/crash/crashpad_database_posix.h"
#include "remoting/base/file_path_util_linux.h"

namespace remoting::internal {
namespace {

base::FilePath GetUnifiedCrashpadDatabasePath() {
  return GetVarLibDir().Append("crashpad");
}

std::optional<size_t> ThreadCountFromProcTaskLinkCount(nlink_t link_count) {
  // `/proc/self/task` contains `.`, `..`, and one directory per thread.
  if (link_count < 2) {
    LOG(ERROR) << "Unexpected link count on /proc/self/task: " << link_count;
    return std::nullopt;
  }
  return static_cast<size_t>(link_count - 2);
}

}  // namespace

int SetSupplementaryGroups(base::span<const gid_t> groups) {
  const gid_t* data = groups.empty() ? nullptr : groups.data();
  return setgroups(groups.size(), data);
}

std::optional<size_t> GetCurrentProcessThreadCount() {
  struct stat task_stat = {};
  if (stat("/proc/self/task", &task_stat) != 0) {
    PLOG(ERROR) << "Failed to stat /proc/self/task";
    return std::nullopt;
  }
  return ThreadCountFromProcTaskLinkCount(task_stat.st_nlink);
}

std::optional<size_t> ThreadCountFromProcTaskLinkCountForTesting(
    nlink_t link_count) {
  CHECK_IS_TEST();
  return ThreadCountFromProcTaskLinkCount(link_count);
}

base::FilePath RewritePlatformAncestorPath(
    const base::FilePath& normalized_prefix,
    const base::FilePath& normalized_path) {
  return normalized_path;
}

base::FilePath ResolveCrashpadDatabasePath(bool allow_create_temp_dir) {
  if (getuid() == 0) {
    // Used by the daemon process or the elevated start-host process.
    return GetUnifiedCrashpadDatabasePath();
  }
  // 4-tier cascading resolution for non-root processes (e.g. single-process
  // ME2ME host, IT2ME Native Messaging Host).
  std::optional<std::string> xdg_runtime_dir =
      base::Environment::Create()->GetVar("XDG_RUNTIME_DIR");
  if (!xdg_runtime_dir.has_value() || xdg_runtime_dir->empty()) {
    // $XDG_RUNTIME_DIR may not be available yet on the desktop process (since
    // it is loaded from systemd in DesktopProcessMain()), but for modern
    // Linux systems using systemd, it is always /run/user/<uid>.
    // TODO: crbug.com/475611769 - Make DesktopProcessMain() execve() itself
    // so that the environment variable is available here.
    xdg_runtime_dir = base::StringPrintf("/run/user/%u", getuid());
  }
  base::FilePath xdg_runtime_dir_path(*xdg_runtime_dir);
  if (base::DirectoryExists(xdg_runtime_dir_path)) {
    return xdg_runtime_dir_path.Append("crd_crashpad");
  }

  base::FilePath config_dir = GetConfigDir();
  if (!config_dir.empty()) {
    return config_dir.Append("crashpad");
  }

  if (!allow_create_temp_dir) {
    return base::FilePath();
  }

  // Fallback to a unique secure temporary directory if XDG_RUNTIME_DIR is
  // missing. This is critical to support the early start-host flow before the
  // user has logged in. Note: Utilizing a dynamic temporary directory per
  // process session breaks crash report persistence across process restarts,
  // preventing uploads of previous unhandled crashes. This is an accepted
  // trade-off to eliminate multi-user collision DoS risks and ensure absolute
  // protection against CWE-377 pre-creation symlink traversal attacks in
  // shared /tmp.
  base::FilePath temp_dir;
  if (base::GetTempDir(&temp_dir)) {
    base::FilePath unique_temp_dir;
    if (base::CreateTemporaryDirInDir(
            temp_dir, /*prefix=*/FILE_PATH_LITERAL("crd_crashpad."),
            &unique_temp_dir)) {
      return unique_temp_dir;
    }
  }

  return base::FilePath();
}

}  // namespace remoting::internal
