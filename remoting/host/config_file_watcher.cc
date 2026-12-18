// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/config_file_watcher.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/command_line.h"
#include "base/files/file_path_watcher.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "build/build_config.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>

#include <cstddef>
#include <string_view>

#include "base/base_paths_win.h"
#include "base/check_is_test.h"
#include "base/functional/callback.h"
#include "base/path_service.h"
#include "base/types/expected.h"
#include "base/win/access_token.h"
#include "base/win/scoped_handle.h"
#include "base/win/sid.h"
#include "remoting/host/win/file_security_util.h"
#else
#include "base/files/file_util.h"
#endif

namespace remoting {

// The name of the command-line switch used to specify the host configuration
// file to use.
const char kHostConfigSwitchName[] = "host-config";

const base::FilePath::CharType kDefaultHostConfigFile[] =
    FILE_PATH_LITERAL("host.json");

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
const base::FilePath::CharType kDefaultUnprivilegedConfigFileName[] =
    FILE_PATH_LITERAL("host_unprivileged.json");
#endif

#if BUILDFLAG(IS_WIN)
namespace {

// Maximum number of times to retry transient sharing/lock violations during
// watch setup or configuration reads before reporting an error.
constexpr int kMaxRetries = 3;

struct WindowsConfigSecurityPolicy {
  bool require_trusted_security = true;
  base::FilePath trusted_root;
};

std::string_view ReadConfigFileErrorToString(ReadConfigFileError error) {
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

bool ShouldRequireTrustedSecurityForProcess() {
  std::optional<base::win::AccessToken> token =
      base::win::AccessToken::FromCurrentProcess();
  if (!token.has_value()) {
    PLOG(ERROR) << "Failed to query current process token; enforcing strict "
                << "configuration security checks.";
    return true;
  }
  return token->User() == base::win::Sid(base::win::WellKnownSid::kLocalSystem);
}

WindowsConfigSecurityPolicy ResolveConfigSecurityPolicy(
    const base::FilePath& config_path) {
  base::FilePath common_app_data;
  const bool has_common_app_data =
      base::PathService::Get(base::DIR_COMMON_APP_DATA, &common_app_data) &&
      !common_app_data.empty();
  const bool under_common_app_data =
      has_common_app_data && IsDescendantPath(common_app_data, config_path);
  return {
      .require_trusted_security = !has_common_app_data ||
                                  under_common_app_data ||
                                  ShouldRequireTrustedSecurityForProcess(),
      .trusted_root =
          under_common_app_data ? std::move(common_app_data) : base::FilePath(),
  };
}

ReadConfigFileError MapPreWatchOpenError(DWORD err) {
  if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
    return ReadConfigFileError::kNotFound;
  }
  if (err == ERROR_SHARING_VIOLATION || err == ERROR_LOCK_VIOLATION) {
    return ReadConfigFileError::kTransientError;
  }
  if (err == ERROR_ACCESS_DENIED || err == ERROR_INVALID_NAME ||
      err == ERROR_BAD_FILE_TYPE) {
    return ReadConfigFileError::kSecurityViolation;
  }
  return ReadConfigFileError::kIoError;
}

// Validates `config_path` before arming `base::FilePathWatcher` so
// `FilePathWatcherImpl::WatchWithChangeInfo()` (which calls `GetFileInfo()` and
// `CreateFileW()` without `FILE_FLAG_OPEN_REPARSE_POINT`,
// `SECURITY_IDENTIFICATION`, or `\\?\` normalization suppression) cannot
// traverse an untrusted junction/symlink, probe a pipe/DOS-device/UNC target,
// or strip trailing dots/spaces on a non-extended path. Returns a
// `PinnedDirectoryChain` (populated with pinning handles when
// `require_trusted_security` is true, or empty otherwise) to hold across
// `FilePathWatcher::Watch()`, or `ReadConfigFileError` on failure.
base::expected<PinnedDirectoryChain, ReadConfigFileError>
ValidateAndPinConfigPathForWatch(const base::FilePath& config_path) {
  const bool is_extended_path = config_path.value().starts_with(L"\\\\?\\");
  const std::wstring base_name = config_path.BaseName().value();
  if (!ValidateConfigFilePath(config_path).has_value() ||
      config_path.DirName() == config_path || base_name.empty() ||
      (!is_extended_path &&
       (base_name.ends_with(L'.') || base_name.ends_with(L' ')))) {
    LOG(ERROR) << "Refusing to watch invalid configuration path '"
               << config_path.value() << "'.";
    return base::unexpected(ReadConfigFileError::kSecurityViolation);
  }

  const WindowsConfigSecurityPolicy policy =
      ResolveConfigSecurityPolicy(config_path);
  PinnedDirectoryChain result_chain;
  base::FilePath open_path = config_path;
  if (policy.require_trusted_security) {
    base::expected<PinnedDirectoryChain, ReadConfigFileError> pinned_chain =
        VerifyAndPinConfigDir(config_path.DirName(), policy.trusted_root);
    if (!pinned_chain.has_value()) {
      return base::unexpected(pinned_chain.error());
    }
    open_path = pinned_chain->canonical_dir.Append(config_path.BaseName());
    result_chain = std::move(*pinned_chain);
  }

  // `FILE_READ_ATTRIBUTES` does not conflict with exclusive data/share locks.
  // `OpenEntryNoFollow()` opens reparse points without following them and
  // rejects non-disk objects without impersonation; the
  // `GetFileInformationByHandle()` check below then rejects reparse points and
  // directories. Fail closed on all open failures (including not-found) so
  // legacy DOS device names (e.g. `CON`, `NUL`) cannot bypass extended-path
  // validation and reach `FilePathWatcher::Watch()`.
  constexpr DWORD kShareAll =
      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
  base::expected<base::win::ScopedHandle, DWORD> opened = OpenEntryNoFollow(
      open_path, FILE_READ_ATTRIBUTES, kShareAll, PrivilegedRetry::kDisabled);
  if (!opened.has_value()) {
    if (opened.error() != ERROR_FILE_NOT_FOUND &&
        opened.error() != ERROR_PATH_NOT_FOUND) {
      LOG(ERROR) << "Pre-watch open failed for '" << config_path.value()
                 << "': " << logging::SystemErrorCodeToString(opened.error());
    }
    return base::unexpected(MapPreWatchOpenError(opened.error()));
  }

  BY_HANDLE_FILE_INFORMATION info = {};
  if (!::GetFileInformationByHandle(opened->Get(), &info)) {
    PLOG(ERROR) << "GetFileInformationByHandle failed before watch for '"
                << config_path.value() << "'";
    return base::unexpected(ReadConfigFileError::kIoError);
  }
  if ((info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 ||
      (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
    LOG(ERROR) << "Refusing to watch reparse point or directory '"
               << config_path.value() << "'.";
    return base::unexpected(ReadConfigFileError::kSecurityViolation);
  }

  return result_chain;
}

}  // namespace
#endif  // BUILDFLAG(IS_WIN)

std::optional<base::FilePath> ResolveRestrictedHostConfigPath(
    const base::CommandLine& cmd_line,
    const base::FilePath& required_config_path) {
  CHECK(!required_config_path.empty());
  CHECK(!required_config_path.ReferencesParent());

  if (!cmd_line.HasSwitch(kHostConfigSwitchName)) {
    return required_config_path;
  }

  base::FilePath config_path =
      cmd_line.GetSwitchValuePath(kHostConfigSwitchName);
  if (config_path.ReferencesParent() || config_path != required_config_path) {
    LOG(ERROR) << "Unsupported --" << kHostConfigSwitchName << " value '"
               << config_path.value() << "'; only '"
               << required_config_path.value() << "' is allowed.";
    return std::nullopt;
  }

  return required_config_path;
}

class ConfigFileWatcherImpl final
    : public base::RefCountedThreadSafe<ConfigFileWatcherImpl> {
 public:
  // Creates a configuration file watcher that lives on the |io_task_runner|
  // thread but posts config file updates on on |main_task_runner|.
  ConfigFileWatcherImpl(
      scoped_refptr<base::SingleThreadTaskRunner> main_task_runner,
      scoped_refptr<base::SingleThreadTaskRunner> io_task_runner,
      const base::FilePath& config_path);

  ConfigFileWatcherImpl(const ConfigFileWatcherImpl&) = delete;
  ConfigFileWatcherImpl& operator=(const ConfigFileWatcherImpl&) = delete;

  // Notify |delegate| of config changes.
  void Watch(ConfigWatcher::Delegate* delegate);

  // Stops watching the configuration file.
  void StopWatching();

#if BUILDFLAG(IS_WIN)
  void SetRetryOptionsForTesting(  // IN-TEST
      base::TimeDelta retry_delay,
      base::RepeatingClosure on_retry_scheduled);
#endif

 private:
  friend class base::RefCountedThreadSafe<ConfigFileWatcherImpl>;
  ~ConfigFileWatcherImpl();

  void FinishStopping();

  void WatchOnIoThread();
#if BUILDFLAG(IS_WIN)
  void StartWatchingOnIoThread();
#endif

  // Called every time the host configuration file is updated.
  void OnConfigUpdated(const base::FilePath& path, bool error);

  // Called to notify the delegate of updates/errors in the main thread.
  void NotifyUpdate(const std::string& config);
  void NotifyError();

  // Reads the configuration file and passes it to the delegate.
  void ReloadConfig();

  std::string config_;
  base::FilePath config_path_;

  std::unique_ptr<base::DelayTimer> config_updated_timer_;
#if BUILDFLAG(IS_WIN)
  std::unique_ptr<base::OneShotTimer> watch_retry_timer_;
#endif

  // Number of times an attempt to read the configuration file failed.
  int retries_;

  // Monitors the host configuration file.
  std::unique_ptr<base::FilePathWatcher> config_watcher_;

  raw_ptr<ConfigWatcher::Delegate> delegate_;

  scoped_refptr<base::SingleThreadTaskRunner> main_task_runner_;
  scoped_refptr<base::SingleThreadTaskRunner> io_task_runner_;

  base::TimeDelta retry_delay_ = base::Seconds(2);
#if BUILDFLAG(IS_WIN)
  base::RepeatingClosure on_retry_scheduled_for_testing_;
#endif

  // Minted once on `main_task_runner_` in `Watch()` and copied on
  // `io_task_runner_` so `weak_factory_` is never accessed concurrently with
  // `StopWatching()`.
  base::WeakPtr<ConfigFileWatcherImpl> weak_this_;
  base::WeakPtrFactory<ConfigFileWatcherImpl> weak_factory_{this};
};

ConfigFileWatcher::ConfigFileWatcher(
    scoped_refptr<base::SingleThreadTaskRunner> main_task_runner,
    scoped_refptr<base::SingleThreadTaskRunner> io_task_runner,
    const base::FilePath& config_path)
    : impl_(new ConfigFileWatcherImpl(main_task_runner,
                                      io_task_runner,
                                      config_path)) {}

ConfigFileWatcher::~ConfigFileWatcher() {
  impl_->StopWatching();
  impl_ = nullptr;
}

void ConfigFileWatcher::Watch(ConfigWatcher::Delegate* delegate) {
  impl_->Watch(delegate);
}

#if BUILDFLAG(IS_WIN)
void ConfigFileWatcher::SetRetryOptionsForTesting(
    base::TimeDelta retry_delay,
    base::RepeatingClosure on_retry_scheduled) {
  impl_->SetRetryOptionsForTesting(  // IN-TEST
      retry_delay, std::move(on_retry_scheduled));
}
#endif

ConfigFileWatcherImpl::ConfigFileWatcherImpl(
    scoped_refptr<base::SingleThreadTaskRunner> main_task_runner,
    scoped_refptr<base::SingleThreadTaskRunner> io_task_runner,
    const base::FilePath& config_path)
    : config_path_(config_path),
      retries_(0),
      delegate_(nullptr),
      main_task_runner_(main_task_runner),
      io_task_runner_(io_task_runner) {
  DCHECK(main_task_runner_->BelongsToCurrentThread());
}

void ConfigFileWatcherImpl::Watch(ConfigWatcher::Delegate* delegate) {
  DCHECK(main_task_runner_->BelongsToCurrentThread());
  DCHECK(!delegate_);

  delegate_ = delegate;
  weak_this_ = weak_factory_.GetWeakPtr();

  io_task_runner_->PostTask(
      FROM_HERE, base::BindOnce(&ConfigFileWatcherImpl::WatchOnIoThread, this));
}

#if BUILDFLAG(IS_WIN)
void ConfigFileWatcherImpl::SetRetryOptionsForTesting(
    base::TimeDelta retry_delay,
    base::RepeatingClosure on_retry_scheduled) {
  CHECK(main_task_runner_->BelongsToCurrentThread());
  CHECK(!delegate_);
  retry_delay_ = retry_delay;
  on_retry_scheduled_for_testing_ = std::move(on_retry_scheduled);
}
#endif

void ConfigFileWatcherImpl::WatchOnIoThread() {
  DCHECK(io_task_runner_->BelongsToCurrentThread());
  DCHECK(!config_updated_timer_);
  DCHECK(!config_watcher_);

  // Create the timer that will be used for delayed-reading the configuration
  // file.
  config_updated_timer_ = std::make_unique<base::DelayTimer>(
      FROM_HERE, retry_delay_, this, &ConfigFileWatcherImpl::ReloadConfig);

#if BUILDFLAG(IS_WIN)
  StartWatchingOnIoThread();
#else
  // Start watching the configuration file.
  config_watcher_ = std::make_unique<base::FilePathWatcher>();
  if (!config_watcher_->Watch(
          config_path_, base::FilePathWatcher::Type::kNonRecursive,
          base::BindRepeating(&ConfigFileWatcherImpl::OnConfigUpdated, this))) {
    PLOG(ERROR) << "Couldn't watch file '" << config_path_.value() << "'";
    main_task_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(&ConfigFileWatcherImpl::NotifyError, weak_this_));
    return;
  }

  // Force reloading of the configuration file at least once.
  ReloadConfig();
#endif  // BUILDFLAG(IS_WIN)
}

#if BUILDFLAG(IS_WIN)
void ConfigFileWatcherImpl::StartWatchingOnIoThread() {
  DCHECK(io_task_runner_->BelongsToCurrentThread());
  DCHECK(!config_watcher_);

  base::expected<PinnedDirectoryChain, ReadConfigFileError> pinned_chain =
      ValidateAndPinConfigPathForWatch(config_path_);
  if (!pinned_chain.has_value()) {
    if (pinned_chain.error() == ReadConfigFileError::kTransientError &&
        retries_ < kMaxRetries) {
      LOG(WARNING) << "Transient error validating config path '"
                   << config_path_.value() << "', retrying.";
      retries_ += 1;
      if (!watch_retry_timer_) {
        watch_retry_timer_ = std::make_unique<base::OneShotTimer>();
      }
      watch_retry_timer_->Start(
          FROM_HERE, retry_delay_,
          base::BindOnce(&ConfigFileWatcherImpl::StartWatchingOnIoThread,
                         base::Unretained(this)));
      if (on_retry_scheduled_for_testing_) {
        CHECK_IS_TEST();
        on_retry_scheduled_for_testing_.Run();
      }
      return;
    }

    LOG(ERROR) << "Failed pre-watch verification for '" << config_path_.value()
               << "' (" << ReadConfigFileErrorToString(pinned_chain.error())
               << ").";
    main_task_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(&ConfigFileWatcherImpl::NotifyError, weak_this_));
    return;
  }

