// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/base/crash/crashpad_database_mac.h"

#include <limits.h>
#include <mach/mach.h>
#include <stddef.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <algorithm>
#include <optional>
#include <vector>

#include "base/apple/mach_logging.h"
#include "base/apple/scoped_mach_port.h"
#include "base/apple/scoped_mach_vm.h"
#include "base/check_is_test.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/numerics/checked_math.h"
#include "base/numerics/safe_conversions.h"
#include "remoting/base/branding.h"
#include "remoting/base/crash/crashpad_database_platform.h"
#include "remoting/base/crash/crashpad_database_posix.h"

namespace remoting {
namespace {

base::span<const gid_t> ClampSupplementaryGroups(
    base::span<const gid_t> groups) {
  // On macOS, `_DARWIN_EXTSN(getgroups)` can return more than `NGROUPS_MAX`
  // (16) groups (common for root/admin accounts), while XNU's `setgroups1()`
  // rejects `ngrp > NGROUPS_MAX` with `EINVAL`.
  return groups.first(
      std::min(groups.size(), static_cast<size_t>(NGROUPS_MAX)));
}

base::FilePath ResolveCrashpadDatabasePathFromConfigDir(
    const base::FilePath& config_dir) {
  static constexpr base::FilePath::CharType kChromotingCrashpadDatabasePath[] =
      FILE_PATH_LITERAL("crashpad");
  return config_dir.empty()
             ? base::FilePath()
             : config_dir.Append(kChromotingCrashpadDatabasePath);
}

}  // namespace

namespace internal {

base::FilePath ResolveCrashpadDatabasePathFromConfigDirForTesting(
    const base::FilePath& config_dir) {
  CHECK_IS_TEST();
  return ResolveCrashpadDatabasePathFromConfigDir(config_dir);
}

base::span<const gid_t> ClampSupplementaryGroupsForTesting(
    base::span<const gid_t> groups) {
  CHECK_IS_TEST();
  return ClampSupplementaryGroups(groups);
}

int SetSupplementaryGroups(base::span<const gid_t> groups) {
  const base::span<const gid_t> clamped = ClampSupplementaryGroups(groups);
  const gid_t* data = clamped.empty() ? nullptr : clamped.data();
  return setgroups(base::checked_cast<int>(clamped.size()), data);
}

std::optional<size_t> GetCurrentProcessThreadCount() {
  // Snapshot check: call before starting any threads or dispatch work, as XNU
  // can spawn pthread workqueue threads later.
  thread_act_array_t threads = nullptr;
  mach_msg_type_number_t thread_count = 0;
  kern_return_t kr = task_threads(mach_task_self(), &threads, &thread_count);
  if (kr != KERN_SUCCESS) {
    MACH_LOG(ERROR, kr) << "task_threads";
    return std::nullopt;
  }
  base::apple::ScopedMachVM threads_vm;
  threads_vm.reset_unaligned(
      reinterpret_cast<vm_address_t>(threads),
      base::CheckMul(thread_count, sizeof(*threads)).ValueOrDie<vm_size_t>());
  // SAFETY: `task_threads()` allocates and populates `threads` with
  // `thread_count` valid `thread_act_t` entries when returning KERN_SUCCESS.
  for (thread_act_t thread :
       UNSAFE_BUFFERS(base::span(threads, thread_count))) {
    base::apple::ScopedMachSendRight scoped_thread(thread);
  }
  return static_cast<size_t>(thread_count);
}

// On macOS, `/var` is a SIP-protected root-owned symlink to `private/var`.
// Rewrite `/var/...` to `/private/var/...` only when `normalized_prefix` is
// `/` and `/var` is verified to be that exact root-owned system symlink, so
// ancestor checks still validate every real directory from `/`.
base::FilePath RewritePlatformAncestorPath(
    const base::FilePath& normalized_prefix,
    const base::FilePath& normalized_path) {
  if (normalized_prefix.value() != "/") {
    return normalized_path;
  }
  const std::vector<base::FilePath::StringType> components =
      normalized_path.GetComponents();
  if (components.size() < 3 || components[1] != "var") {
    return normalized_path;
  }
  struct stat var_st = {};
  base::FilePath var_target;
  if (lstat("/var", &var_st) == 0 && S_ISLNK(var_st.st_mode) &&
      var_st.st_uid == 0 &&
      base::ReadSymbolicLink(base::FilePath("/var"), &var_target) &&
      var_target.value() == "private/var") {
    base::FilePath rewritten("/private/var");
    for (size_t i = 2; i < components.size(); ++i) {
      rewritten = rewritten.Append(components[i]);
    }
    return rewritten;
  }
  return normalized_path;
}

base::FilePath ResolveCrashpadDatabasePath(
    [[maybe_unused]] bool allow_create_temp_dir) {
  return ResolveCrashpadDatabasePathFromConfigDir(GetConfigDir());
}

}  // namespace internal

}  // namespace remoting
