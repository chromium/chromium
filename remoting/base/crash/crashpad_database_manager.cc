// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/base/crash/crashpad_database_manager.h"

#include <stddef.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/callback_helpers.h"
#include "base/no_destructor.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/time/time.h"
#include "remoting/base/crash/crashpad_database_platform.h"
#include "third_party/crashpad/crashpad/client/crash_report_database.h"
#include "third_party/crashpad/crashpad/client/settings.h"

namespace remoting {
namespace {

// Maximum number of crash reports to log. Reports are sorted by timestamp so
// the most recent N reports will be logged.
const size_t kMaxReportsToLog = 2;

// Maximum number of crash reports to retain in the database. When the database
// contains more than this number, the oldest ones will be deleted, regardless
// of `kMaxReportAgeDays`.
const size_t kMaxReportsToRetain = 20;

// Maximum number of days to keep reports around in the local database.
const size_t kMaxReportAgeDays = 7;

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

base::FilePath NormalizeCrashpadDatabasePath(const base::FilePath& path) {
  base::FilePath normalized = path.StripTrailingSeparators();
  while (normalized.BaseName().value() == base::FilePath::kCurrentDirectory &&
         normalized != normalized.DirName()) {
    normalized = normalized.DirName().StripTrailingSeparators();
  }
  return normalized;
}

base::FilePath GetCrashpadDatabasePath() {
  static const base::NoDestructor<base::FilePath> database_path(
      internal::ResolveCrashpadDatabasePath(/*allow_create_temp_dir=*/true));
  return *database_path;
}

base::FilePath GetCrashpadDatabasePathWithoutCreating() {
  return internal::ResolveCrashpadDatabasePath(/*allow_create_temp_dir=*/false);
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
  return InitializeCrashpadDatabaseAtResolvedPath(
      database_path.empty() ? GetCrashpadDatabasePath() : database_path);
}

bool CrashpadDatabaseManager::InitializeCrashpadDatabaseAtResolvedPath(
    const base::FilePath& target_database_path) {
  Reset();
  if (target_database_path.empty()) {
    logger_->LogError("Crash database path is empty.");
    return false;
  }
  base::File::Error error;
  if (!base::CreateDirectoryAndGetError(target_database_path, &error)) {
    logger_->LogError("Unable to get directory for crash database: " +
                      target_database_path.AsUTF8Unsafe());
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

  std::optional<base::ScopedClosureRunner> inspection_guard =
      internal::PrepareDatabaseForInspection(target_database_path, *logger_);
  return InspectPreparedCrashpadDatabase(target_database_path,
                                         std::move(inspection_guard));
}

bool CrashpadDatabaseManager::InspectPreparedCrashpadDatabase(
    const base::FilePath& target_database_path,
    std::optional<base::ScopedClosureRunner> inspection_guard) {
  if (!inspection_guard.has_value()) {
    return false;
  }

  // Crashpad's InitializeWithoutCreating() only skips creating the root
  // directory and still creates internal subdirectories (reports/attachments on
  // Windows; new/pending/completed/attachments on POSIX). Verify those
  // subdirectories already exist so inspection never creates database
  // directories in uninitialized locations. Note that on Linux, Crashpad's
  // GetCompletedReports()/GetPendingReports() still creates transient
  // per-report `<uuid>.lock` files (and may clean corrupt metadata), and on
  // macOS opening the database may write its initialization xattr, which is
  // why `inspection_guard` holds the database owner's credentials here.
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
  // Release the Crashpad database handle before `inspection_guard` restores
  // root privileges so mutating methods cannot later operate on a user-owned
  // database as root.
  database_.reset();
  inspection_guard.reset();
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
  logger_->Log("    path: " + report.file_path.AsUTF8Unsafe());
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
