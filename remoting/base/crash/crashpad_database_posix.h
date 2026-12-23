// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_BASE_CRASH_CRASHPAD_DATABASE_POSIX_H_
#define REMOTING_BASE_CRASH_CRASHPAD_DATABASE_POSIX_H_

// POSIX-specific Crashpad database inspection helpers shared by
// `CrashpadDatabaseManager` and the Crashpad CLI tester: scoped effective
// credential switching, trusted ancestor validation, and their test hooks.
// Cross-platform database management belongs in `crashpad_database_manager.h`,
// and internal OS hooks belong in `crashpad_database_platform.h`.

#include <stddef.h>
#include <sys/types.h>

#include <optional>
#include <vector>

namespace base {
class FilePath;
}  // namespace base

namespace remoting {

// Temporarily switches the calling process's effective GID/UID (and clears
// supplementary groups) when running with effective UID 0 so Crashpad database
// inspection runs with the database owner's credentials rather than creating
// root-owned transient `.lock` files or following user-controlled symlinks as
// root. Restores the original effective credentials on destruction. Because
// `seteuid`/`setegid`/`setgroups` mutate process-wide credentials, only use
// this in single-threaded CLI tools. When `geteuid() != 0` or the target
// matches `0:getegid()`, `SwitchTo()` succeeds as a no-op.
class ScopedEffectiveCredentials {
 public:
  static std::optional<ScopedEffectiveCredentials> SwitchTo(uid_t uid,
                                                            gid_t gid);

  ScopedEffectiveCredentials(ScopedEffectiveCredentials&& other) noexcept;
  ScopedEffectiveCredentials& operator=(ScopedEffectiveCredentials&&) = delete;
  ~ScopedEffectiveCredentials();

 private:
  ScopedEffectiveCredentials();
  ScopedEffectiveCredentials(uid_t orig_euid,
                             gid_t orig_egid,
                             std::vector<gid_t> orig_groups);

  bool active_ = false;
  uid_t orig_euid_ = 0;
  gid_t orig_egid_ = 0;
  std::vector<gid_t> orig_groups_;
};

// Test-only hooks for exercising `ScopedEffectiveCredentials`'s thread-count
// check and its `== 1` predicate boundary.
bool IsSingleThreadedForTesting();
bool IsSingleThreadCountForTesting(std::optional<size_t> thread_count);

// Validates that `database_path` contains no `..` traversal components and that
// every ancestor directory from `/` down to its parent is a real directory (not
// a symlink) owned by root (not group- or world-writable) or, when
// `target_uid != 0`, by `target_uid` (not world-writable). Intended for use by
// processes running with effective UID 0 before adopting `target_uid` or
// allowing Crashpad to open `database_path` by path string.
bool HasTrustedCrashpadDatabaseAncestors(const base::FilePath& database_path,
                                         uid_t target_uid);

// Test-only variant of `HasTrustedCrashpadDatabaseAncestors()` that starts
// ancestor checks at `root_prefix` instead of `/` so tests running under `/tmp`
// can deterministically exercise checks on subdirectories under `root_prefix`.
bool HasTrustedCrashpadDatabaseAncestorsForTesting(
    const base::FilePath& database_path,
    uid_t target_uid,
    const base::FilePath& root_prefix);

}  // namespace remoting

#endif  // REMOTING_BASE_CRASH_CRASHPAD_DATABASE_POSIX_H_
