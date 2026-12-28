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
#include "base/functional/callback_helpers.h"
#include "base/gtest_prod_util.h"
#include "base/memory/raw_ref.h"
#include "third_party/crashpad/crashpad/client/crash_report_database.h"

namespace remoting {

// Default production Crashpad upload endpoint.
inline constexpr char kDefaultCrashpadUploadUrl[] =
    "https://clients2.google.com/cr/report";

// Maximum length (excluding trailing NUL) of a Crashpad upload URL override,
// matching base::win::RegKey::ReadValue's 1024-wchar limit on Windows.
inline constexpr size_t kMaxCrashpadUploadUrlChars = 1023;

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
  // `attachments`). On Linux and macOS, when running with effective UID 0,
  // validates ancestor directories and the database directory itself (rejecting
  // group- or world-writable root-owned directories and non-root directories
  // with GID 0 or world-writable permissions), then temporarily switches to the
  // database directory owner's UID/GID while loading reports so Crashpad's
  // transient per-report `.lock` files or metadata cleanup (on Linux) and
  // initialization xattr writes (on macOS) run as the database owner. Because
  // switching effective credentials mutates process-wide state, when running as
  // root on Linux or macOS this method must only be called from single-threaded
  // processes (and fails closed if additional threads exist, except when the
  // target matches `0:getegid()`). Releases the underlying Crashpad database
  // handle before returning, so only `LogCompletedCrashpadReports()` and
  // `LogPendingCrashpadReports()` are supported afterward (mutating methods
  // require `InitializeCrashpadDatabase()`).
  bool InitializeCrashpadDatabaseWithoutCreating(
      const base::FilePath& database_path = base::FilePath());
  // Enables Crashpad report uploads in the database settings. Requires
  // `InitializeCrashpadDatabase()`; returns false before initialization or
  // after read-only `InitializeCrashpadDatabaseWithoutCreating()`.
  bool EnableReportUploads();

  void LogCompletedCrashpadReports();
  void LogPendingCrashpadReports();
  bool CleanupCompletedCrashpadReports();

 private:
  FRIEND_TEST_ALL_PREFIXES(CrashpadDatabaseManagerTest,
                           EmptyDatabasePathFailsInitialization);
  FRIEND_TEST_ALL_PREFIXES(CrashpadDatabaseManagerTest,
                           InspectionGuardRemainsLiveUntilInspectionCompletes);

  bool InitializeCrashpadDatabaseAtResolvedPath(
      const base::FilePath& target_database_path);
  // Loads reports from the normalized `target_database_path` while holding
  // `inspection_guard` (from `internal::PrepareDatabaseForInspection()`),
  // releasing the guard before returning. Returns false if the guard is
  // `std::nullopt`.
  bool InspectPreparedCrashpadDatabase(
      const base::FilePath& target_database_path,
      std::optional<base::ScopedClosureRunner> inspection_guard);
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
