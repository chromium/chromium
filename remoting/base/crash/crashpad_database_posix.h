// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_BASE_CRASH_CRASHPAD_DATABASE_POSIX_H_
#define REMOTING_BASE_CRASH_CRASHPAD_DATABASE_POSIX_H_

// POSIX-specific Crashpad database inspection helpers shared by
// `CrashpadDatabaseManager` and the Crashpad CLI tester: scoped effective
// credential switching, trusted ancestor validation, their test hooks, and the
// POSIX-only internal OS hooks implemented per POSIX platform. Cross-platform
// database management belongs in `crashpad_database_manager.h`, and
// cross-platform internal hooks belong in `crashpad_database_platform.h`.

#include <stddef.h>
#include <sys/types.h>

#include <optional>
#include <vector>

#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"

namespace base {
class FilePath;
}  // namespace base

namespace remoting {

// Temporarily switches the calling process's effective GID/UID (and clears
// supplementary groups) when running with effective UID 0 so Crashpad database
// inspection runs with the database owner's credentials rather than creating
// root-owned files/metadata or following user-controlled symlinks as root.
// Restores the original effective credentials on destruction. Because
// `seteuid`/`setegid`/`setgroups` mutate process-wide credentials, only use
// this in single-threaded CLI tools (on macOS, call before starting any threads
// or dispatch work: the `task_threads()` check is a snapshot and cannot detect
// workqueue threads XNU starts later, and `setgroups()` restores at most
// NGROUPS_MAX (16) groups and opts out of `gmuid` dynamic group membership).
// When `geteuid() != 0` or the target matches `0:getegid()`, `SwitchTo()`
// succeeds as a no-op; switching to a non-root UID with GID 0 is rejected.
class ScopedEffectiveCredentials {
 public:
  // Narrow OS-boundary interface for testing credential transitions without
  // mutating real process credentials or requiring root privileges.
  class Syscalls {
   public:
    Syscalls() = default;
    Syscalls(const Syscalls&) = delete;
    Syscalls& operator=(const Syscalls&) = delete;
    virtual ~Syscalls();
    virtual uid_t GetEuid() const = 0;
    virtual gid_t GetEgid() const = 0;
    virtual std::optional<size_t> GetThreadCount() const = 0;
    virtual std::optional<std::vector<gid_t>> GetGroups() const = 0;
    virtual int SetGroups(base::span<const gid_t> groups) = 0;
    virtual int SetEgid(gid_t gid) = 0;
    virtual int SetEuid(uid_t uid) = 0;
  };

  static std::optional<ScopedEffectiveCredentials> SwitchTo(uid_t uid,
                                                            gid_t gid);
  // Test-only variant injecting a fake OS boundary. `syscalls` must outlive the
  // returned `ScopedEffectiveCredentials` instance, which retains a pointer to
  // it for credential restoration on destruction.
  static std::optional<ScopedEffectiveCredentials>
  SwitchToForTesting(uid_t uid, gid_t gid, Syscalls& syscalls);

  ScopedEffectiveCredentials(ScopedEffectiveCredentials&& other) noexcept;
  ScopedEffectiveCredentials& operator=(ScopedEffectiveCredentials&&) = delete;
  ~ScopedEffectiveCredentials();

 private:
  static std::optional<ScopedEffectiveCredentials>
  SwitchToImpl(uid_t uid, gid_t gid, Syscalls& syscalls);

  ScopedEffectiveCredentials();
  ScopedEffectiveCredentials(uid_t orig_euid,
                             gid_t orig_egid,
                             std::vector<gid_t> orig_groups,
                             Syscalls& syscalls);

  uid_t orig_euid_ = 0;
  gid_t orig_egid_ = 0;
  std::vector<gid_t> orig_groups_;
  // Non-null when this instance owns a credential switch to restore on
  // destruction; the pointee must outlive this.
  raw_ptr<Syscalls> syscalls_ = nullptr;
};

// Test-only hooks for exercising `ScopedEffectiveCredentials`'s thread-count
// check and its `== 1` predicate boundary.
bool IsSingleThreadedForTesting();
bool IsSingleThreadCountForTesting(std::optional<size_t> thread_count);

// Validates owner UID/GID and mode bits of a Crashpad database directory before
// root adopts its owner credentials: root-owned directories must not be group-
// or world-writable, and non-root directories must not have GID 0 (e.g. macOS
// `wheel` inheritance from `/private/tmp`) or be world-writable.
bool IsTrustedCrashpadDatabaseOwnerAndMode(uid_t uid, gid_t gid, mode_t mode);

// Validates that `database_path` contains no `..` traversal components and that
// every ancestor directory from `/` down to its parent is a real directory (not
// a symlink, except for macOS's root-owned `/var` -> `private/var` system link)
// owned by root (not group- or world-writable) or, when `target_uid != 0`, by
// `target_uid` (not world-writable). Mode checks inspect POSIX permission bits
// only and do not evaluate macOS NFSv4 extended ACLs. Intended for use by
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

namespace internal {

// Calls `setgroups()` with platform-appropriate count type.
int SetSupplementaryGroups(base::span<const gid_t> groups);

// Returns the current process's thread count, or `std::nullopt` on error.
std::optional<size_t> GetCurrentProcessThreadCount();

// Applies any platform-specific ancestor path normalization (for example,
// system root symlinks) and returns the rewritten path for ancestor
// ownership/mode verification.
base::FilePath RewritePlatformAncestorPath(
    const base::FilePath& normalized_prefix,
    const base::FilePath& normalized_path);

}  // namespace internal

}  // namespace remoting

#endif  // REMOTING_BASE_CRASH_CRASHPAD_DATABASE_POSIX_H_
