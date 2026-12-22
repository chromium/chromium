// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/setup/daemon_controller_delegate_win.h"

#include <windows.h>

#include <stddef.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base_paths_win.h"
#include "base/files/file_path.h"
#include "base/functional/function_ref.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/path_service.h"
#include "base/process/process_info.h"
#include "base/strings/cstring_view.h"
#include "base/threading/platform_thread.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/types/expected_macros.h"
#include "base/unguessable_token.h"
#include "base/values.h"
#include "base/win/scoped_handle.h"
#include "base/win/security_descriptor.h"
#include "remoting/base/branding.h"
#include "remoting/base/is_google_email.h"
#include "remoting/base/scoped_sc_handle_win.h"
#include "remoting/host/config_file_watcher.h"
#include "remoting/host/host_config.h"
#include "remoting/host/usage_stats_consent.h"
#include "remoting/host/win/config_dir_security.h"
#include "remoting/host/win/file_security_util.h"
#include "remoting/host/win/security_descriptor.h"

namespace remoting {

namespace {

// The maximum size of the configuration file. "1MB ought to be enough" for any
// reasonable configuration we will ever need. 1MB is low enough to make the
// probability of out of memory situation fairly low. OOM is still possible and
// we will crash if it occurs.
constexpr size_t kMaxConfigFileSize = 1024 * 1024;

// Brief bounded retry for transient sharing or lock violations (e.g. AV
// scanners, concurrent host config reloads, or installers touching
// `%ProgramData%\Google`). `DaemonControllerDelegateWin` runs on a dedicated
// blocking `AutoThread`, so brief synchronous sleeps are safe.
constexpr int kTransientErrorMaxAttempts = 5;
constexpr base::TimeDelta kTransientErrorRetryDelay = base::Milliseconds(50);

using SleepForRetryFn = base::FunctionRef<void(base::TimeDelta)>;

template <typename Fn>
auto RetryOnTransientError(Fn&& op, SleepForRetryFn sleep_for_retry) {
  auto result = op();
  for (int attempt = 1;
       attempt < kTransientErrorMaxAttempts && !result.has_value() &&
       result.error() == ReadConfigFileError::kTransientError;
       ++attempt) {
    sleep_for_retry(kTransientErrorRetryDelay);
    result = op();
  }
  return result;
}

bool MoveFileReplaceWithSharingRetry(const base::FilePath& from,
                                     const base::FilePath& to,
                                     SleepForRetryFn sleep_for_retry) {
  for (int attempt = 0; attempt < kTransientErrorMaxAttempts; ++attempt) {
    if (::MoveFileExW(from.value().c_str(), to.value().c_str(),
                      MOVEFILE_REPLACE_EXISTING)) {
      return true;
    }
    const DWORD err = ::GetLastError();
    if ((err != ERROR_SHARING_VIOLATION && err != ERROR_LOCK_VIOLATION) ||
        attempt + 1 == kTransientErrorMaxAttempts) {
      ::SetLastError(err);
      return false;
    }
    sleep_for_retry(kTransientErrorRetryDelay);
  }
  return false;
}

std::optional<base::FilePath> GetCommonAppDataRoot() {
  base::FilePath common_app_data;
  if (!base::PathService::Get(base::DIR_COMMON_APP_DATA, &common_app_data) ||
      common_app_data.empty()) {
    return std::nullopt;
  }
  return common_app_data;
}

const char* ReadConfigFileErrorToString(ReadConfigFileError error) {
  switch (error) {
    case ReadConfigFileError::kNotFound:
      return "not_found";
    case ReadConfigFileError::kTransientError:
      return "transient_error";
    case ReadConfigFileError::kSecurityViolation:
      return "security_violation";
    case ReadConfigFileError::kIoError:
      return "io_error";
  }
}

// Reads and parses the configuration file securely without following reparse
// points. Resolves `%ProgramData%` as `trusted_root` for elevated reads and
// for unelevated reads when `filename` is below `%ProgramData%`, so junctioned
// or volume-mounted `%ProgramData%` paths are accepted. When
// `require_trusted_security` is true (elevated reads of `host.json` or
// elevated `GetConfig()` reads of `host_unprivileged.json`), pins and
// validates the parent directory chain below `%ProgramData%` as well as the
// file's owner and DACL. Unelevated reads of `host_unprivileged.json` pass
// `require_trusted_security = false` because standard users only have
// `FILE_TRAVERSE` on the config directory.
bool ReadConfig(const base::FilePath& filename,
                bool require_trusted_security,
                SleepForRetryFn sleep_for_retry,
                base::DictValue& config_out) {
  std::optional<base::FilePath> common_app_data = GetCommonAppDataRoot();
  if (require_trusted_security && !common_app_data.has_value()) {
    LOG(ERROR) << "Failed to resolve DIR_COMMON_APP_DATA.";
    return false;
  }
  const base::FilePath trusted_root =
      (common_app_data.has_value() &&
       (require_trusted_security ||
        IsDescendantPath(*common_app_data, filename)))
          ? *common_app_data
          : base::FilePath();

  base::expected<std::string, ReadConfigFileError> file_content =
      RetryOnTransientError(
          [&]() {
            return ReadVerifiedConfigFile(filename, kMaxConfigFileSize,
                                          require_trusted_security,
                                          trusted_root);
          },
          sleep_for_retry);
  if (!file_content.has_value()) {
    if (file_content.error() == ReadConfigFileError::kNotFound) {
      LOG(INFO) << "'" << filename.value()
                << "' does not exist, skipping read.";
    } else {
      LOG(ERROR) << "Failed to read verified config '" << filename.value()
                 << "' (" << ReadConfigFileErrorToString(file_content.error())
                 << ").";
    }
    return false;
  }

  if (file_content->empty()) {
    LOG(ERROR) << "Config file '" << filename.value() << "' is empty.";
    return false;
  }

  std::optional<base::DictValue> config = HostConfigFromJson(*file_content);
  if (!config.has_value()) {
    LOG(ERROR) << "Config file: '" << filename.value()
               << "' is empty or corrupt.";
    return false;
  }

  config_out = std::move(*config);
  return true;
}

// Writes a config file atomically and safely while pinning the verified parent
// directory chain below `%ProgramData%`.
bool WriteConfigSafe(const base::FilePath& target_path,
                     const std::string& content,
                     base::wcstring_view sddl,
                     SleepForRetryFn sleep_for_retry) {
  std::optional<base::FilePath> trusted_root = GetCommonAppDataRoot();
  if (!trusted_root.has_value()) {
    LOG(ERROR) << "Failed to resolve DIR_COMMON_APP_DATA.";
    return false;
  }

  // 1. Verify and pin the entire directory chain below `%ProgramData%` (with
  // `FILE_LIST_DIRECTORY` and without `FILE_SHARE_DELETE`) so neither the
  // config directory nor any intermediate ancestor can be renamed or replaced
  // while creating the temporary file and moving it into place. This acts as
  // defense-in-depth behind `SecureConfigDirectory()` and is covered directly
  // at the helper layer in `file_security_util_unittest.cc`.
  base::expected<PinnedDirectoryChain, ReadConfigFileError> pinned_chain =
      RetryOnTransientError(
          [&]() {
            return VerifyAndPinConfigDir(target_path.DirName(), *trusted_root);
          },
          sleep_for_retry);
  if (!pinned_chain.has_value()) {
    LOG(ERROR) << "Config directory failed verification: "
               << target_path.DirName().value() << " ("
               << ReadConfigFileErrorToString(pinned_chain.error()) << ").";
    return false;
  }

  const std::optional<base::FilePath> long_target_path = ToExtendedLengthPath(
      pinned_chain->canonical_dir.Append(target_path.BaseName()));
  if (!long_target_path.has_value()) {
    LOG(ERROR) << "Failed to build extended-length target path for "
               << target_path.value();
    return false;
  }

  // 2. Create a secure temporary file with a random name and protected DACL.
  std::optional<base::win::SecurityDescriptor> sd =
      base::win::SecurityDescriptor::FromSddl(sddl);
  if (!sd.has_value()) {
    PLOG(ERROR) << "Failed to convert SDDL to security descriptor.";
    return false;
  }
  std::optional<base::win::SecurityDescriptor::SelfRelative> self_relative_sd =
      sd->ToSelfRelative();
  if (!self_relative_sd.has_value()) {
    PLOG(ERROR) << "Failed to serialize security descriptor.";
    return false;
  }

  SECURITY_ATTRIBUTES sa = {sizeof(sa), self_relative_sd->get(), FALSE};
  base::FilePath long_temp_path;
  base::win::ScopedHandle temp_file;

  for (int i = 0; i < 5; ++i) {
    std::string random_name =
        base::UnguessableToken::Create().ToString() + ".json~";
    std::optional<base::FilePath> candidate = ToExtendedLengthPath(
        pinned_chain->canonical_dir.AppendASCII(random_name));
    if (!candidate.has_value()) {
      LOG(ERROR) << "Failed to build extended-length temp path.";
      return false;
    }
    long_temp_path = std::move(*candidate);

    // CREATE_NEW and FILE_FLAG_OPEN_REPARSE_POINT ensure we don't follow an
    // existing junction or overwrite an existing file.
    temp_file.Set(::CreateFileW(
        long_temp_path.value().c_str(), GENERIC_WRITE, 0, &sa, CREATE_NEW,
        FILE_FLAG_SEQUENTIAL_SCAN | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));

    if (temp_file.is_valid()) {
      break;
    }

    if (::GetLastError() != ERROR_FILE_EXISTS) {
      PLOG(ERROR) << "Failed to create secure temp file in "
                  << pinned_chain->canonical_dir.value();
      return false;
    }
  }

  if (!temp_file.is_valid()) {
    LOG(ERROR) << "Failed to generate a unique secure temp file name.";
    return false;
  }

  // 3. Write content and flush to disk.
  DWORD written = 0;
  if (!::WriteFile(temp_file.Get(), content.c_str(),
                   static_cast<DWORD>(content.length()), &written, nullptr) ||
      written != content.length()) {
    PLOG(ERROR) << "Failed to write to temp file: " << long_temp_path.value();
    temp_file.Close();
    ::DeleteFileW(long_temp_path.value().c_str());
    return false;
  }

  if (!::FlushFileBuffers(temp_file.Get())) {
    PLOG(ERROR) << "Failed to flush temp file buffers: "
                << long_temp_path.value();
    temp_file.Close();
    ::DeleteFileW(long_temp_path.value().c_str());
    return false;
  }

  temp_file.Close();

  // 4. Atomic replacement.
  // We use MoveFileExW with MOVEFILE_REPLACE_EXISTING because it is atomic
  // on the same volume and preserves the security descriptor of the temporary
  // file (unlike ReplaceFileW which inherits the target's ACLs).
  if (!MoveFileReplaceWithSharingRetry(long_temp_path, *long_target_path,
                                       sleep_for_retry)) {
    PLOG(ERROR) << "Failed to move temp file to target: "
                << target_path.value();
    ::DeleteFileW(long_temp_path.value().c_str());
    return false;
  }

  return true;
}

// Writes the configuration file up to |kMaxConfigFileSize| in size.
bool WriteConfig(const base::FilePath& config_dir,
                 const base::DictValue& config,
                 SleepForRetryFn sleep_for_retry) {
  std::string config_json = HostConfigToJson(config);
  if (config_json.length() > kMaxConfigFileSize) {
    LOG(ERROR) << "Config is larger than the max size: " << kMaxConfigFileSize;
    return false;
  }

  // Ensure the required fields are present.
  if (!config.FindStr(kHostIdConfigPath)) {
    LOG(ERROR) << "Config is missing " << kHostIdConfigPath;
    return false;
  }
  ASSIGN_OR_RETURN(std::string_view host_owner,
                   config.FindStr(kHostOwnerConfigPath), [] {
                     LOG(ERROR) << "Config is missing " << kHostOwnerConfigPath;
                     return false;
                   });
  if (!config.FindStr(kHostSecretHashConfigPath) &&
      !IsGoogleEmail(host_owner)) {
    // PIN authentication is not needed for Google hosts so we only want to
    // fail if a secret_hash value isn't present for a non-Google host.
    LOG(ERROR) << "Config is missing " << kHostSecretHashConfigPath;
    return false;
  }
  if (!config.FindStr(kServiceAccountConfigPath) &&
      !config.FindStr(kDeprecatedXmppLoginConfigPath)) {
    LOG(ERROR) << "Config is missing " << kServiceAccountConfigPath << " and "
               << kDeprecatedXmppLoginConfigPath;
    return false;
  }

  // Write full configuration.
  base::FilePath full_config_path = config_dir.Append(kDefaultHostConfigFile);
  if (!WriteConfigSafe(full_config_path, config_json, kAdminOnlyProtectedSddl,
                       sleep_for_retry)) {
    return false;
  }

  // Extract the unprivileged fields from the configuration.
  base::DictValue unprivileged_config;
  for (const auto& key : DaemonController::kUnprivilegedConfigKeys) {
    if (const base::Value* value = config.Find(key)) {
      unprivileged_config.Set(key, value->Clone());
    }
  }

  // Write the unprivileged configuration file.
  base::FilePath unprivileged_config_path =
      config_dir.Append(kDefaultUnprivilegedConfigFileName);
  return WriteConfigSafe(unprivileged_config_path,
                         HostConfigToJson(unprivileged_config),
                         kUnprivilegedHostConfigFileSddl, sleep_for_retry);
}

DaemonController::State ConvertToDaemonState(DWORD service_state) {
  switch (service_state) {
    case SERVICE_RUNNING:
      return DaemonController::STATE_STARTED;

    case SERVICE_CONTINUE_PENDING:
    case SERVICE_START_PENDING:
      return DaemonController::STATE_STARTING;

    case SERVICE_PAUSE_PENDING:
    case SERVICE_STOP_PENDING:
      return DaemonController::STATE_STOPPING;

    case SERVICE_PAUSED:
    case SERVICE_STOPPED:
      return DaemonController::STATE_STOPPED;

    default:
      NOTREACHED();
  }
}

ScopedScHandle OpenService(DWORD access) {
  // Open the service and query its current state.
  ScopedScHandle scmanager(
      ::OpenSCManagerW(nullptr, SERVICES_ACTIVE_DATABASE,
                       SC_MANAGER_CONNECT | SC_MANAGER_ENUMERATE_SERVICE));
  if (!scmanager.is_valid()) {
    PLOG(ERROR) << "Failed to connect to the service control manager";
    return ScopedScHandle();
  }

  ScopedScHandle service(
      ::OpenServiceW(scmanager.Get(), kWindowsServiceName, access));
  if (!service.is_valid()) {
    PLOG(ERROR) << "Failed to open the '" << kWindowsServiceName << "' service";
  }

  return service;
}

void InvokeCompletionCallback(DaemonController::CompletionCallback done,
                              bool success) {
  DaemonController::AsyncResult async_result =
      success ? DaemonController::RESULT_OK : DaemonController::RESULT_FAILED;
  std::move(done).Run(async_result);
}

bool StopDaemon() {
  DWORD access = SERVICE_CHANGE_CONFIG | SERVICE_QUERY_STATUS | SERVICE_START |
                 SERVICE_STOP;
  ScopedScHandle service = OpenService(access);
  if (!service.is_valid()) {
    return false;
  }

  // Change the service start type to 'manual'.
  if (!::ChangeServiceConfigW(service.Get(), SERVICE_NO_CHANGE,
                              SERVICE_DEMAND_START, SERVICE_NO_CHANGE, nullptr,
                              nullptr, nullptr, nullptr, nullptr, nullptr,
                              nullptr)) {
    PLOG(ERROR) << "Failed to change the '" << kWindowsServiceName
                << "' service start type to 'manual'";
    return false;
  }

  // Stop the service.
  SERVICE_STATUS status;
  if (!ControlService(service.Get(), SERVICE_CONTROL_STOP, &status)) {
    DWORD error = GetLastError();
    if (error != ERROR_SERVICE_NOT_ACTIVE) {
      LOG(ERROR) << "Failed to stop the '" << kWindowsServiceName
                 << "' service: " << error;
      return false;
    }
  }

  return true;
}

}  // namespace

DaemonControllerDelegateWin::DaemonControllerDelegateWin()
    : config_dir_(GetConfigDir()) {}

DaemonControllerDelegateWin::DaemonControllerDelegateWin(
    const base::FilePath& config_dir)
    : config_dir_(config_dir) {}

DaemonControllerDelegateWin::~DaemonControllerDelegateWin() {}

DaemonController::State DaemonControllerDelegateWin::GetState() {
  // TODO(alexeypa): Make the thread alertable, so we can switch to APC
  // notifications rather than polling.
  ScopedScHandle service = OpenService(SERVICE_QUERY_STATUS);
  if (!service.is_valid()) {
    return DaemonController::STATE_UNKNOWN;
  }

  SERVICE_STATUS status;
  if (!::QueryServiceStatus(service.Get(), &status)) {
    PLOG(ERROR) << "Failed to query the state of the '" << kWindowsServiceName
                << "' service";
    return DaemonController::STATE_UNKNOWN;
  }

  return ConvertToDaemonState(status.dwCurrentState);
}

std::optional<base::DictValue> DaemonControllerDelegateWin::GetConfig() {
  auto sleep_for_retry = [this](base::TimeDelta delay) {
    SleepForTransientRetry(delay);
  };
  base::DictValue config;
  if (!ReadConfig(config_dir_.Append(kDefaultUnprivilegedConfigFileName),
                  /*require_trusted_security=*/is_privileged(), sleep_for_retry,
                  config)) {
    return std::nullopt;
  }

  return std::move(config);
}

void DaemonControllerDelegateWin::UpdateConfig(
    base::DictValue updated_config,
    DaemonController::CompletionCallback done) {
  // Only `SetConfigAndStart()` provisions a new host; `UpdateConfig()` must
  // fail rather than creating a missing configuration directory.
  if (::GetFileAttributesW(config_dir_.value().c_str()) ==
      INVALID_FILE_ATTRIBUTES) {
    PLOG(ERROR) << "Config directory does not exist or cannot be accessed: "
                << config_dir_.value();
    InvokeCompletionCallback(std::move(done), false);
    return;
  }

  // Ensure the configuration directory chain is hardened (replacing any
  // unrecorded or weakened pre-existing directory while preserving trusted
  // config files and purging untrusted entries) before reading or writing.
  std::vector<base::FilePath> created_dirs;
  if (!SecureConfigDirectory(config_dir_, &created_dirs) ||
      !created_dirs.empty()) {
    LOG(ERROR) << "Failed to secure existing config directory: "
               << config_dir_.value();
    InvokeCompletionCallback(std::move(done), false);
    return;
  }

  auto sleep_for_retry = [this](base::TimeDelta delay) {
    SleepForTransientRetry(delay);
  };

  // Get the old config. `require_trusted_security=true` provides
  // defense-in-depth behind `SecureConfigDirectory()` (covered directly at the
  // helper layer in `file_security_util_unittest.cc`).
  base::DictValue config;
  if (!ReadConfig(config_dir_.Append(kDefaultHostConfigFile),
                  /*require_trusted_security=*/true, sleep_for_retry, config)) {
    InvokeCompletionCallback(std::move(done), false);
    return;
  }

  // Merge items from the new config into the existing config.
  config.Merge(std::move(updated_config));

  // Write the updated config.
  bool result = WriteConfig(config_dir_, config, sleep_for_retry);

  InvokeCompletionCallback(std::move(done), result);
}

void DaemonControllerDelegateWin::Stop(
    DaemonController::CompletionCallback done) {
  bool result = StopDaemon();

  InvokeCompletionCallback(std::move(done), result);
}

DaemonController::UsageStatsConsent
DaemonControllerDelegateWin::GetUsageStatsConsent() {
  DaemonController::UsageStatsConsent consent;
  consent.supported = true;
  consent.allowed = true;
  consent.set_by_policy = false;

  // Get the recorded user's consent.
  bool allowed;
  bool set_by_policy;
  // If the user's consent is not recorded yet, assume that the user didn't
  // consent to collecting crash dumps.
  if (remoting::GetUsageStatsConsent(&allowed, &set_by_policy)) {
    consent.allowed = allowed;
    consent.set_by_policy = set_by_policy;
  }

  return consent;
}

bool DaemonControllerDelegateWin::is_privileged() const {
  return base::IsCurrentProcessElevated();
}

void DaemonControllerDelegateWin::CheckPermission(
    bool it2me,
    DaemonController::BoolCallback callback) {
  std::move(callback).Run(true);
}

void DaemonControllerDelegateWin::SetConfigAndStart(
    base::DictValue config,
    bool consent,
    DaemonController::CompletionCallback done) {
  // Record the user's consent.
  if (!remoting::SetUsageStatsConsent(consent)) {
    InvokeCompletionCallback(std::move(done), false);
    return;
  }

  // Create (if missing), validate, and harden the configuration directory
  // chain below `%ProgramData%`, replacing any unrecorded or weakened
  // pre-existing directory so retained handles from an unprivileged creator
  // cannot tamper with the configuration.
  if (!SecureConfigDirectory(config_dir_)) {
    LOG(ERROR) << "Failed to secure config directory: " << config_dir_.value();
    InvokeCompletionCallback(std::move(done), false);
    return;
  }

  // Set the configuration.
  auto sleep_for_retry = [this](base::TimeDelta delay) {
    SleepForTransientRetry(delay);
  };
  if (!WriteConfig(config_dir_, config, sleep_for_retry)) {
    InvokeCompletionCallback(std::move(done), false);
    return;
  }

  // Start daemon.
  InvokeCompletionCallback(std::move(done), StartDaemon());
}

void DaemonControllerDelegateWin::SleepForTransientRetry(
    base::TimeDelta delay) {
  base::PlatformThread::Sleep(delay);
}

bool DaemonControllerDelegateWin::StartDaemon() {
  DWORD access = SERVICE_CHANGE_CONFIG | SERVICE_QUERY_STATUS | SERVICE_START |
                 SERVICE_STOP;
  ScopedScHandle service = OpenService(access);
  if (!service.is_valid()) {
    return false;
  }

  // Change the service start type to 'auto'.
  if (!::ChangeServiceConfigW(service.Get(), SERVICE_NO_CHANGE,
                              SERVICE_AUTO_START, SERVICE_NO_CHANGE, nullptr,
                              nullptr, nullptr, nullptr, nullptr, nullptr,
                              nullptr)) {
    PLOG(ERROR) << "Failed to change the '" << kWindowsServiceName
                << "' service start type to 'auto'";
    return false;
  }

  // Start the service.
  if (!StartService(service.Get(), 0, nullptr)) {
    DWORD error = GetLastError();
    if (error != ERROR_SERVICE_ALREADY_RUNNING) {
      LOG(ERROR) << "Failed to start the '" << kWindowsServiceName
                 << "' service: " << error;

      return false;
    }
  }

  return true;
}

scoped_refptr<DaemonController> DaemonController::Create() {
  return new DaemonController(
      base::WrapUnique(new DaemonControllerDelegateWin()));
}

}  // namespace remoting