  watch_retry_timer_.reset();
  retries_ = 0;

  // Start watching the configuration file while `pinned_chain` keeps verified
  // ancestors pinned against rename/swap races.
  config_watcher_ = std::make_unique<base::FilePathWatcher>();
  if (!config_watcher_->Watch(
          config_path_, base::FilePathWatcher::Type::kNonRecursive,
          base::BindRepeating(&ConfigFileWatcherImpl::OnConfigUpdated, this))) {
    PLOG(ERROR) << "Couldn't watch file '" << config_path_.value() << "'";
    main_task_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(&ConfigFileWatcherImpl::NotifyError, weak_this_));
    return;
  }

  pinned_chain.value().handles.clear();

  // Force reloading of the configuration file at least once.
  ReloadConfig();
}
#endif  // BUILDFLAG(IS_WIN)

void ConfigFileWatcherImpl::StopWatching() {
  DCHECK(main_task_runner_->BelongsToCurrentThread());

  weak_factory_.InvalidateWeakPtrsAndDoom();
  delegate_ = nullptr;
  io_task_runner_->PostTask(
      FROM_HERE, base::BindOnce(&ConfigFileWatcherImpl::FinishStopping, this));
}

ConfigFileWatcherImpl::~ConfigFileWatcherImpl() {
  DCHECK(!config_updated_timer_);
#if BUILDFLAG(IS_WIN)
  DCHECK(!watch_retry_timer_);
#endif
  DCHECK(!config_watcher_);
}

