// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <initializer_list>
#include <iostream>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>

#include "base/at_exit.h"
#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/logging.h"
#include "base/numerics/safe_conversions.h"
#include "base/process/process_handle.h"
#include "base/strings/string_number_conversions.h"
#include "build/build_config.h"
#include "remoting/base/crash/crashpad_database_manager.h"
#include "remoting/base/logging.h"
#include "remoting/host/crash/crashpad_tester.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>

#include "base/win/scoped_handle.h"
#else
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "remoting/base/crash/crashpad_database_posix.h"
#endif

namespace remoting {
namespace {

constexpr char kHelpSwitch[] = "help";
constexpr char kQuestionSwitch[] = "?";
constexpr char kStatusSwitch[] = "status";
constexpr char kDbPathSwitch[] = "db-path";
constexpr char kCrashPidSwitch[] = "crash-pid";
constexpr char kSetStagingSwitch[] = "set-staging";
constexpr char kSetUploadUrlSwitch[] = "set-upload-url";
constexpr char kDisableRateLimitSwitch[] = "disable-rate-limit";
constexpr char kEnableRateLimitSwitch[] = "enable-rate-limit";
constexpr char kClearOverridesSwitch[] = "clear-overrides";
constexpr char kRestartServiceSwitch[] = "restart-service";

// Switches consumed by base logging (see logging::InitLogging()).
constexpr char kVerboseLoggingSwitch[] = "v";
constexpr char kVmoduleSwitch[] = "vmodule";

constexpr std::string_view kKnownSwitches[] = {
    kHelpSwitch,           kQuestionSwitch,         kStatusSwitch,
    kDbPathSwitch,         kCrashPidSwitch,         kSetStagingSwitch,
    kSetUploadUrlSwitch,   kDisableRateLimitSwitch, kEnableRateLimitSwitch,
    kClearOverridesSwitch, kRestartServiceSwitch,   kVerboseLoggingSwitch,
    kVmoduleSwitch,
};

constexpr char kStagingCrashpadUploadUrl[] =
    "https://clients2.google.com/cr/staging_report";

class ConsoleCrashpadLogger final : public CrashpadDatabaseManager::Logger {
 public:
  void Log(std::string_view message) const override {
    std::cout << "  " << message << '\n';
  }
  void LogError(std::string_view message) const override {
    std::cerr << "  ERROR: " << message << '\n';
  }
};

void PrintUsage(std::ostream& out, const base::FilePath& program) {
  out << "\nUsage: " << program.BaseName().AsUTF8Unsafe() << " [options]\n\n"
      << "Inspection & crash injection:\n"
      << "  --status                Print active Crashpad overrides and\n"
      << "                          recent completed/pending crash reports.\n"
      << "  --db-path=<path>        Inspect a specific Crashpad database path\n"
      << "                          (requires --status).\n"
      << "  --crash-pid=<pid>       Trigger an unhandled crash in target\n"
      << "                          process <pid> and wait for it to exit.\n"
      << "                          The exit status does not show whether\n"
      << "                          Crashpad captured the crash; use --status\n"
      << "                          to look for a new report.\n\n"
      << "Override & service helpers (require "
      << GetCrashpadTesterElevationHint() << "):\n"
      << "  --set-staging           Set upload URL override to Google's\n"
      << "                          staging endpoint:\n"
      << "                          " << kStagingCrashpadUploadUrl << "\n"
      << "  --set-upload-url=<url>  Validate and set upload URL override\n"
      << "                          (https:// for remote hosts; http://\n"
      << "                          allowed only for 127.0.0.1 or localhost).\n"
      << "  --disable-rate-limit    Disable Crashpad's 1-report/hour upload\n"
      << "                          rate limit (--no-rate-limit).\n"
      << "  --enable-rate-limit     Re-enable default upload rate limiting.\n"
      << "  --clear-overrides       Remove all Crashpad overrides.\n"
      << "  --restart-service       Restart " << GetCrashpadTesterServiceName()
      << "\n"
      << "                          if running (no-op if already stopped) so\n"
      << "                          Crashpad reloads updated overrides.\n"
      << "  --help, --?             Show this usage message.\n\n"
      << "Flags may be combined and run in a fixed order: override changes,\n"
      << "--restart-service, --crash-pid, then --status. Execution stops on\n"
      << "the first failure (any earlier override writes remain applied).\n"
      << "Mutually exclusive flags: --set-staging with --set-upload-url;\n"
      << "--disable-rate-limit with --enable-rate-limit; --clear-overrides\n"
      << "with any --set-* or --*-rate-limit flag; and --restart-service\n"
      << "with --crash-pid.\n"
      << GetCrashpadTesterUsageNotes();
}

// Returns false and reports each unrecognized switch or positional argument.
bool ValidateCommandLine(const base::CommandLine& cmd) {
  bool ok = true;
  for (const auto& [name, value] : cmd.GetSwitches()) {
    if (!std::ranges::contains(kKnownSwitches, std::string_view(name))) {
      std::cerr << "ERROR: Unknown switch --" << name << ".\n";
      ok = false;
    }
  }
  if (!cmd.GetArgs().empty()) {
    std::cerr << "ERROR: Unexpected positional arguments.\n";
    ok = false;
  }
  return ok;
}

bool ValidateUploadUrlForCli(std::string_view url) {
  if (url.size() > kMaxCrashpadUploadUrlChars) {
    std::cerr << "Invalid upload URL: exceeds maximum length of "
              << kMaxCrashpadUploadUrlChars << " characters.\n";
    return false;
  }
  if (!IsValidCrashpadUploadUrlOverride(url)) {
    std::cerr << "Invalid upload URL: " << url << '\n'
              << "Expected lowercase https://<host>[:port]/<path> (or "
                 "http://127.0.0.1[:port]/<path> / "
                 "http://localhost[:port]/<path>) without userinfo or '#' "
                 "fragments.\n";
    return false;
  }
  return true;
}

std::optional<unsigned int> ParseTargetPid(std::string_view pid_str) {
  unsigned int pid = 0;
  if (!base::StringToUint(pid_str, &pid) || pid == 0) {
    LOG(ERROR) << "Invalid process PID: " << pid_str;
    return std::nullopt;
  }
  if (pid == static_cast<unsigned int>(base::GetCurrentProcId())) {
    LOG(ERROR) << "Refusing to crash current tester process (PID " << pid
               << ").";
    return std::nullopt;
  }
#if !BUILDFLAG(IS_WIN)
  if (pid == 1 || !base::IsValueInRangeForNumericType<pid_t>(pid)) {
    LOG(ERROR) << "Refusing invalid or init process PID: " << pid;
    return std::nullopt;
  }
#endif
  return pid;
}

int RunStatus(const base::CommandLine& cmd) {
  const bool overrides_ok = PrintCrashpadOverrideStatus();
  const bool databases_ok =
      cmd.HasSwitch(kDbPathSwitch)
          ? PrintCrashpadDatabaseStatus("Crashpad database",
                                        cmd.GetSwitchValuePath(kDbPathSwitch),
                                        /*is_explicit_path=*/true)
          : PrintDefaultCrashpadDatabasesStatus();
  return overrides_ok && databases_ok ? kCrashpadTesterSuccessExitCode
                                      : kCrashpadTesterErrorExitCode;
}

int CrashpadTesterMain(int argc, char** argv) {
  base::CommandLine::Init(argc, argv);
  base::AtExitManager exit_manager;
  InitHostLogging();

  const base::CommandLine* cmd = base::CommandLine::ForCurrentProcess();
  if (cmd->HasSwitch(kHelpSwitch) || cmd->HasSwitch(kQuestionSwitch)) {
    PrintUsage(std::cout, cmd->GetProgram());
    return kCrashpadTesterSuccessExitCode;
  }

  if (!ValidateCommandLine(*cmd)) {
    PrintUsage(std::cerr, cmd->GetProgram());
    return kCrashpadTesterUsageExitCode;
  }

  const bool has_set_staging = cmd->HasSwitch(kSetStagingSwitch);
  const bool has_set_upload_url = cmd->HasSwitch(kSetUploadUrlSwitch);
  const bool has_disable_rate_limit = cmd->HasSwitch(kDisableRateLimitSwitch);
  const bool has_enable_rate_limit = cmd->HasSwitch(kEnableRateLimitSwitch);
  const bool has_clear_overrides = cmd->HasSwitch(kClearOverridesSwitch);
  const bool has_restart_service = cmd->HasSwitch(kRestartServiceSwitch);
  const bool has_status = cmd->HasSwitch(kStatusSwitch);
  const bool has_crash_pid = cmd->HasSwitch(kCrashPidSwitch);

  if (cmd->HasSwitch(kDbPathSwitch)) {
    if (!has_status) {
      std::cerr << "ERROR: --db-path can only be used with --status.\n";
      PrintUsage(std::cerr, cmd->GetProgram());
      return kCrashpadTesterUsageExitCode;
    }
    if (cmd->GetSwitchValuePath(kDbPathSwitch).empty()) {
      std::cerr << "ERROR: --db-path requires a non-empty path.\n";
      PrintUsage(std::cerr, cmd->GetProgram());
      return kCrashpadTesterUsageExitCode;
    }
  }

  const bool has_override_mutation =
      has_set_staging || has_set_upload_url || has_disable_rate_limit ||
      has_enable_rate_limit || has_clear_overrides;

  if (!has_override_mutation && !has_restart_service && !has_status &&
      !has_crash_pid) {
    PrintUsage(std::cerr, cmd->GetProgram());
    return kCrashpadTesterUsageExitCode;
  }

  if (has_set_staging && has_set_upload_url) {
    std::cerr << "ERROR: --set-staging cannot be combined with "
                 "--set-upload-url.\n";
    PrintUsage(std::cerr, cmd->GetProgram());
    return kCrashpadTesterUsageExitCode;
  }
  if (has_disable_rate_limit && has_enable_rate_limit) {
    std::cerr << "ERROR: --disable-rate-limit cannot be combined with "
                 "--enable-rate-limit.\n";
    PrintUsage(std::cerr, cmd->GetProgram());
    return kCrashpadTesterUsageExitCode;
  }
  if (has_clear_overrides) {
    for (const auto& [flag_present, flag_name] :
         std::initializer_list<std::pair<bool, std::string_view>>{
             {has_set_staging, kSetStagingSwitch},
             {has_set_upload_url, kSetUploadUrlSwitch},
             {has_disable_rate_limit, kDisableRateLimitSwitch},
             {has_enable_rate_limit, kEnableRateLimitSwitch},
         }) {
      if (flag_present) {
        std::cerr << "ERROR: --clear-overrides cannot be combined with --"
                  << flag_name << ".\n";
        PrintUsage(std::cerr, cmd->GetProgram());
        return kCrashpadTesterUsageExitCode;
      }
    }
  }

  if (has_restart_service && has_crash_pid) {
    std::cerr << "ERROR: --restart-service cannot be combined with "
                 "--crash-pid (restarting the service invalidates existing "
                 "host PIDs).\n";
    PrintUsage(std::cerr, cmd->GetProgram());
    return kCrashpadTesterUsageExitCode;
  }

  // Validate all user-supplied values before performing any config, registry,
  // or service side effects.
  std::string custom_upload_url;
  if (has_set_upload_url) {
    // GetSwitchValueASCII() returns an empty string for non-ASCII input, which
    // would drop the rejected value from the error message.
    custom_upload_url = cmd->GetSwitchValueUTF8(kSetUploadUrlSwitch);
    if (!ValidateUploadUrlForCli(custom_upload_url)) {
      return kCrashpadTesterUsageExitCode;
    }
  }

  std::optional<unsigned int> crash_pid;
  if (has_crash_pid) {
    crash_pid = ParseTargetPid(cmd->GetSwitchValueASCII(kCrashPidSwitch));
    if (!crash_pid.has_value()) {
      return kCrashpadTesterUsageExitCode;
    }
  }

  if (has_clear_overrides && !ClearCrashpadOverrides()) {
    return kCrashpadTesterErrorExitCode;
  }
  if (has_set_staging &&
      !SetCrashpadUploadUrlOverride(kStagingCrashpadUploadUrl)) {
    return kCrashpadTesterErrorExitCode;
  }
  if (has_set_upload_url && !SetCrashpadUploadUrlOverride(custom_upload_url)) {
    return kCrashpadTesterErrorExitCode;
  }
  if (has_disable_rate_limit && !SetCrashpadDisableRateLimitOverride(true)) {
    return kCrashpadTesterErrorExitCode;
  }
  if (has_enable_rate_limit && !SetCrashpadDisableRateLimitOverride(false)) {
    return kCrashpadTesterErrorExitCode;
  }

  if (has_restart_service) {
    if (!RestartChromotingHostService()) {
      return kCrashpadTesterErrorExitCode;
    }
  } else if (has_override_mutation) {
    std::cout << "Note: Pass --restart-service (or restart "
              << GetCrashpadTesterServiceName()
              << ") so the Crashpad handler reloads updated overrides.\n";
  }

  if (crash_pid.has_value()) {
    const int rc = TriggerCrashInProcess(*crash_pid);
    if (rc != kCrashpadTesterSuccessExitCode) {
      return rc;
    }
  }

  if (has_status) {
    return RunStatus(*cmd);
  }

  return kCrashpadTesterSuccessExitCode;
}

}  // namespace

bool PrintCrashpadDatabaseStatus(std::string_view label,
                                 const base::FilePath& db_path,
                                 bool is_explicit_path) {
  std::cout << '\n' << label << " (" << db_path.AsUTF8Unsafe() << "):\n";
  if (db_path.empty()) {
    std::cerr << "  ERROR: Database path is empty.\n";
    return false;
  }

#if BUILDFLAG(IS_WIN)
  base::win::ScopedHandle dir_handle(
      ::CreateFileW(db_path.value().c_str(), FILE_LIST_DIRECTORY,
                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                    /*lpSecurityAttributes=*/nullptr, OPEN_EXISTING,
                    FILE_FLAG_BACKUP_SEMANTICS, /*hTemplateFile=*/nullptr));
  if (!dir_handle.is_valid()) {
    const DWORD error = ::GetLastError();
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
      if (is_explicit_path) {
        std::cerr << "  ERROR: Database directory does not exist.\n";
        return false;
      }
      std::cout << "  <directory does not exist>\n";
      return true;
    }
    if (error == ERROR_ACCESS_DENIED && !is_explicit_path) {
      std::cout << "  <access denied; re-run as Administrator to inspect>\n";
      return true;
    }
    std::cerr << "  ERROR: Unable to open directory (Win32 error " << error
              << ").\n";
    if (error == ERROR_ACCESS_DENIED) {
      std::cerr << "  Hint: Run from an elevated Administrator prompt to "
                   "inspect protected Crashpad databases.\n";
    }
    return false;
  }

