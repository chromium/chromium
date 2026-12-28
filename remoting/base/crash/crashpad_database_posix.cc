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
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/no_destructor.h"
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
    // Note: POSIX mode bits only; macOS NFSv4 extended ACLs are not evaluated.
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

class SystemCredentialSyscalls : public ScopedEffectiveCredentials::Syscalls {
 public:
  uid_t GetEuid() const override { return geteuid(); }
  gid_t GetEgid() const override { return getegid(); }
  std::optional<size_t> GetThreadCount() const override {
    return internal::GetCurrentProcessThreadCount();
  }
  std::optional<std::vector<gid_t>> GetGroups() const override {
    const int ngroups = getgroups(0, nullptr);
    if (ngroups < 0) {
      PLOG(ERROR) << "Failed to query supplementary groups";
      return std::nullopt;
    }
    std::vector<gid_t> groups(static_cast<size_t>(ngroups));
    if (ngroups > 0) {
      const int actual = getgroups(ngroups, groups.data());
      if (actual < 0) {
        PLOG(ERROR) << "Failed to read supplementary groups";
        return std::nullopt;
      }
      groups.resize(static_cast<size_t>(actual));
    }
    return groups;
  }
  int SetGroups(base::span<const gid_t> groups) override {
    return internal::SetSupplementaryGroups(groups);
  }
  int SetEgid(gid_t gid) override { return setegid(gid); }
  int SetEuid(uid_t uid) override { return seteuid(uid); }
};

ScopedEffectiveCredentials::Syscalls& GetSystemCredentialSyscalls() {
  static base::NoDestructor<SystemCredentialSyscalls> syscalls;
  return *syscalls;
}

}  // namespace

ScopedEffectiveCredentials::Syscalls::~Syscalls() = default;

// static
std::optional<ScopedEffectiveCredentials> ScopedEffectiveCredentials::SwitchTo(
    uid_t uid,
    gid_t gid) {
  return SwitchToImpl(uid, gid, GetSystemCredentialSyscalls());
}

// static
std::optional<ScopedEffectiveCredentials>
ScopedEffectiveCredentials::SwitchToForTesting(uid_t uid,
                                               gid_t gid,
                                               Syscalls& syscalls) {
  CHECK_IS_TEST();
  return SwitchToImpl(uid, gid, syscalls);
}

// static
std::optional<ScopedEffectiveCredentials>
ScopedEffectiveCredentials::SwitchToImpl(uid_t uid,
                                         gid_t gid,
                                         Syscalls& syscalls) {
  const uid_t orig_euid = syscalls.GetEuid();
  if (orig_euid != 0) {
    return ScopedEffectiveCredentials();
  }
  const gid_t orig_egid = syscalls.GetEgid();
  if (uid == 0 && gid == orig_egid) {
    return ScopedEffectiveCredentials();
  }
  if (uid != 0 && gid == 0) {
    LOG(ERROR) << "Refusing to switch to non-root UID " << uid << " with GID 0";
    return std::nullopt;
  }

  if (!IsSingleThreadCount(syscalls.GetThreadCount())) {
    return std::nullopt;
  }

  std::optional<std::vector<gid_t>> orig_groups = syscalls.GetGroups();
  if (!orig_groups.has_value()) {
    return std::nullopt;
  }

  if (syscalls.SetGroups({}) != 0) {
    PLOG(ERROR) << "Failed to clear supplementary groups";
    return std::nullopt;
  }
  if (syscalls.SetEgid(gid) != 0) {
    PLOG(ERROR) << "Failed to set effective GID to " << gid;
    // Restore supplementary groups before effective GID: on macOS/XNU,
    // `setgroups()` overwrites `cr_groups[0]` (the effective GID).
    PCHECK(syscalls.SetGroups(*orig_groups) == 0);
    PCHECK(syscalls.SetEgid(orig_egid) == 0);
    return std::nullopt;
  }
  if (uid != 0 && syscalls.SetEuid(uid) != 0) {
    PLOG(ERROR) << "Failed to set effective UID to " << uid;
    PCHECK(syscalls.SetGroups(*orig_groups) == 0);
    PCHECK(syscalls.SetEgid(orig_egid) == 0);
    return std::nullopt;
  }

  return ScopedEffectiveCredentials(orig_euid, orig_egid,
                                    std::move(*orig_groups), syscalls);
}

ScopedEffectiveCredentials::ScopedEffectiveCredentials() = default;

ScopedEffectiveCredentials::ScopedEffectiveCredentials(
    uid_t orig_euid,
    gid_t orig_egid,
    std::vector<gid_t> orig_groups,
    Syscalls& syscalls)
    : orig_euid_(orig_euid),
      orig_egid_(orig_egid),
      orig_groups_(std::move(orig_groups)),
      syscalls_(&syscalls) {}

ScopedEffectiveCredentials::ScopedEffectiveCredentials(
    ScopedEffectiveCredentials&& other) noexcept
    : orig_euid_(other.orig_euid_),
      orig_egid_(other.orig_egid_),
      orig_groups_(std::move(other.orig_groups_)),
      syscalls_(std::exchange(other.syscalls_, nullptr)) {}

ScopedEffectiveCredentials::~ScopedEffectiveCredentials() {
  if (!syscalls_) {
    return;
  }
  if (syscalls_->GetEuid() != orig_euid_) {
    PCHECK(syscalls_->SetEuid(orig_euid_) == 0);
  }
  // Restore supplementary groups before effective GID: on macOS/XNU,
  // `setgroups()` overwrites `cr_groups[0]` (the effective GID), so calling
  // `setegid()` last ensures `orig_egid_` is preserved even when `orig_groups_`
  // is empty or `orig_groups_[0] != orig_egid_`.
  PCHECK(syscalls_->SetGroups(orig_groups_) == 0);
  PCHECK(syscalls_->SetEgid(orig_egid_) == 0);
}

bool IsSingleThreadedForTesting() {
  CHECK_IS_TEST();
  return IsSingleThreadCount(internal::GetCurrentProcessThreadCount());
}

bool IsSingleThreadCountForTesting(std::optional<size_t> thread_count) {
  CHECK_IS_TEST();
  return IsSingleThreadCount(thread_count);
}

bool IsTrustedCrashpadDatabaseOwnerAndMode(uid_t uid, gid_t gid, mode_t mode) {
  if (uid == 0) {
    return (mode & (S_IWGRP | S_IWOTH)) == 0;
  }
  return gid != 0 && (mode & S_IWOTH) == 0;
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
        !IsTrustedCrashpadDatabaseOwnerAndMode(st.st_uid, st.st_gid,
                                               st.st_mode)) {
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