void ConfigFileWatcherImpl::FinishStopping() {
  DCHECK(io_task_runner_->BelongsToCurrentThread());

  config_updated_timer_.reset();
#if BUILDFLAG(IS_WIN)
  watch_retry_timer_.reset();
#endif
  config_watcher_.reset();
}

void ConfigFileWatcherImpl::OnConfigUpdated(const base::FilePath& path,
                                            bool error) {
  DCHECK(io_task_runner_->BelongsToCurrentThread());

  // Call ReloadConfig() after a short delay, so that we will not try to read
  // the updated configuration file before it has been completely written.
  // If the writer moves the new configuration file into place atomically,
  // this delay may not be necessary.
  if (!error && config_path_ == path) {
    config_updated_timer_->Reset();
  }
}

void ConfigFileWatcherImpl::NotifyError() {
  DCHECK(main_task_runner_->BelongsToCurrentThread());

  delegate_->OnConfigWatcherError();
}

void ConfigFileWatcherImpl::NotifyUpdate(const std::string& config) {
  DCHECK(main_task_runner_->BelongsToCurrentThread());

  delegate_->OnConfigUpdated(config);
}

void ConfigFileWatcherImpl::ReloadConfig() {
  DCHECK(io_task_runner_->BelongsToCurrentThread());

  std::string config;
#if BUILDFLAG(IS_WIN)
  // Maximum configuration file size accepted on Windows (1 MiB, matching
  // `DaemonControllerDelegateWin`).
  static constexpr size_t kMaxConfigFileSize = 1024 * 1024;

  const WindowsConfigSecurityPolicy policy =
      ResolveConfigSecurityPolicy(config_path_);
  base::expected<std::string, ReadConfigFileError> read_result =
      ReadVerifiedConfigFile(config_path_, kMaxConfigFileSize,
                             policy.require_trusted_security,
                             policy.trusted_root);
  if (!read_result.has_value()) {
    // Retry only on transient sharing or locking violations; path, link-count,
    // ownership, and DACL validation failures fail closed immediately.
    if (read_result.error() == ReadConfigFileError::kTransientError &&
        retries_ < kMaxRetries) {
      LOG(WARNING) << "Transient error reading '" << config_path_.value()
                   << "', retrying.";

      retries_ += 1;
      config_updated_timer_->Reset();
      if (on_retry_scheduled_for_testing_) {
        CHECK_IS_TEST();
        on_retry_scheduled_for_testing_.Run();
      }
      return;
    }

    LOG(ERROR) << "Failed to read verified config '" << config_path_.value()
               << "' (" << ReadConfigFileErrorToString(read_result.error())
               << ").";

    main_task_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(&ConfigFileWatcherImpl::NotifyError, weak_this_));
    return;
  }
  config = std::move(*read_result);
#else   // !BUILDFLAG(IS_WIN)
  if (!base::ReadFileToString(config_path_, &config)) {
    PLOG(ERROR) << "Failed to read '" << config_path_.value() << "'";

    main_task_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(&ConfigFileWatcherImpl::NotifyError, weak_this_));
    return;
  }
#endif  // !BUILDFLAG(IS_WIN)

  retries_ = 0;

  // Post an updated configuration only if it has actually changed.
  if (config_ != config) {
    config_ = std::move(config);
    main_task_runner_->PostTask(
        FROM_HERE, base::BindOnce(&ConfigFileWatcherImpl::NotifyUpdate,
                                  weak_this_, config_));
  }
}

}  // namespace remoting