  BY_HANDLE_FILE_INFORMATION file_info = {};
  if (!::GetFileInformationByHandle(dir_handle.get(), &file_info) ||
      !(file_info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
    std::cerr << "  ERROR: Path is not a directory.\n";
    return false;
  }
  dir_handle.Close();
#else
  const base::FilePath normalized_db_path =
      NormalizeCrashpadDatabasePath(db_path);
  struct stat st = {};
  if (lstat(normalized_db_path.value().c_str(), &st) != 0) {
    const int err = errno;
    if (err == ENOENT || err == ENOTDIR) {
      if (is_explicit_path) {
        std::cerr << "  ERROR: Database directory does not exist.\n";
        return false;
      }
      std::cout << "  <directory does not exist>\n";
      return true;
    }
    if (err == EACCES && !is_explicit_path) {
      std::cout << "  <permission denied; re-run with sudo to inspect>\n";
      return true;
    }
    std::cerr << "  ERROR: Unable to stat directory (errno=" << err << ").\n";
    if (err == EACCES) {
      std::cerr << "  Hint: Re-run with sudo to inspect protected Crashpad "
                   "databases.\n";
    }
    return false;
  }
  if (!S_ISDIR(st.st_mode)) {
    std::cerr << "  ERROR: Path is not a directory.\n";
    return false;
  }
#if BUILDFLAG(IS_LINUX)
  if (geteuid() == 0 &&
      (!HasTrustedCrashpadDatabaseAncestors(normalized_db_path, st.st_uid) ||
       !IsTrustedCrashpadDatabaseOwnerAndMode(st.st_uid, st.st_gid,
                                              st.st_mode))) {
    std::cerr << "  ERROR: Refusing to inspect crash database with untrusted "
                 "path or permissions as root.\n";
    return false;
  }
  std::optional<ScopedEffectiveCredentials> creds =
      ScopedEffectiveCredentials::SwitchTo(st.st_uid, st.st_gid);
  if (!creds.has_value()) {
    std::cerr << "  ERROR: Unable to adopt database owner credentials for "
                 "inspection.\n";
    return false;
  }
#endif
  if (faccessat(AT_FDCWD, normalized_db_path.value().c_str(), R_OK | X_OK,
                AT_EACCESS) != 0) {
    const int err = errno;
    if (err == EACCES && !is_explicit_path) {
      std::cout << "  <permission denied; re-run with sudo to inspect>\n";
      return true;
    }
    std::cerr << "  ERROR: Unable to access directory (errno=" << err << ").\n";
    if (err == EACCES) {
      std::cerr << "  Hint: Re-run with sudo to inspect protected Crashpad "
                   "databases.\n";
    }
    return false;
  }
#endif

  if (!IsInitializedCrashpadDatabase(db_path)) {
    if (is_explicit_path) {
      std::cerr << "  ERROR: Directory is not an initialized Crashpad "
                   "database.\n";
      return false;
    }
    std::cout << "  <not initialized>\n";
    return true;
  }

  ConsoleCrashpadLogger logger;
  CrashpadDatabaseManager db_manager(logger);
  if (!db_manager.InitializeCrashpadDatabaseWithoutCreating(db_path)) {
    return false;
  }
  db_manager.LogCompletedCrashpadReports();
  db_manager.LogPendingCrashpadReports();
  return true;
}

}  // namespace remoting

int main(int argc, char** argv) {
  return remoting::CrashpadTesterMain(argc, argv);
}
