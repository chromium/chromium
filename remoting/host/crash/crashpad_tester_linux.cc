// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/crash/crashpad_tester.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stddef.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/environment.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/important_file_writer.h"
#include "base/files/scoped_file.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/numerics/safe_conversions.h"
#include "base/posix/eintr_wrapper.h"
#include "base/process/launch.h"
#include "base/process/process.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/threading/platform_thread.h"
#include "base/time/time.h"
#include "base/values.h"
#include "remoting/base/crash/crashpad_database_manager.h"
#include "remoting/base/crash/crashpad_database_posix.h"
#include "remoting/base/crash/crashpad_linux.h"
#include "remoting/base/file_path_util_linux.h"
#include "remoting/base/loggable.h"
#include "remoting/base/secure_file_reader.h"

namespace remoting {
namespace {

constexpr base::TimeDelta kServiceRestartTimeout = base::Seconds(30);
constexpr base::TimeDelta kCrashProcessWaitTimeout = base::Seconds(30);
constexpr base::TimeDelta kCrashPollInterval = base::Milliseconds(25);

bool EnsureRunningAsRoot(std::string_view action) {
  if (geteuid() == 0) {
    return true;
  }
  std::cerr << "ERROR: " << action << " requires root privileges (run with "
            << "sudo).\n";
  return false;
}

std::optional<base::DictValue> LoadExistingConfigDict(
    const base::FilePath& config_path) {
  auto contents = ReadSecureFile(config_path, /*expected_owner_uid=*/0,
                                 kMaxCrashpadConfigBytes);
  if (!contents.has_value()) {
    LOG(ERROR) << "Refusing to read existing config at " << config_path << ": "
               << contents.error();
    return std::nullopt;
  }
  if (!contents->has_value() || (*contents)->empty()) {
    return base::DictValue();
  }

  std::optional<base::DictValue> parsed =
      base::JSONReader::ReadDict(**contents, base::JSON_PARSE_RFC);
  if (!parsed.has_value()) {
    LOG(WARNING) << "Existing " << config_path
                 << " contains invalid JSON; replacing with clean config.";
    return base::DictValue();
  }
  return std::move(*parsed);
}

// Removes `config_path` after verifying its parent directory is root-owned and
// not a symlink or group/world-writable. Returns true if the file was removed,
// false if it (or its parent directory) did not exist, or std::nullopt on
// validation or unlink failure.
std::optional<bool> RemoveConfigFile(const base::FilePath& config_path) {
  const base::FilePath parent_dir = config_path.DirName();
  struct stat parent_st = {};
  if (lstat(parent_dir.value().c_str(), &parent_st) != 0) {
    if (errno == ENOENT) {
      return false;
    }
    PLOG(ERROR) << "Failed to stat config directory " << parent_dir;
    return std::nullopt;
  }
  if (auto check = CheckSecureDirectory(parent_dir, /*expected_owner_uid=*/0);
      !check.has_value()) {
    LOG(ERROR) << "Refusing to remove " << config_path << ": " << check.error();
    return std::nullopt;
  }
  if (unlink(config_path.value().c_str()) != 0) {
    if (errno == ENOENT) {
      return false;
    }
    PLOG(ERROR) << "Failed to remove " << config_path;
    return std::nullopt;
  }
  return true;
}

bool WriteOrRemoveConfigDict(const base::FilePath& config_path,
                             const base::DictValue& dict) {
  const base::FilePath parent_dir = config_path.DirName();
  if (dict.empty()) {
    return RemoveConfigFile(config_path).has_value();
  }

  if (!base::PathExists(parent_dir)) {
    if (!base::CreateDirectory(parent_dir)) {
      PLOG(ERROR) << "Failed to create config directory " << parent_dir;
      return false;
    }
    if (HANDLE_EINTR(chmod(parent_dir.value().c_str(), 0755)) != 0) {
      PLOG(ERROR) << "Failed to set mode 0755 on " << parent_dir;
      return false;
    }
  }
  if (auto check = CheckSecureDirectory(parent_dir, /*expected_owner_uid=*/0);
      !check.has_value()) {
    LOG(ERROR) << "Refusing to write " << config_path << ": " << check.error();
    return false;
  }

  std::string json;
  if (!base::JSONWriter::WriteWithOptions(
          dict, base::JSONWriter::OPTIONS_PRETTY_PRINT, &json)) {
    LOG(ERROR) << "Failed to serialize Crashpad config JSON";
    return false;
  }

  if (!base::ImportantFileWriter::WriteFileAtomically(config_path, json)) {
    LOG(ERROR) << "Failed to write " << config_path;
    return false;
  }

  base::ScopedFD fd(
      HANDLE_EINTR(open(config_path.value().c_str(),
                        O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)));
  if (!fd.is_valid() || HANDLE_EINTR(fchmod(fd.get(), 0644)) != 0) {
    PLOG(ERROR) << "Failed to set mode 0644 on " << config_path;
    return false;
  }
  return true;
}

struct SudoCallerCrashpadDb {
  base::FilePath db_path;
  uid_t uid = 0;
  gid_t gid = 0;
};

std::optional<SudoCallerCrashpadDb> ResolveSudoCallerCrashpadDb() {
  std::optional<std::string> sudo_uid_str =
      base::Environment::Create()->GetVar("SUDO_UID");
  if (!sudo_uid_str.has_value() || sudo_uid_str->empty()) {
    return std::nullopt;
  }
  unsigned int sudo_uid = 0;
  if (!base::StringToUint(*sudo_uid_str, &sudo_uid) || sudo_uid == 0 ||
      !base::IsValueInRangeForNumericType<uid_t>(sudo_uid)) {
    return std::nullopt;
  }
  base::FilePath runtime_dir(base::StringPrintf("/run/user/%u", sudo_uid));
  struct stat st = {};
  if (lstat(runtime_dir.value().c_str(), &st) != 0 || !S_ISDIR(st.st_mode) ||
      st.st_uid != static_cast<uid_t>(sudo_uid)) {
    return std::nullopt;
  }
  return SudoCallerCrashpadDb{
      .db_path = runtime_dir.Append("crd_crashpad"),
      .uid = static_cast<uid_t>(sudo_uid),
      .gid = st.st_gid,
  };
}

bool IsProcessGoneOrZombie(pid_t pid) {
  if (kill(pid, 0) != 0 && errno == ESRCH) {
    return true;
  }
  std::string stat_contents;
  if (!base::ReadFileToString(
          base::FilePath(base::StringPrintf("/proc/%d/stat", pid)),
          &stat_contents)) {
    return kill(pid, 0) != 0 && errno == ESRCH;
  }
  const size_t rparen = stat_contents.rfind(')');
  if (rparen == std::string::npos || rparen + 2 >= stat_contents.size()) {
    return false;
  }
  const char state = stat_contents[rparen + 2];
  return state == 'Z' || state == 'X';
}

}  // namespace

std::string_view GetCrashpadTesterElevationHint() {
  return "root (sudo)";
}

std::string_view GetCrashpadTesterServiceName() {
  return "the Chrome Remote Desktop systemd service";
}

std::string_view GetCrashpadTesterUsageNotes() {
  return std::string_view();
}

bool PrintCrashpadOverrideStatus() {
  const base::FilePath config_path = CrashpadLinux::GetConfigFilePath();
  std::cout << "Config overrides (" << config_path.value() << "):\n";
  auto contents = ReadSecureFile(config_path, /*expected_owner_uid=*/0,
                                 kMaxCrashpadConfigBytes);
  if (!contents.has_value()) {
    std::cerr << "  ERROR: Unable to read config file: " << contents.error()
              << '\n';
    return false;
  }
  if (!contents->has_value()) {
    std::cout << "  <not configured> (using production upload URL and default "
                 "rate limit)\n";
    return true;
  }

  // The host reads this file once, in CrashpadLinux::Initialize(), so the
  // values shown here can differ from what a running host was started with.
  std::cout << "  (Read by the host at startup; restart the host to apply "
               "changes.)\n";

  const CrashpadLinux::Config config = CrashpadLinux::ReadConfig();
  if (config.upload_url.has_value()) {
    std::cout << "  upload_url: " << *config.upload_url << '\n';
  } else {
    std::cout << "  upload_url: <default production URL (or invalid/untrusted "
                 "override)>\n";
  }
  std::cout << "  disable_rate_limit: "
            << (config.disable_rate_limit ? "true (--no-rate-limit)" : "false")
            << '\n';
  return true;
}

bool PrintDefaultCrashpadDatabasesStatus() {
  const base::FilePath system_db_path = GetVarLibDir().Append("crashpad");
  bool ok =
      PrintCrashpadDatabaseStatus("System Crashpad database", system_db_path,
                                  /*is_explicit_path=*/false);

  if (geteuid() == 0) {
    if (std::optional<SudoCallerCrashpadDb> sudo_db =
            ResolveSudoCallerCrashpadDb();
        sudo_db.has_value() && sudo_db->db_path != system_db_path) {
      // Switch to the sudo caller's UID/GID before traversing user-controlled
      // `/run/user/<uid>/...` so root never follows symlinks inside it.
      std::optional<ScopedEffectiveCredentials> creds =
          ScopedEffectiveCredentials::SwitchTo(sudo_db->uid, sudo_db->gid);
      if (!creds.has_value()) {
        std::cerr << "\nPer-user Crashpad database ("
                  << sudo_db->db_path.value()
                  << "):\n  ERROR: Unable to adopt user credentials for "
                     "inspection.\n";
        return false;
      }
      ok = PrintCrashpadDatabaseStatus("Per-user Crashpad database",
                                       sudo_db->db_path,
                                       /*is_explicit_path=*/false) &&
           ok;
    }
    return ok;
  }

  const base::FilePath user_db_path = GetCrashpadDatabasePathWithoutCreating();
  if (!user_db_path.empty() && user_db_path != system_db_path) {
    ok = PrintCrashpadDatabaseStatus("Per-user Crashpad database", user_db_path,
                                     /*is_explicit_path=*/false) &&
         ok;
  }

  return ok;
}

int TriggerCrashInProcess(unsigned int pid) {
  if (pid <= 1 || !base::IsValueInRangeForNumericType<pid_t>(pid)) {
    LOG(ERROR) << "Refusing invalid or init PID: " << pid;
    return kCrashpadTesterUsageExitCode;
  }

  const pid_t target_pid = static_cast<pid_t>(pid);
  if (kill(target_pid, SIGSEGV) != 0) {
    const int err = errno;
    PLOG(ERROR) << "Failed to send SIGSEGV to PID " << pid;
    if (err == EPERM) {
      std::cerr << "Hint: Re-run with sudo when targeting root or "
                   "multi-process host workers.\n";
    }
    return kCrashpadTesterErrorExitCode;
  }

  const base::TimeTicks deadline =
      base::TimeTicks::Now() + kCrashProcessWaitTimeout;
  while (base::TimeTicks::Now() < deadline) {
    if (IsProcessGoneOrZombie(target_pid)) {
      std::cout << "Triggered SIGSEGV crash in PID " << pid << ".\n";
      return kCrashpadTesterSuccessExitCode;
    }
    base::PlatformThread::Sleep(kCrashPollInterval);
  }

  LOG(ERROR) << "Sent SIGSEGV to PID " << pid
             << ", but process did not terminate within "
             << kCrashProcessWaitTimeout.InSeconds() << "s.";
  return kCrashpadTesterErrorExitCode;
}

bool SetCrashpadUploadUrlOverride(std::string_view url) {
  if (!IsValidCrashpadUploadUrlOverride(url)) {
    return false;
  }
  if (!EnsureRunningAsRoot("--set-upload-url / --set-staging")) {
    return false;
  }

  const base::FilePath config_path = CrashpadLinux::GetConfigFilePath();
  std::optional<base::DictValue> dict = LoadExistingConfigDict(config_path);
  if (!dict.has_value()) {
    return false;
  }
  dict->Set(kCrashpadUploadUrlKey, url);
  if (!WriteOrRemoveConfigDict(config_path, *dict)) {
    return false;
  }

  std::cout << "Set " << kCrashpadUploadUrlKey << " = " << url << " in "
            << config_path.value() << '\n';
  return true;
}

bool SetCrashpadDisableRateLimitOverride(bool disable) {
  if (!EnsureRunningAsRoot(disable ? "--disable-rate-limit"
                                   : "--enable-rate-limit")) {
    return false;
  }

  const base::FilePath config_path = CrashpadLinux::GetConfigFilePath();
  std::optional<base::DictValue> dict = LoadExistingConfigDict(config_path);
  if (!dict.has_value()) {
    return false;
  }
  bool removed = false;
  if (disable) {
    dict->Set(kCrashpadDisableRateLimitKey, true);
  } else {
    removed = dict->Remove(kCrashpadDisableRateLimitKey);
  }
  if (!WriteOrRemoveConfigDict(config_path, *dict)) {
    return false;
  }

  if (disable) {
    std::cout << "Set " << kCrashpadDisableRateLimitKey << " = true in "
              << config_path.value() << '\n';
    const std::string* url = dict->FindString(kCrashpadUploadUrlKey);
    if (!url || !IsValidCrashpadUploadUrlOverride(*url)) {
      std::cout << "Warning: No valid upload_url override is set; crashes will "
                   "upload unthrottled to the production endpoint. Run "
                   "--clear-overrides after testing.\n";
    } else {
      std::cout << "Note: Override persists across host restarts; run "
                   "--clear-overrides after testing.\n";
    }
  } else if (removed) {
    std::cout << "Removed " << kCrashpadDisableRateLimitKey << " override from "
              << config_path.value() << '\n';
  } else {
    std::cout << kCrashpadDisableRateLimitKey << " was not set in "
              << config_path.value() << ".\n";
  }
  return true;
}

bool ClearCrashpadOverrides() {
  if (!EnsureRunningAsRoot("--clear-overrides")) {
    return false;
  }

  const base::FilePath config_path = CrashpadLinux::GetConfigFilePath();
  const std::optional<bool> removed = RemoveConfigFile(config_path);
  if (!removed.has_value()) {
    return false;
  }
  if (!*removed) {
    std::cout << "No Crashpad config file present at " << config_path.value()
              << ".\n";
    return true;
  }
  std::cout << "Removed Crashpad config overrides at " << config_path.value()
            << ".\n";
  return true;
}

bool RestartChromotingHostService() {
  if (!EnsureRunningAsRoot("--restart-service")) {
    return false;
  }

  const std::vector<std::string> argv = {"/usr/bin/systemctl", "try-restart",
                                         "chrome-remote-desktop.service",
                                         "chrome-remote-desktop@*.service"};
  base::Process proc = base::LaunchProcess(argv, base::LaunchOptions());
  if (!proc.IsValid()) {
    PLOG(ERROR) << "Failed to launch /usr/bin/systemctl";
    return false;
  }

  int exit_code = -1;
  if (!proc.WaitForExitWithTimeout(kServiceRestartTimeout, &exit_code)) {
    proc.Terminate(0, /*wait=*/true);
    LOG(ERROR) << "Timed out waiting for systemctl try-restart";
    return false;
  }
  if (exit_code != 0) {
    LOG(ERROR) << "systemctl try-restart exited with code " << exit_code;
    return false;
  }

  std::cout << "Restarted active Chrome Remote Desktop systemd service(s).\n";
  return true;
}

}  // namespace remoting
