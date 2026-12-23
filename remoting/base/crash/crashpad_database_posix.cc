// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/base/crash/crashpad_database_posix.h"

#include <stddef.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_is_test.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "remoting/base/crash/crashpad_database_manager.h"
#include "remoting/base/crash/crashpad_database_platform.h"

namespace remoting {
namespace {

bool IsSingleThreadCount(std::optional<size_t> thread_count) {
  if (!thread_count.has_value()) {
    return false;
  }
  if (*thread_count != 1u) {
    LOG(ERROR) << "Refusing to switch process-wide credentials in a "
                  "multi-threaded process";
    return false;
  }
  return true;
}

bool IsSingleThreaded() {
  return IsSingleThreadCount(internal::GetCurrentProcessThreadCount());
}

bool HasTrustedCrashpadDatabaseAncestorsImpl(
    const base::FilePath& database_path,
    uid_t target_uid,
    const base::FilePath& root_prefix) {
  if (database_path.empty() || database_path.ReferencesParent() ||
      root_prefix.empty() || root_prefix.ReferencesParent()) {
    return false;
  }

  base::FilePath normalized = NormalizeCrashpadDatabasePath(database_path);
  if (!normalized.IsAbsolute()) {
    base::FilePath cwd;
    if (!base::GetCurrentDirectory(&cwd)) {
      return false;
    }
    normalized = NormalizeCrashpadDatabasePath(cwd.Append(normalized));
  }
  const base::FilePath normalized_prefix =
      NormalizeCrashpadDatabasePath(root_prefix);
  if (!normalized.IsAbsolute() || normalized.ReferencesParent() ||
      !normalized_prefix.IsAbsolute() || normalized_prefix.ReferencesParent()) {
    return false;
  }

  normalized = NormalizeCrashpadDatabasePath(
      internal::RewritePlatformAncestorPath(normalized_prefix, normalized));
  if (normalized.empty() || !normalized.IsAbsolute() ||
      normalized.ReferencesParent()) {
    return false;
  }

  const std::vector<base::FilePath::StringType> components =
      normalized.GetComponents();
  const std::vector<base::FilePath::StringType> prefix_components =
      normalized_prefix.GetComponents();
  if (components.empty() || components[0] != FILE_PATH_LITERAL("/") ||
      prefix_components.empty() ||
      components.size() < prefix_components.size() ||
      !std::equal(prefix_components.begin(), prefix_components.end(),
                  components.begin())) {
    return false;
  }

  base::FilePath current = normalized_prefix;
  for (size_t i = prefix_components.size() - 1; i + 1 < components.size();
       ++i) {
    if (i >= prefix_components.size()) {
      if (components[i] == FILE_PATH_LITERAL(".")) {
        continue;
      }
      current = current.Append(components[i]);
    }
    struct stat st = {};
    if (lstat(current.value().c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) {
      return false;
    }
    if (st.st_uid == 0) {
      if ((st.st_mode & (S_IWGRP | S_IWOTH)) != 0) {
        return false;
      }
    } else if (target_uid != 0 && st.st_uid == target_uid) {
      if ((st.st_mode & S_IWOTH) != 0) {
        return false;
      }
    } else {
      return false;
    }
  }

  return true;
}

}  // namespace

// static
std::optional<ScopedEffectiveCredentials> ScopedEffectiveCredentials::SwitchTo(
    uid_t uid,
    gid_t gid) {
  const uid_t orig_euid = geteuid();
  if (orig_euid != 0) {
    return ScopedEffectiveCredentials();
  }
  const gid_t orig_egid = getegid();
  if (uid == 0 && gid == orig_egid) {
    return ScopedEffectiveCredentials();
  }

  if (!IsSingleThreaded()) {
    return std::nullopt;
  }

  const int ngroups = getgroups(0, nullptr);
  if (ngroups < 0) {
    PLOG(ERROR) << "Failed to query supplementary groups";
    return std::nullopt;
  }
  std::vector<gid_t> orig_groups(static_cast<size_t>(ngroups));
  if (ngroups > 0) {
    const int actual = getgroups(ngroups, orig_groups.data());
    if (actual < 0) {
      PLOG(ERROR) << "Failed to read supplementary groups";
      return std::nullopt;
    }
    orig_groups.resize(static_cast<size_t>(actual));
  }

  if (internal::SetSupplementaryGroups({}) != 0) {
    PLOG(ERROR) << "Failed to clear supplementary groups";
    return std::nullopt;
  }
  if (setegid(gid) != 0) {
    PLOG(ERROR) << "Failed to set effective GID to " << gid;
    PCHECK(internal::SetSupplementaryGroups(orig_groups) == 0);
    return std::nullopt;
  }
  if (uid != 0 && seteuid(uid) != 0) {
    PLOG(ERROR) << "Failed to set effective UID to " << uid;
    PCHECK(setegid(orig_egid) == 0);
    PCHECK(internal::SetSupplementaryGroups(orig_groups) == 0);
    return std::nullopt;
  }

  return ScopedEffectiveCredentials(orig_euid, orig_egid,
                                    std::move(orig_groups));
}

ScopedEffectiveCredentials::ScopedEffectiveCredentials() = default;

ScopedEffectiveCredentials::ScopedEffectiveCredentials(
    uid_t orig_euid,
    gid_t orig_egid,
    std::vector<gid_t> orig_groups)
    : active_(true),
      orig_euid_(orig_euid),
      orig_egid_(orig_egid),
      orig_groups_(std::move(orig_groups)) {}

ScopedEffectiveCredentials::ScopedEffectiveCredentials(
    ScopedEffectiveCredentials&& other) noexcept
    : active_(std::exchange(other.active_, false)),
      orig_euid_(other.orig_euid_),
      orig_egid_(other.orig_egid_),
      orig_groups_(std::move(other.orig_groups_)) {}

ScopedEffectiveCredentials::~ScopedEffectiveCredentials() {
  if (!active_) {
    return;
  }
  if (geteuid() != orig_euid_) {
    PCHECK(seteuid(orig_euid_) == 0);
  }
  PCHECK(setegid(orig_egid_) == 0);
  PCHECK(internal::SetSupplementaryGroups(orig_groups_) == 0);
}

bool IsSingleThreadedForTesting() {
  CHECK_IS_TEST();
  return IsSingleThreaded();
}

bool IsSingleThreadCountForTesting(std::optional<size_t> thread_count) {
  CHECK_IS_TEST();
  return IsSingleThreadCount(thread_count);
}

bool HasTrustedCrashpadDatabaseAncestors(const base::FilePath& database_path,
                                         uid_t target_uid) {
  return HasTrustedCrashpadDatabaseAncestorsImpl(
      database_path, target_uid, base::FilePath(FILE_PATH_LITERAL("/")));
}

bool HasTrustedCrashpadDatabaseAncestorsForTesting(
    const base::FilePath& database_path,
    uid_t target_uid,
    const base::FilePath& root_prefix) {
  return HasTrustedCrashpadDatabaseAncestorsImpl(database_path, target_uid,
                                                 root_prefix);
}

bool IsInitializedCrashpadDatabase(const base::FilePath& database_path) {
  if (database_path.empty()) {
    return false;
  }
  const base::FilePath normalized_path =
      NormalizeCrashpadDatabasePath(database_path);
  struct stat root_st = {};
  if (lstat(normalized_path.value().c_str(), &root_st) != 0 ||
      !S_ISDIR(root_st.st_mode)) {
    return false;
  }
  const mode_t forbidden_mode =
      root_st.st_uid == 0 ? (S_IWGRP | S_IWOTH) : S_IWOTH;
  if ((root_st.st_mode & forbidden_mode) != 0) {
    return false;
  }
  const auto is_matching_subdir = [&root_st,
                                   forbidden_mode](const base::FilePath& path) {
    struct stat st = {};
    return lstat(path.value().c_str(), &st) == 0 && S_ISDIR(st.st_mode) &&
           st.st_uid == root_st.st_uid && (st.st_mode & forbidden_mode) == 0;
  };
  return is_matching_subdir(normalized_path.Append("new")) &&
         is_matching_subdir(normalized_path.Append("pending")) &&
         is_matching_subdir(normalized_path.Append("completed")) &&
         is_matching_subdir(normalized_path.Append("attachments"));
}

namespace internal {

std::optional<base::ScopedClosureRunner> PrepareDatabaseForInspection(
    const base::FilePath& normalized_path,
    CrashpadDatabaseManager::Logger& logger) {
  struct stat st = {};
  if (lstat(normalized_path.value().c_str(), &st) != 0 ||
      !S_ISDIR(st.st_mode)) {
    logger.LogError("Crash database directory does not exist: " +
                    normalized_path.AsUTF8Unsafe());
    return std::nullopt;
  }
  if (geteuid() == 0) {
    if (!HasTrustedCrashpadDatabaseAncestors(normalized_path, st.st_uid) ||
        (st.st_uid == 0 && (st.st_mode & (S_IWGRP | S_IWOTH)) != 0)) {
      logger.LogError(
          "Refusing to inspect crash database with untrusted "
          "path or permissions as root: " +
          normalized_path.AsUTF8Unsafe());
      return std::nullopt;
    }
  }
  std::optional<ScopedEffectiveCredentials> creds =
      ScopedEffectiveCredentials::SwitchTo(st.st_uid, st.st_gid);
  if (!creds.has_value()) {
    logger.LogError("Unable to adopt owner credentials for crash database: " +
                    normalized_path.AsUTF8Unsafe());
    return std::nullopt;
  }
  return base::ScopedClosureRunner(
      base::DoNothingWithBoundArgs(std::move(*creds)));
}

}  // namespace internal

}  // namespace remoting
