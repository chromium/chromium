// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_BASE_CRASH_CRASHPAD_DATABASE_MANAGER_H_
#define REMOTING_BASE_CRASH_CRASHPAD_DATABASE_MANAGER_H_

#include <stddef.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/files/file_path.h"
#include "base/memory/raw_ref.h"
#include "build/build_config.h"
#include "third_party/crashpad/crashpad/client/crash_report_database.h"

#if BUILDFLAG(IS_LINUX)
#include <sys/types.h>
#endif  // BUILDFLAG(IS_LINUX)

namespace remoting {

// Default production Crashpad upload endpoint.
inline constexpr char kDefaultCrashpadUploadUrl[] =
    "https://clients2.google.com/cr/report";

// Maximum length (excluding trailing NUL) of a Crashpad upload URL override,
// matching base::win::RegKey::ReadValue's 1024-wchar limit on Windows.
inline constexpr size_t kMaxCrashpadUploadUrlChars = 1023;

#if BUILDFLAG(IS_WIN)
// Returns true if the current process token's user SID is LocalSystem.
bool IsCurrentProcessLocalSystem();

// Returns true if the current process token's user SID is LocalService.
bool IsCurrentProcessLocalService();
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_LINUX)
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
#endif  // BUILDFLAG(IS_LINUX)

base::FilePath GetCrashpadDatabasePath();

// Resolves the default Crashpad database path like `GetCrashpadDatabasePath()`,
// but never creates a fallback temporary directory on Linux if no standard
// location exists (returning an empty path instead).
base::FilePath GetCrashpadDatabasePathWithoutCreating();

// Returns `path` with any trailing separators and trailing `.` path components
// stripped so POSIX `lstat()` inspects the final component itself rather than
// following a symlink.
base::FilePath NormalizeCrashpadDatabasePath(const base::FilePath& path);

// Returns true if `database_path` is an existing directory containing the
// internal subdirectories created by an initialized Crashpad database
// (`reports` and `attachments` on Windows; `new`, `pending`, `completed`, and
// `attachments` on POSIX).
bool IsInitializedCrashpadDatabase(const base::FilePath& database_path);

// Validates an admin-configured Crashpad upload URL override. Enforces a
// strict subset of URLs accepted by WinHttpCrackUrl, libcurl, and
// crashpad::CrackURL(): at most `kMaxCrashpadUploadUrlChars` ASCII characters,
// lowercase http:// or https:// scheme, ASCII hostname or IPv4 address (URL
// userinfo and IPv6 literals are not supported), optional numeric port, and a
// '/' resource path without a '#' fragment (CrashReportUploadThread appends
// query parameters to the end of the URL and http_transport_win.cc drops
// everything from '#' onward). Plain HTTP is restricted to loopback
// (127.0.0.1 or localhost) so minidumps cannot be sent in cleartext over a
// network.
bool IsValidCrashpadUploadUrlOverride(std::string_view url);

class CrashpadDatabaseManager {
 public:
  class Logger {
   public:
    virtual ~Logger() = default;

    virtual void Log(std::string_view message) const = 0;
    virtual void LogError(std::string_view message) const = 0;
  };

  explicit CrashpadDatabaseManager(Logger& logger);

  CrashpadDatabaseManager(const CrashpadDatabaseManager&) = delete;
  CrashpadDatabaseManager& operator=(const CrashpadDatabaseManager&) = delete;

  ~CrashpadDatabaseManager();

  // Initializes the database located at `database_path`. If `database_path` is
  // empty, falls back to `GetCrashpadDatabasePath()`.
  bool InitializeCrashpadDatabase(
      const base::FilePath& database_path = base::FilePath());
  // Opens an existing, initialized Crashpad database at `database_path` (or
  // `GetCrashpadDatabasePathWithoutCreating()` if empty) without creating root
  // or internal database directories (`reports`/`new`/`pending`/`completed`/
  // `attachments`). On Linux, when running with effective UID 0, validates
  // ancestor directories and temporarily switches to the database directory
  // owner's UID/GID while loading reports so Crashpad's transient per-report
  // `.lock` files are owned by the database owner. Because switching effective
  // credentials mutates process-wide state under glibc, when running as root on
  // Linux this method must only be called from single-threaded processes (and
  // fails closed if additional threads exist). Releases the underlying Crashpad
  // database handle before returning, so only `LogCompletedCrashpadReports()`
  // and `LogPendingCrashpadReports()` are supported afterward (mutating methods
  // require `InitializeCrashpadDatabase()`).
  bool InitializeCrashpadDatabaseWithoutCreating(
      const base::FilePath& database_path = base::FilePath());
  bool EnableReportUploads();

  void LogCompletedCrashpadReports();
  void LogPendingCrashpadReports();
  bool CleanupCompletedCrashpadReports();

 private:
  void Reset();
  bool LoadCompletedReports();
  bool LoadPendingReports();
  void SortCrashReports(
      std::vector<crashpad::CrashReportDatabase::Report>& reports);

  void LogCrashReportInfo(const crashpad::CrashReportDatabase::Report& report);
  void LogCrashReports(
      std::vector<crashpad::CrashReportDatabase::Report>& reports,
      std::string_view report_type);

  bool CleanupCrashReports(
      std::vector<crashpad::CrashReportDatabase::Report>& reports);

  const raw_ref<Logger> logger_;

  std::unique_ptr<crashpad::CrashReportDatabase> database_;
  bool reports_loaded_ = false;

  std::vector<crashpad::CrashReportDatabase::Report> completed_reports_;
  std::vector<crashpad::CrashReportDatabase::Report> pending_reports_;
};

}  // namespace remoting

#endif  // REMOTING_BASE_CRASH_CRASHPAD_DATABASE_MANAGER_H_
