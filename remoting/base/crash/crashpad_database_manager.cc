// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/base/crash/crashpad_database_manager.h"

#include <stdlib.h>

#include <algorithm>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/logging.h"
#include "base/no_destructor.h"
#include "base/path_service.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/time/time.h"
#include "remoting/base/branding.h"
#include "third_party/crashpad/crashpad/client/crash_report_database.h"
#include "third_party/crashpad/crashpad/client/settings.h"

#if BUILDFLAG(IS_WIN)
#include "base/base_paths.h"
#include "base/strings/utf_string_conversions.h"
#include "base/win/access_token.h"
#include "base/win/sid.h"
#else
#include <sys/stat.h>
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_LINUX)
#include <grp.h>
#include <sys/types.h>
#include <unistd.h>

#include "base/environment.h"
#include "remoting/base/file_path_util_linux.h"
#endif  // BUILDFLAG(IS_LINUX)

namespace remoting {
namespace {

#if !BUILDFLAG(IS_LINUX)
const base::FilePath::CharType kChromotingCrashpadDatabasePath[] =
    FILE_PATH_LITERAL("crashpad");
#endif

// Maximum number of crash reports to log. Reports are sorted by timestamp so
// the most recent N reports will be logged.
const size_t kMaxReportsToLog = 2;

// Maximum number of crash reports to retain in the database. When the database
// contains more than this number, the oldest ones will be deleted, regardless
// of `kMaxReportAgeDays`.
const size_t kMaxReportsToRetain = 20;

// Maximum number of days to keep reports around in the local database.
const size_t kMaxReportAgeDays = 7;

#if BUILDFLAG(IS_LINUX)
inline base::FilePath GetUnifiedCrashpadDatabasePath() {
  return GetVarLibDir().Append("crashpad");
}
#endif  // BUILDFLAG(IS_LINUX)

// Formats a `base::Time` as a UTC string ("YYYY-MM-DD HH:MM:SS UTC").
// We intentionally avoid `base::TimeFormatHTTP()` (and `//base:i18n` in
// general) because `remoting_crashpad_handler` is a minimal, standalone binary
// that does not initialize ICU or package `icudtl.dat`. Using ICU without
// initialization would cause the handler to crash.
std::string FormatTime(base::Time time) {
  base::Time::Exploded exploded;
  time.UTCExplode(&exploded);
  return base::StringPrintf("%04d-%02d-%02d %02d:%02d:%02d UTC", exploded.year,
                            exploded.month, exploded.day_of_month,
                            exploded.hour, exploded.minute, exploded.second);
}

}  // namespace

#if BUILDFLAG(IS_WIN)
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
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_LINUX)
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

  struct stat task_stat = {};
  if (stat("/proc/self/task", &task_stat) != 0) {
    PLOG(ERROR) << "Failed to stat /proc/self/task";
    return std::nullopt;
  }
  // `/proc/self/task` contains `.`, `..`, and one directory per thread, so
  // `st_nlink == 3` verifies that the process is single-threaded before
  // mutating process-wide credentials.
  if (task_stat.st_nlink != 3) {
    LOG(ERROR) << "Refusing to switch process-wide credentials in a "
                  "multi-threaded process";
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

  if (setgroups(0, nullptr) != 0) {
    PLOG(ERROR) << "Failed to clear supplementary groups";
    return std::nullopt;
  }
  if (setegid(gid) != 0) {
    PLOG(ERROR) << "Failed to set effective GID to " << gid;
    PCHECK(setgroups(orig_groups.size(),
                     orig_groups.empty() ? nullptr : orig_groups.data()) == 0);
    return std::nullopt;
  }
  if (uid != 0 && seteuid(uid) != 0) {
    PLOG(ERROR) << "Failed to set effective UID to " << uid;
    PCHECK(setegid(orig_egid) == 0);
    PCHECK(setgroups(orig_groups.size(),
                     orig_groups.empty() ? nullptr : orig_groups.data()) == 0);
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
  PCHECK(setgroups(orig_groups_.size(),
                   orig_groups_.empty() ? nullptr : orig_groups_.data()) == 0);
}
#endif  // BUILDFLAG(IS_LINUX)

base::FilePath NormalizeCrashpadDatabasePath(const base::FilePath& path) {
  base::FilePath normalized = path.StripTrailingSeparators();
  while (normalized.BaseName().value() == base::FilePath::kCurrentDirectory &&
         normalized != normalized.DirName()) {
    normalized = normalized.DirName().StripTrailingSeparators();
  }
  return normalized;
}

namespace {

#if BUILDFLAG(IS_LINUX)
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
#endif  // BUILDFLAG(IS_LINUX)

}  // namespace

#if BUILDFLAG(IS_LINUX)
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
#endif  // BUILDFLAG(IS_LINUX)

bool IsInitializedCrashpadDatabase(const base::FilePath& database_path) {
  if (database_path.empty()) {
    return false;
  }
  const base::FilePath normalized_path =
      NormalizeCrashpadDatabasePath(database_path);
#if BUILDFLAG(IS_WIN)
  return base::DirectoryExists(normalized_path) &&
         base::DirectoryExists(normalized_path.Append(L"reports")) &&
         base::DirectoryExists(normalized_path.Append(L"attachments"));
#else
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
#endif
}

namespace {

base::FilePath ResolveCrashpadDatabasePath(
    [[maybe_unused]] bool allow_create_temp_dir) {
#if BUILDFLAG(IS_WIN)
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
#elif BUILDFLAG(IS_LINUX)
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
#else
  return GetConfigDir().Append(kChromotingCrashpadDatabasePath);
#endif
}

}  // namespace

base::FilePath GetCrashpadDatabasePath() {
  static const base::NoDestructor<base::FilePath> database_path(
      ResolveCrashpadDatabasePath(/*allow_create_temp_dir=*/true));
  return *database_path;
}

base::FilePath GetCrashpadDatabasePathWithoutCreating() {
  return ResolveCrashpadDatabasePath(/*allow_create_temp_dir=*/false);
}

bool IsValidCrashpadUploadUrlOverride(std::string_view url) {
  if (url.empty() || url.size() > kMaxCrashpadUploadUrlChars ||
      url.find('#') != std::string_view::npos) {
    return false;
  }
  for (unsigned char c : url) {
    if (c <= 0x20 || c >= 0x7f) {
      return false;
    }
  }

  constexpr std::string_view kHttpsPrefix = "https://";
  constexpr std::string_view kHttpPrefix = "http://";
  bool is_http = false;
  size_t scheme_len = 0;
  if (base::StartsWith(url, kHttpsPrefix, base::CompareCase::SENSITIVE)) {
    scheme_len = kHttpsPrefix.size();
  } else if (base::StartsWith(url, kHttpPrefix, base::CompareCase::SENSITIVE)) {
    is_http = true;
    scheme_len = kHttpPrefix.size();
  } else {
    return false;
  }

  const size_t authority_end = url.find_first_of("/?", scheme_len);
  if (authority_end == std::string_view::npos || url[authority_end] != '/') {
    return false;
  }

  const std::string_view authority =
      url.substr(scheme_len, authority_end - scheme_len);
  if (authority.empty() || authority.find('@') != std::string_view::npos) {
    return false;
  }

  std::string_view host = authority;
  const size_t colon_pos = authority.find(':');
  if (colon_pos != std::string_view::npos) {
    host = authority.substr(0, colon_pos);
    const std::string_view port_str = authority.substr(colon_pos + 1);
    unsigned int port = 0;
    if (port_str.empty() ||
        !std::ranges::all_of(port_str,
                             [](char c) { return base::IsAsciiDigit(c); }) ||
        !base::StringToUint(port_str, &port) || port < 1 || port > 65535) {
      return false;
    }
  }

  if (host.empty() || host.front() == '.' || host.back() == '.' ||
      host.front() == '-' || host.back() == '-' ||
      host.find("..") != std::string_view::npos ||
      host.find(".-") != std::string_view::npos ||
      host.find("-.") != std::string_view::npos ||
      !std::ranges::all_of(host, [](char c) {
        return base::IsAsciiAlphaNumeric(c) || c == '.' || c == '-';
      })) {
    return false;
  }

  if (is_http && host != "127.0.0.1" &&
      !base::EqualsCaseInsensitiveASCII(host, "localhost")) {
    return false;
  }

  return true;
}

CrashpadDatabaseManager::CrashpadDatabaseManager(Logger& logger)
    : logger_(logger) {}

CrashpadDatabaseManager::~CrashpadDatabaseManager() = default;

bool CrashpadDatabaseManager::InitializeCrashpadDatabase(
    const base::FilePath& database_path) {
  Reset();
  base::FilePath target_database_path =
      database_path.empty() ? GetCrashpadDatabasePath() : database_path;
  base::File::Error error;
  if (!base::CreateDirectoryAndGetError(target_database_path, &error)) {
#if BUILDFLAG(IS_WIN)
    logger_->LogError("Unable to get directory for crash database: " +
                      base::WideToUTF8(target_database_path.value()));
#else
    logger_->LogError("Unable to get directory for crash database: " +
                      target_database_path.value());
#endif
    logger_->LogError("File Error: " + base::File::ErrorToString(error));
    return false;
  }
  database_ = crashpad::CrashReportDatabase::Initialize(target_database_path);
  if (!database_) {
    logger_->LogError("Unable to initialize crash database");
    return false;
  }

  // Load and sort the completed and pending crash reports.
  if (!LoadCompletedReports() || !LoadPendingReports()) {
    Reset();
    return false;
  }

  reports_loaded_ = true;
  return true;
}

bool CrashpadDatabaseManager::InitializeCrashpadDatabaseWithoutCreating(
    const base::FilePath& database_path) {
  Reset();
  base::FilePath target_database_path =
      database_path.empty() ? GetCrashpadDatabasePathWithoutCreating()
                            : database_path;
  if (target_database_path.empty()) {
    logger_->LogError("Crash database path is empty.");
    return false;
  }
  target_database_path = NormalizeCrashpadDatabasePath(target_database_path);

#if BUILDFLAG(IS_LINUX)
  struct stat st = {};
  if (lstat(target_database_path.value().c_str(), &st) != 0 ||
      !S_ISDIR(st.st_mode)) {
    logger_->LogError("Crash database directory does not exist: " +
                      target_database_path.AsUTF8Unsafe());
    return false;
  }
  if (geteuid() == 0) {
    if (!HasTrustedCrashpadDatabaseAncestors(target_database_path, st.st_uid) ||
        (st.st_uid == 0 && (st.st_mode & (S_IWGRP | S_IWOTH)) != 0)) {
      logger_->LogError(
          "Refusing to inspect crash database with untrusted "
          "path or permissions as root: " +
          target_database_path.AsUTF8Unsafe());
      return false;
    }
  }
  std::optional<ScopedEffectiveCredentials> creds =
      ScopedEffectiveCredentials::SwitchTo(st.st_uid, st.st_gid);
  if (!creds.has_value()) {
    logger_->LogError("Unable to adopt owner credentials for crash database: " +
                      target_database_path.AsUTF8Unsafe());
    return false;
  }
#else
  if (!base::DirectoryExists(target_database_path)) {
    logger_->LogError("Crash database directory does not exist: " +
                      target_database_path.AsUTF8Unsafe());
    return false;
  }
#endif

  // Crashpad's InitializeWithoutCreating() only skips creating the root
  // directory and still creates internal subdirectories (reports/attachments on
  // Windows; new/pending/completed/attachments on POSIX). Verify those
  // subdirectories already exist so inspection never creates database
  // directories in uninitialized locations. Note that on POSIX, Crashpad's
  // GetCompletedReports()/GetPendingReports() still creates transient
  // per-report `<uuid>.lock` files (and may clean corrupt metadata), which is
  // why `ScopedEffectiveCredentials` switches to the database owner above.
  if (!IsInitializedCrashpadDatabase(target_database_path)) {
    logger_->LogError("Crash database directory is not initialized: " +
                      target_database_path.AsUTF8Unsafe());
    return false;
  }

  database_ = crashpad::CrashReportDatabase::InitializeWithoutCreating(
      target_database_path);
  if (!database_) {
    logger_->LogError("Unable to open existing crash database: " +
                      target_database_path.AsUTF8Unsafe());
    return false;
  }

  const bool loaded = LoadCompletedReports() && LoadPendingReports();
  // Release the Crashpad database handle before `ScopedEffectiveCredentials`
  // restores root privileges so mutating methods cannot later operate on a
  // user-owned database as root.
  database_.reset();
  if (!loaded) {
    Reset();
    return false;
  }

  reports_loaded_ = true;
  return true;
}

bool CrashpadDatabaseManager::EnableReportUploads() {
  if (!database_ || !database_->GetSettings()->SetUploadsEnabled(true)) {
    logger_->LogError("Unable to enable Crashpad report uploads");
    return false;
  }
  return true;
}

void CrashpadDatabaseManager::LogCompletedCrashpadReports() {
  if (!reports_loaded_) {
    logger_->LogError("Crashpad database has not been initialized");
    return;
  }

  LogCrashReports(completed_reports_, "Completed");
}

void CrashpadDatabaseManager::LogPendingCrashpadReports() {
  if (!reports_loaded_) {
    logger_->LogError("Crashpad database has not been initialized");
    return;
  }

  LogCrashReports(pending_reports_, "Pending");
}

bool CrashpadDatabaseManager::CleanupCompletedCrashpadReports() {
  if (!database_) {
    logger_->LogError("Crashpad database has not been initialized");
    return false;
  }

  CleanupCrashReports(completed_reports_);
  // Reload the completed reports since we may have deleted some entries.
  return LoadCompletedReports();
}

// private

void CrashpadDatabaseManager::Reset() {
  database_.reset();
  reports_loaded_ = false;
  completed_reports_.clear();
  pending_reports_.clear();
}

bool CrashpadDatabaseManager::LoadCompletedReports() {
  completed_reports_.clear();
  crashpad::CrashReportDatabase::OperationStatus status =
      database_->GetCompletedReports(&completed_reports_);
  if (status != crashpad::CrashReportDatabase::OperationStatus::kNoError) {
    logger_->LogError("Unable to read completed crash reports: " +
                      base::NumberToString(status));
    return false;
  }
  SortCrashReports(completed_reports_);
  return true;
}

bool CrashpadDatabaseManager::LoadPendingReports() {
  pending_reports_.clear();
  crashpad::CrashReportDatabase::OperationStatus status =
      database_->GetPendingReports(&pending_reports_);
  if (status != crashpad::CrashReportDatabase::OperationStatus::kNoError) {
    logger_->LogError("Unable to read pending crash reports: " +
                      base::NumberToString(status));
    return false;
  }
  SortCrashReports(pending_reports_);
  return true;
}

void CrashpadDatabaseManager::SortCrashReports(
    std::vector<crashpad::CrashReportDatabase::Report>& reports) {
  std::sort(reports.begin(), reports.end(),
            [](crashpad::CrashReportDatabase::Report const& a,
               crashpad::CrashReportDatabase::Report const& b) {
              return a.creation_time > b.creation_time;
            });
}

void CrashpadDatabaseManager::LogCrashReportInfo(
    const crashpad::CrashReportDatabase::Report& report) {
  const std::string& id = report.id;
  // `id` will only be assigned if the report has been successfully uploaded.
  if (id.empty()) {
    logger_->Log("  Crash id: <unassigned>");
  } else {
    logger_->Log("  Crash id: " + id + " (http://go/crash/" + id + ")");
  }
#if BUILDFLAG(IS_WIN)
  logger_->Log("    path: " + base::WideToUTF8(report.file_path.value()));
#else
  logger_->Log("    path: " + report.file_path.value());
#endif
  logger_->Log("    uuid: " + report.uuid.ToString());
  logger_->Log("    created: " +
               FormatTime(base::Time::FromTimeT(report.creation_time)));
  std::string uploaded = report.uploaded ? "yes" : "no";
  logger_->Log("    uploaded: " + uploaded + " (attempts: " +
               base::NumberToString(report.upload_attempts) + ")");
}

void CrashpadDatabaseManager::LogCrashReports(
    std::vector<crashpad::CrashReportDatabase::Report>& reports,
    std::string_view report_type) {
  size_t num_reports = reports.size();
  if (num_reports > kMaxReportsToLog) {
    logger_->Log("Recent " + std::string(report_type) + " crash reports: " +
                 base::NumberToString(num_reports) + " (most recent " +
                 base::NumberToString(kMaxReportsToLog) + " shown)");
  } else {
    logger_->Log("Recent " + std::string(report_type) +
                 " crash reports: " + base::NumberToString(num_reports));
  }

  for (size_t i = 0; i < num_reports && i < kMaxReportsToLog; ++i) {
    LogCrashReportInfo(reports[i]);
  }
}

bool CrashpadDatabaseManager::CleanupCrashReports(
    std::vector<crashpad::CrashReportDatabase::Report>& reports) {
  if (!database_) {
    return false;
  }

  // Cleanup the oldest reports if we have too many in the database.
  size_t num_reports = reports.size();
  if (num_reports > kMaxReportsToRetain) {
    logger_->Log("Too many crash reports in database. Retaining most recent " +
                 base::NumberToString(kMaxReportsToRetain));
    for (size_t i = kMaxReportsToRetain; i < num_reports; ++i) {
      const auto& report = reports[i];
      std::string creation_time =
          FormatTime(base::Time::FromTimeT(report.creation_time));
      logger_->Log("  Deleting crash report: " + report.id + " (" +
                   report.uuid.ToString() + ") " + creation_time);
      auto status = database_->DeleteReport(report.uuid);
      if (status != crashpad::CrashReportDatabase::OperationStatus::kNoError) {
        logger_->LogError(
            "  Unable to delete crash report: " + base::NumberToString(status) +
            " " + report.id + " (" + report.uuid.ToString() + ")");
        return false;
      }
    }
    reports.resize(kMaxReportsToRetain);
  }

  base::Time now = base::Time::Now();
  base::Time threshold = now - base::Days(kMaxReportAgeDays);

  // Cleanup old uploaded reports.
  bool header_shown = false;
  for (const auto& report : reports) {
    base::Time created = base::Time::FromTimeT(report.creation_time);
    if (report.uploaded && created < threshold) {
      if (!header_shown) {
        header_shown = true;
        logger_->Log("Deleting uploaded crash reports older than " +
                     base::NumberToString(kMaxReportAgeDays) + " days:");
      }
      logger_->Log("  Deleting crash report: " + report.id + " (" +
                   FormatTime(created) + ")");
      auto status = database_->DeleteReport(report.uuid);
      if (status != crashpad::CrashReportDatabase::OperationStatus::kNoError) {
        logger_->LogError("  Unable to delete uploaded crash report: " +
                          base::NumberToString(status) + " " + report.id +
                          " (" + report.uuid.ToString() + ")");
        return false;
      }
    }
  }

  // Cleanup old reports that haven't been uploaded.
  header_shown = false;
  for (const auto& report : reports) {
    base::Time created = base::Time::FromTimeT(report.creation_time);
    if (!report.uploaded && created < threshold) {
      if (!header_shown) {
        header_shown = true;
        logger_->Log("Deleting crash reports older than " +
                     base::NumberToString(kMaxReportAgeDays) + " days:");
      }
      // We need to log `uuid` here because only uploaded reports have an `id`.
      logger_->Log("  Deleting crash report: " + report.uuid.ToString() + " (" +
                   FormatTime(created) + ")");
      auto status = database_->DeleteReport(report.uuid);
      if (status != crashpad::CrashReportDatabase::OperationStatus::kNoError) {
        logger_->LogError("  Unable to delete old crash report: " +
                          base::NumberToString(status) + " (" +
                          report.uuid.ToString() + ")");
        return false;
      }
    }
  }
  return true;
}

}  // namespace remoting
