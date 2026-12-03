// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/shell_integration_win.h"

#include <objbase.h>

#include <shobjidl.h>
#include <windows.h>

#include <shlguid.h>
#include <stddef.h>
#include <stdint.h>
#include <wrl/client.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base_paths.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/path_service.h"
#include "base/sequence_checker.h"
#include "base/strings/cstring_view.h"
#include "base/strings/strcat.h"
#include "base/strings/strcat_win.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/thread_annotations.h"
#include "base/threading/platform_thread.h"
#include "base/threading/scoped_blocking_call.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/win/com_init_util.h"
#include "base/win/registry.h"
#include "base/win/scoped_co_mem.h"
#include "base/win/shlwapi.h"
#include "base/win/shortcut.h"
#include "chrome/browser/policy/policy_path_parser.h"
#include "chrome/browser/shell_integration.h"
#include "chrome/browser/shortcuts/platform_util_win.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/browser/win/registry_watcher.h"
#include "chrome/browser/win/util_win_service.h"
#include "chrome/common/chrome_constants.h"
#include "chrome/common/chrome_paths_internal.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/install_static/install_util.h"
#include "chrome/installer/util/install_util.h"
#include "chrome/installer/util/shell_util.h"
#include "chrome/installer/util/taskbar_util.h"
#include "chrome/installer/util/util_constants.h"
#include "chrome/services/util_win/public/mojom/util_win.mojom.h"
#include "components/variations/variations_associated_data.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "ui/base/l10n/l10n_util.h"

namespace shell_integration {

namespace {

// Helper function for GetAppId to generates profile id
// from profile path. "profile_id" is composed of sanitized basenames of
// user data dir and profile dir joined by a ".".
std::wstring GetProfileIdFromPath(const base::FilePath& profile_path) {
  // Return empty string if profile_path is empty
  if (profile_path.empty())
    return std::wstring();

  base::FilePath default_user_data_dir;
  // Return empty string if profile_path is in default user data
  // dir and is the default profile.
  if (chrome::GetDefaultUserDataDirectory(&default_user_data_dir) &&
      profile_path.DirName() == default_user_data_dir &&
      profile_path.BaseName().value() ==
          base::ASCIIToWide(chrome::kInitialProfile)) {
    return std::wstring();
  }

  // Get joined basenames of user data dir and profile.
  std::wstring basenames = profile_path.DirName().BaseName().value() + L"." +
                           profile_path.BaseName().value();

  std::wstring profile_id;
  profile_id.reserve(basenames.size());

  // Generate profile_id from sanitized basenames.
  for (size_t i = 0; i < basenames.length(); ++i) {
    if (base::IsAsciiAlpha(basenames[i]) ||
        base::IsAsciiDigit(basenames[i]) ||
        basenames[i] == L'.')
      profile_id += basenames[i];
  }

  return profile_id;
}

std::wstring GetAppUserModelIdImpl(const std::wstring& prefix,
                                   const std::wstring& app_name,
                                   const base::FilePath& profile_path) {
  std::vector<std::wstring> components;
  if (!prefix.empty())
    components.push_back(prefix);
  components.push_back(app_name);
  const std::wstring profile_id(GetProfileIdFromPath(profile_path));
  if (!profile_id.empty())
    components.push_back(profile_id);
  return ShellUtil::BuildAppUserModelId(components);
}

// Gets expected app id for given Chrome (based on |command_line| and
// |is_per_user_install|).
std::wstring GetExpectedAppId(const base::CommandLine& command_line,
                              bool is_per_user_install) {
  if (command_line.HasSwitch(switches::kOmniboxEverywhere)) {
    // Omnibox Everywhere windows use a profile-independent app AUMI.
    return win::GetAppUserModelIdForApp(chrome::kOmniboxEverywhereAppName,
                                        /*profile_path=*/base::FilePath());
  }

  base::FilePath user_data_dir;
  if (command_line.HasSwitch(switches::kUserDataDir))
    user_data_dir = command_line.GetSwitchValuePath(switches::kUserDataDir);
  // Adjust with any policy that overrides any other way to set the path.
  policy::path_parser::CheckUserDataDirPolicy(&user_data_dir);
  if (user_data_dir.empty())
    chrome::GetDefaultUserDataDirectory(&user_data_dir);
  CHECK(!user_data_dir.empty(), base::NotFatalUntil::M162);

  base::FilePath profile_subdir;
  if (command_line.HasSwitch(switches::kProfileDirectory)) {
    profile_subdir =
        command_line.GetSwitchValuePath(switches::kProfileDirectory);
  } else {
    profile_subdir = base::FilePath(base::ASCIIToWide(chrome::kInitialProfile));
  }
  // TODO(crbug.com/586454679): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK(!profile_subdir.empty());

  base::FilePath profile_path = user_data_dir.Append(profile_subdir);
  std::wstring prefix;
  std::wstring app_name;
  if (command_line.HasSwitch(switches::kApp)) {
    app_name = base::UTF8ToWide(web_app::GenerateApplicationNameFromURL(
        GURL(command_line.GetSwitchValueASCII(switches::kApp))));
    prefix = install_static::GetBaseAppId();
  } else if (command_line.HasSwitch(switches::kAppId)) {
    app_name = base::UTF8ToWide(web_app::GenerateApplicationNameFromAppId(
        command_line.GetSwitchValueASCII(switches::kAppId)));
    prefix = install_static::GetBaseAppId();
  } else {
    app_name = ShellUtil::GetBrowserModelId(is_per_user_install);
  }
  CHECK(!app_name.empty(), base::NotFatalUntil::M162);

  return GetAppUserModelIdImpl(prefix, app_name, profile_path);
}

// Windows treats a given scheme as an Internet scheme only if its registry
// entry has a "URL Protocol" key. Check this, otherwise we allow ProgIDs to be
// used as custom scheme which leads to security bugs.
bool IsValidCustomScheme(const std::wstring& scheme) {
  if (scheme.empty())
    return false;
  base::win::RegKey cmd_key(HKEY_CLASSES_ROOT, scheme.c_str(), KEY_QUERY_VALUE);
  return cmd_key.Valid() && cmd_key.HasValue(L"URL Protocol");
}

// Windows 8 introduced a new scheme->executable binding system which cannot
// be retrieved in the HKCR registry subkey method implemented below. We call
// AssocQueryString with the new Win8-only flag ASSOCF_IS_PROTOCOL instead.
std::u16string GetForSchemeUsingAssocQuery(const GURL& url,
                                           ASSOCSTR assoc_str) {
  const std::wstring url_scheme = base::ASCIIToWide(url.GetScheme());
  if (!IsValidCustomScheme(url_scheme)) {
    return std::u16string();
  }

  wchar_t out_buffer[1024];
  DWORD buffer_size = std::size(out_buffer);
  HRESULT hr =
      AssocQueryString(ASSOCF_IS_PROTOCOL, assoc_str, url_scheme.c_str(), NULL,
                       out_buffer, &buffer_size);
  if (FAILED(hr)) {
    return std::u16string();
  }
  return base::AsString16(out_buffer);
}

std::u16string GetAppForSchemeUsingRegistry(const GURL& url) {
  const std::wstring url_scheme = base::ASCIIToWide(url.GetScheme());
  if (!IsValidCustomScheme(url_scheme)) {
    return std::u16string();
  }

  // First, try and extract the application's display name.
  std::wstring command_to_launch;
  base::win::RegKey cmd_key_name(HKEY_CLASSES_ROOT, url_scheme.c_str(),
                                 KEY_READ);
  if (cmd_key_name.ReadValue(NULL, &command_to_launch) == ERROR_SUCCESS &&
      !command_to_launch.empty()) {
    return base::AsString16(command_to_launch);
  }

  // Otherwise, parse the command line in the registry, and return the basename
  // of the program path if it exists.
  const std::wstring cmd_key_path = url_scheme + L"\\shell\\open\\command";
  base::win::RegKey cmd_key_exe(HKEY_CLASSES_ROOT, cmd_key_path.c_str(),
                                KEY_READ);
  if (cmd_key_exe.ReadValue(NULL, &command_to_launch) == ERROR_SUCCESS) {
    base::CommandLine command_line(
        base::CommandLine::FromString(command_to_launch));
    return command_line.GetProgram().BaseName().AsUTF16Unsafe();
  }

  return std::u16string();
}

DefaultWebClientState GetDefaultWebClientStateFromShellUtilDefaultState(
    ShellUtil::DefaultState default_state) {
  switch (default_state) {
    case ShellUtil::UNKNOWN_DEFAULT:
      return DefaultWebClientState::UNKNOWN_DEFAULT;
    case ShellUtil::NOT_DEFAULT:
      return DefaultWebClientState::NOT_DEFAULT;
    case ShellUtil::IS_DEFAULT:
      return DefaultWebClientState::IS_DEFAULT;
    case ShellUtil::OTHER_MODE_IS_DEFAULT:
      return DefaultWebClientState::OTHER_MODE_IS_DEFAULT;
  }
  NOTREACHED();
}

Microsoft::WRL::ComPtr<IApplicationAssociationRegistration>
CreateAssociationRegistration() {
  Microsoft::WRL::ComPtr<IApplicationAssociationRegistration> registration;
  if (FAILED(::SHCreateAssociationRegistration(IID_PPV_ARGS(&registration)))) {
    return nullptr;
  }
  return registration;
}

// Queries the effective ProgId for `scheme`, returning `std::nullopt` on any
// COM or query failure.
std::optional<std::wstring> QuerySchemeUserChoiceProgId(
    IApplicationAssociationRegistration* registration,
    base::wcstring_view scheme) {
  if (!registration || scheme.empty()) {
    return std::nullopt;
  }

  base::win::ScopedCoMem<wchar_t> prog_id;
  if (FAILED(registration->QueryCurrentDefault(scheme.c_str(), AT_URLPROTOCOL,
                                               AL_EFFECTIVE, &prog_id)) ||
      !prog_id) {
    return std::nullopt;
  }
  return std::wstring(prog_id.get());
}

bool HasConfirmedProgIdChange(
    const std::optional<std::wstring>& initial_prog_id,
    const std::optional<std::wstring>& current_prog_id) {
  return initial_prog_id.has_value() && current_prog_id.has_value() &&
         !current_prog_id->empty() && *current_prog_id != *initial_prog_id;
}

std::wstring GetExpectedChromeBrowserProgId() {
  return base::StrCat({install_static::GetBrowserProgIdPrefix(),
                       ShellUtil::GetCurrentInstallationSuffix(
                           base::PathService::CheckedGet(base::FILE_EXE))});
}

// Monitors Windows protocol association registry keys for a system settings
// interaction and invokes `on_finished_callback` at most once, either when the
// user finishes making a choice or when a 2-minute fallback timer expires.
//
// When `kOpenSystemSettingsWatchUrlAssociations` is enabled, watches the
// `UrlAssociations` root key with a single `base::win::RegKey` (subtree watch),
// re-arming on each change and waiting for a trailing-edge quiet period
// (`kOpenSystemSettingsQuietPeriod`) before querying effective ProgIds. Once
// either Chrome is the default handler for every requested scheme or every
// requested scheme has a confirmed non-empty ProgId different from its initial
// snapshot, concludes the interaction early.
//
// When the feature is disabled, falls back to the legacy path watching each
// scheme's `UrlAssociations\<scheme>\UserChoice` key once and concluding once
// all initialized watchers have fired.
//
// Self-owning singleton: at most one instance exists at a time. Starting a new
// interaction deletes any prior instance and destroys its callback without
// running it.
class OpenSystemSettingsHelper {
 public:
  OpenSystemSettingsHelper(const OpenSystemSettingsHelper&) = delete;
  OpenSystemSettingsHelper& operator=(const OpenSystemSettingsHelper&) = delete;

  // Begins monitoring `schemes` and runs non-null `on_finished_callback` at
  // most once when the interaction concludes; cancels any in-flight instance
  // without running its callback. `schemes` must contain at least one element.
  static void Begin(
      base::span<const std::wstring_view> schemes,
      base::OnceClosure on_finished_callback,
      win::SystemSettingsSchemeProgIdCallback prog_id_callback = {},
      win::SystemSettingsRegistryWatchCallback watch_callback = {}) {
    CHECK(!schemes.empty());
    CHECK(on_finished_callback);
    delete std::exchange(instance_, nullptr);
    instance_ = new OpenSystemSettingsHelper(
        schemes, std::move(on_finished_callback), std::move(prog_id_callback),
        std::move(watch_callback));
  }

  // Cancels any in-flight instance without running its completion callback.
  static void Reset() { delete std::exchange(instance_, nullptr); }

 private:
  struct SchemeState {
    std::wstring scheme;
    std::optional<std::wstring> initial_prog_id;
  };

  OpenSystemSettingsHelper(
      base::span<const std::wstring_view> schemes,
      base::OnceClosure on_finished_callback,
      win::SystemSettingsSchemeProgIdCallback prog_id_callback,
      win::SystemSettingsRegistryWatchCallback watch_callback)
      : on_finished_callback_(std::move(on_finished_callback)),
        prog_id_callback_(std::move(prog_id_callback)),
        watch_callback_(std::move(watch_callback)) {
    if (base::FeatureList::IsEnabled(
            win::kOpenSystemSettingsWatchUrlAssociations)) {
      // Arm the watcher before snapshotting initial ProgIds so no write between
      // the query and watch registration is missed.
      if (StartWatchingUrlAssociations()) {
        schemes_.reserve(schemes.size());
        Microsoft::WRL::ComPtr<IApplicationAssociationRegistration>
            registration =
                prog_id_callback_ ? nullptr : CreateAssociationRegistration();
        for (const std::wstring_view scheme : schemes) {
          std::wstring owned_scheme(scheme);
          std::optional<std::wstring> initial_prog_id =
              (prog_id_callback_ || registration)
                  ? GetEffectiveSchemeProgId(registration.Get(), owned_scheme)
                  : std::nullopt;
          schemes_.push_back(
              {std::move(owned_scheme), std::move(initial_prog_id)});
        }
      }
    } else {
      for (const std::wstring_view scheme : schemes) {
        AddRegistryWatcher(base::StrCat({L"SOFTWARE\\Microsoft\\Windows\\Shell"
                                         L"\\Associations\\UrlAssociations\\",
                                         scheme, L"\\UserChoice"})
                               .c_str());
      }
    }

    timer_.Start(FROM_HERE, base::Minutes(2), this,
                 &OpenSystemSettingsHelper::OnTimeout);
  }

  ~OpenSystemSettingsHelper() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  }

  // Arms (or re-arms) the single subtree watch on `UrlAssociations`.
  bool StartWatchingUrlAssociations()
      VALID_CONTEXT_REQUIRED(sequence_checker_) {
    static constexpr wchar_t kUrlAssociationsKeyPath[] =
        L"SOFTWARE\\Microsoft\\Windows\\Shell\\Associations\\UrlAssociations";
    if (watch_callback_) {
      // `base::Unretained(this)` is safe per the test hook contract:
      // `watch_callback_` must not invoke the callback after cancellation or
      // completion.
      return watch_callback_.Run(
          kUrlAssociationsKeyPath,
          base::BindOnce(&OpenSystemSettingsHelper::OnUrlAssociationsChanged,
                         base::Unretained(this)));
    }

    // `base::Unretained(this)` is safe because `this` owns
    // `url_associations_key_`, which cancels pending notifications on
    // destruction.
    if (url_associations_key_.Valid()) {
      if (url_associations_key_.StartWatching(base::BindOnce(
              &OpenSystemSettingsHelper::OnUrlAssociationsChanged,
              base::Unretained(this)))) {
        return true;
      }
      // Reset the entire `RegKey` (rather than calling `Close()`) so its
      // internal watcher state is also dropped before reopening.
      url_associations_key_ = base::win::RegKey();
    }
    if (url_associations_key_.Open(HKEY_CURRENT_USER, kUrlAssociationsKeyPath,
                                   KEY_NOTIFY) != ERROR_SUCCESS) {
      return false;
    }
    if (!url_associations_key_.StartWatching(
            base::BindOnce(&OpenSystemSettingsHelper::OnUrlAssociationsChanged,
                           base::Unretained(this)))) {
      url_associations_key_ = base::win::RegKey();
      return false;
    }
    return true;
  }

  std::optional<std::wstring> GetEffectiveSchemeProgId(
      IApplicationAssociationRegistration* registration,
      const std::wstring& scheme) const
      VALID_CONTEXT_REQUIRED(sequence_checker_) {
    if (prog_id_callback_) {
      return prog_id_callback_.Run(scheme);
    }
    return QuerySchemeUserChoiceProgId(registration, scheme);
  }

  void OnUrlAssociationsChanged() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

    // Re-arm immediately so subsequent subtree writes during the quiet period
    // are captured and reset the trailing-edge timer.
    StartWatchingUrlAssociations();
    quiet_period_timer_.Reset();
  }

  void OnQuietPeriodElapsed() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

    std::optional<base::ScopedBlockingCall> scoped_blocking_call;
    Microsoft::WRL::ComPtr<IApplicationAssociationRegistration> registration;
    if (!prog_id_callback_) {
      scoped_blocking_call.emplace(FROM_HERE, base::BlockingType::MAY_BLOCK);
      registration = CreateAssociationRegistration();
      if (!registration) {
        return;
      }
    }

    if (expected_chrome_prog_id_.empty()) {
      expected_chrome_prog_id_ = GetExpectedChromeBrowserProgId();
    }

    // Conclude early once Chrome is the default handler for every requested
    // scheme (including split-default states where only one scheme changed), or
    // once every requested scheme has a confirmed non-empty ProgId different
    // from its initial snapshot. Short-circuit as soon as neither can hold.
    bool all_chrome = true;
    bool all_changed = true;
    for (const SchemeState& entry : schemes_) {
      const std::optional<std::wstring> current_prog_id =
          GetEffectiveSchemeProgId(registration.Get(), entry.scheme);
      all_chrome &= (current_prog_id == expected_chrome_prog_id_);
      all_changed &=
          HasConfirmedProgIdChange(entry.initial_prog_id, current_prog_id);
      if (!all_chrome && !all_changed) {
        return;
      }
    }
    ConcludeInteraction();
  }

  // Called when a change is detected on one of the legacy `UserChoice` keys
  // being watched.
  // Note: All types of modification to the registry key will trigger this
  //       function even if the value change is the only one that matters. This
  //       is good enough for now.
  void OnRegistryKeyChanged() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    // Make sure all the registry watchers have fired.
    if (--registry_watcher_count_ == 0) {
      ConcludeInteraction();
    }
  }

  // Creates a legacy `RegistryWatcher` for `key_path`. Does nothing on
  // initialization failure.
  void AddRegistryWatcher(const wchar_t* key_path)
      VALID_CONTEXT_REQUIRED(sequence_checker_) {
    // `base::Unretained(this)` is safe because `this` owns
    // `registry_watchers_`, and `RegistryWatcher` will not run its callback
    // after destruction.
    base::OnceClosure on_change =
        base::BindOnce(&OpenSystemSettingsHelper::OnRegistryKeyChanged,
                       base::Unretained(this));
    if (watch_callback_) {
      if (watch_callback_.Run(key_path, std::move(on_change))) {
        ++registry_watcher_count_;
      }
      return;
    }

    auto reg_key = std::make_unique<base::win::RegKey>(HKEY_CURRENT_USER,
                                                       key_path, KEY_NOTIFY);
    if (reg_key->Valid()) {
      std::vector<std::wstring> key_paths = {key_path};
      auto registry_watcher =
          std::make_unique<RegistryWatcher>(key_paths, std::move(on_change));

      // Verify that the watcher is watching at least one registry key.
      if (registry_watcher->GetRegistryKeyCount() >= 1u) {
        registry_watchers_.push_back(std::move(registry_watcher));
        ++registry_watcher_count_;
      }
    }
  }

  void OnTimeout() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    ConcludeInteraction();
  }

  // Ends the monitoring with the system settings. Disposes of this instance
  // before running `on_finished_callback_` so `ConcludeInteraction()` does not
  // delete a new instance created re-entrantly by the callback.
  void ConcludeInteraction() VALID_CONTEXT_REQUIRED(sequence_checker_) {
    base::OnceClosure callback = std::move(on_finished_callback_);
    CHECK_EQ(instance_, this);
    delete std::exchange(instance_, nullptr);
    std::move(callback).Run();
  }

  // Used to make sure only one instance is alive at the same time.
  // TODO(crbug.com/592627117): Synchronize or restrict `instance_` to a single
  // sequence so competing cross-sequence calls cannot race on destruction.
  static OpenSystemSettingsHelper* instance_;

  // The function to call when the interaction with the system settings is
  // finished.
  base::OnceClosure on_finished_callback_ GUARDED_BY_CONTEXT(sequence_checker_);
  const win::SystemSettingsSchemeProgIdCallback prog_id_callback_
      GUARDED_BY_CONTEXT(sequence_checker_);
  const win::SystemSettingsRegistryWatchCallback watch_callback_
      GUARDED_BY_CONTEXT(sequence_checker_);

  // State for `kOpenSystemSettingsWatchUrlAssociations`.
  base::win::RegKey url_associations_key_ GUARDED_BY_CONTEXT(sequence_checker_);
  std::vector<SchemeState> schemes_ GUARDED_BY_CONTEXT(sequence_checker_);
  // Lazily populated on the first quiet-period evaluation (after the caller
  // updates Chrome registration and launches system settings).
  std::wstring expected_chrome_prog_id_ GUARDED_BY_CONTEXT(sequence_checker_);
  // `base::Unretained(this)` is safe because `this` owns `quiet_period_timer_`.
  base::RetainingOneShotTimer quiet_period_timer_ GUARDED_BY_CONTEXT(
      sequence_checker_){
      FROM_HERE,
      std::max(base::TimeDelta(), win::kOpenSystemSettingsQuietPeriod.Get()),
      base::BindRepeating(&OpenSystemSettingsHelper::OnQuietPeriodElapsed,
                          base::Unretained(this))};

  // State for the legacy per-scheme `UserChoice` path.
  int registry_watcher_count_ GUARDED_BY_CONTEXT(sequence_checker_) = 0;
  std::vector<std::unique_ptr<RegistryWatcher>> registry_watchers_
      GUARDED_BY_CONTEXT(sequence_checker_);

  base::OneShotTimer timer_ GUARDED_BY_CONTEXT(sequence_checker_);

  SEQUENCE_CHECKER(sequence_checker_);
};

OpenSystemSettingsHelper* OpenSystemSettingsHelper::instance_ = nullptr;

// Helper class to determine if Chrome is pinned to the taskbar. Hides the
// complexity of managing the lifetime of the connection to the ChromeWinUtil
// service.
class IsPinnedToTaskbarHelper {
 public:
  using ResultCallback = win::IsPinnedToTaskbarCallback;
  using ErrorCallback = win::ConnectionErrorCallback;

  IsPinnedToTaskbarHelper(const IsPinnedToTaskbarHelper&) = delete;
  IsPinnedToTaskbarHelper& operator=(const IsPinnedToTaskbarHelper&) = delete;

  static void GetState(ResultCallback result_callback);

 private:
  explicit IsPinnedToTaskbarHelper(ResultCallback result_callback);

  void OnConnectionError();
  void OnIsPinnedToTaskbarResult(bool succeeded, bool is_pinned_to_taskbar);

  mojo::Remote<chrome::mojom::UtilWin> remote_util_win_;

  ResultCallback result_callback_;

  SEQUENCE_CHECKER(sequence_checker_);
};

// static
void IsPinnedToTaskbarHelper::GetState(ResultCallback result_callback) {
  // Self-deleting when the ShellHandler completes.
  new IsPinnedToTaskbarHelper(std::move(result_callback));
}

IsPinnedToTaskbarHelper::IsPinnedToTaskbarHelper(ResultCallback result_callback)
    : remote_util_win_(LaunchUtilWinServiceInstance()),
      result_callback_(std::move(result_callback)) {
  CHECK(result_callback_, base::NotFatalUntil::M162);

  // |remote_util_win_| owns the callbacks and is guaranteed to be destroyed
  // before |this|, therefore making base::Unretained() safe to use.
  remote_util_win_.set_disconnect_handler(base::BindOnce(
      &IsPinnedToTaskbarHelper::OnConnectionError, base::Unretained(this)));
  remote_util_win_->IsPinnedToTaskbar(
      base::BindOnce(&IsPinnedToTaskbarHelper::OnIsPinnedToTaskbarResult,
                     base::Unretained(this)));
}

void IsPinnedToTaskbarHelper::OnConnectionError() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  delete this;
}

void IsPinnedToTaskbarHelper::OnIsPinnedToTaskbarResult(
    bool succeeded,
    bool is_pinned_to_taskbar) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  std::move(result_callback_).Run(succeeded, is_pinned_to_taskbar);
  delete this;
}

// Helper class to unpin shortcuts from the taskbar. Hides the complexity of
//  managing the lifetime of the connection to the Windows utility service.
class UnpinShortcutsHelper {
 public:
  UnpinShortcutsHelper(const UnpinShortcutsHelper&) = delete;
  UnpinShortcutsHelper& operator=(const UnpinShortcutsHelper&) = delete;

  static void DoUnpin(const std::vector<base::FilePath>& shortcuts,
                      base::OnceClosure completion_callback);

 private:
  UnpinShortcutsHelper(const std::vector<base::FilePath>& shortcuts,
                       base::OnceClosure completion_callback);

  void OnConnectionError();
  void OnUnpinShortcutResult();

  mojo::Remote<chrome::mojom::UtilWin> remote_util_win_;

  base::OnceClosure completion_callback_;

  SEQUENCE_CHECKER(sequence_checker_);
};

// static
void UnpinShortcutsHelper::DoUnpin(const std::vector<base::FilePath>& shortcuts,
                                   base::OnceClosure completion_callback) {
  // Self-deleting when the ShellHandler completes.
  new UnpinShortcutsHelper(shortcuts, std::move(completion_callback));
}

UnpinShortcutsHelper::UnpinShortcutsHelper(
    const std::vector<base::FilePath>& shortcuts,
    base::OnceClosure completion_callback)
    : remote_util_win_(LaunchUtilWinServiceInstance()),
      completion_callback_(std::move(completion_callback)) {
  CHECK(completion_callback_, base::NotFatalUntil::M162);

  // |remote_util_win_| owns the callbacks and is guaranteed to be destroyed
  // before |this|, therefore making base::Unretained() safe to use.
  remote_util_win_.set_disconnect_handler(base::BindOnce(
      &UnpinShortcutsHelper::OnConnectionError, base::Unretained(this)));
  remote_util_win_->UnpinShortcuts(
      shortcuts, base::BindOnce(&UnpinShortcutsHelper::OnUnpinShortcutResult,
                                base::Unretained(this)));
}

void UnpinShortcutsHelper::OnConnectionError() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::move(completion_callback_).Run();
  delete this;
}

void UnpinShortcutsHelper::OnUnpinShortcutResult() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  std::move(completion_callback_).Run();
  delete this;
}

// Helper class to create or update desktop shortcuts Hides the complexity of
// managing the lifetime of the connection to the Windows utility service.
class CreateOrUpdateShortcutsHelper {
 public:
  CreateOrUpdateShortcutsHelper(const CreateOrUpdateShortcutsHelper&) = delete;
  CreateOrUpdateShortcutsHelper& operator=(
      const CreateOrUpdateShortcutsHelper&) = delete;

  static void DoCreateOrUpdateShortcuts(
      const std::vector<base::FilePath>& shortcuts,
      const std::vector<base::win::ShortcutProperties>& properties,
      base::win::ShortcutOperation operation,
      win::CreateOrUpdateShortcutsResultCallback);

 private:
  CreateOrUpdateShortcutsHelper(
      const std::vector<base::FilePath>& shortcuts,
      const std::vector<base::win::ShortcutProperties>& properties,
      base::win::ShortcutOperation operation,
      win::CreateOrUpdateShortcutsResultCallback completion_callback);

  void OnConnectionError();
  void OnCreateOrUpdateShortcutResult(bool succeeded);

  mojo::Remote<chrome::mojom::UtilWin> remote_util_win_;

  win::CreateOrUpdateShortcutsResultCallback completion_callback_;

  SEQUENCE_CHECKER(sequence_checker_);
};

// static
void CreateOrUpdateShortcutsHelper::DoCreateOrUpdateShortcuts(
    const std::vector<base::FilePath>& shortcuts,
    const std::vector<base::win::ShortcutProperties>& properties,
    base::win::ShortcutOperation operation,
    win::CreateOrUpdateShortcutsResultCallback completion_callback) {
  // Self-deleting when the ShellHandler completes.
  new CreateOrUpdateShortcutsHelper(shortcuts, properties, operation,
                                    std::move(completion_callback));
}

CreateOrUpdateShortcutsHelper::CreateOrUpdateShortcutsHelper(
    const std::vector<base::FilePath>& shortcuts,
    const std::vector<base::win::ShortcutProperties>& properties,
    base::win::ShortcutOperation operation,
    win::CreateOrUpdateShortcutsResultCallback completion_callback)
    : remote_util_win_(LaunchUtilWinServiceInstance()),
      completion_callback_(std::move(completion_callback)) {
  CHECK(completion_callback_, base::NotFatalUntil::M162);

  // |remote_util_win_| owns the callbacks and is guaranteed to be destroyed
  // before |this|, therefore making base::Unretained() safe to use.
  remote_util_win_.set_disconnect_handler(
      base::BindOnce(&CreateOrUpdateShortcutsHelper::OnConnectionError,
                     base::Unretained(this)));
  remote_util_win_->CreateOrUpdateShortcuts(
      shortcuts, properties, operation,
      base::BindOnce(
          &CreateOrUpdateShortcutsHelper::OnCreateOrUpdateShortcutResult,
          base::Unretained(this)));
}

void CreateOrUpdateShortcutsHelper::OnConnectionError() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::move(completion_callback_).Run(false);
  delete this;
}

void CreateOrUpdateShortcutsHelper::OnCreateOrUpdateShortcutResult(
    bool succeeded) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::move(completion_callback_).Run(succeeded);
  delete this;
}

int MigrateChromeAndChromeProxyShortcuts(
    const base::FilePath& chrome_exe,
    const base::FilePath& chrome_proxy_path,
    const base::FilePath& shortcut_path) {
  int shortcuts_migrated =
      win::MigrateShortcutsInPathInternal(chrome_exe, shortcut_path);

  // Migrate any pinned PWA shortcuts in taskbar directory.
  shortcuts_migrated +=
      win::MigrateShortcutsInPathInternal(chrome_proxy_path, shortcut_path);
  return shortcuts_migrated;
}

std::wstring GetHttpSchemeUserChoiceProgId() {
  return QuerySchemeUserChoiceProgId(CreateAssociationRegistration().Get(),
                                     L"http")
      .value_or(std::wstring());
}

// Checks if any shortcut in `directory` points to `chrome_exe` and is confirmed
// pinned by IPinnedList3. Returns true immediately if a pinned shortcut is
// found. Sets `had_com_error` to true if any IPinnedList3 query fails.
bool CheckShortcutDirectoryForPin(const base::FilePath& directory,
                                  const base::FilePath& chrome_exe,
                                  bool& had_com_error) {
  CHECK(!directory.empty());

  base::FileEnumerator shortcuts_enum(directory, /*recursive=*/false,
                                      base::FileEnumerator::FILES,
                                      FILE_PATH_LITERAL("*.lnk"));
  base::FilePath target_path;
  for (base::FilePath shortcut = shortcuts_enum.Next(); !shortcut.empty();
       shortcut = shortcuts_enum.Next()) {
    if (base::win::ResolveShortcut(shortcut, &target_path, nullptr) &&
        base::FilePath::CompareEqualIgnoreCase(chrome_exe.value(),
                                               target_path.value())) {
      std::optional<bool> pinned = IsShortcutPinnedToTaskbar(shortcut);
      if (!pinned.has_value()) {
        had_com_error = true;
      } else if (*pinned) {
        return true;
      }
    }
  }

  return false;
}

// Checks subdirectories under `implicit_apps_path` for pinned Chrome shortcuts.
// Sets `had_com_error` to true if any IPinnedList3 query fails.
bool CheckImplicitAppShortcutsForPin(const base::FilePath& implicit_apps_path,
                                     const base::FilePath& chrome_exe,
                                     bool& had_com_error) {
  CHECK(!implicit_apps_path.empty());

  base::FileEnumerator directory_enum(implicit_apps_path, /*recursive=*/false,
                                      base::FileEnumerator::DIRECTORIES);
  for (base::FilePath sub_dir = directory_enum.Next(); !sub_dir.empty();
       sub_dir = directory_enum.Next()) {
    if (CheckShortcutDirectoryForPin(sub_dir, chrome_exe, had_com_error)) {
      return true;
    }
  }

  return false;
}

// Returns true if `filename` matches the canonical naming pattern used by
// ProfileShortcutManagerWin for profile-specific shortcuts:
// `<profile_name> - <product_name>.lnk` or
// `<profile_name> - <product_name> (<digits>).lnk`.
bool IsCanonicalProfileShortcutFilename(std::wstring_view filename,
                                        std::wstring_view product_name) {
  if (!base::EndsWith(filename, installer::kLnkExt,
                      base::CompareCase::INSENSITIVE_ASCII)) {
    return false;
  }
  filename.remove_suffix(std::wstring_view(installer::kLnkExt).size());

  // Strip an optional " (<digits>)" uniquifier suffix appended by
  // GetUniqueShortcutFilenameForProfile().
  if (filename.ends_with(L')')) {
    const size_t open_paren = filename.rfind(L" (");
    if (open_paren != std::wstring_view::npos) {
      const std::wstring_view digits =
          filename.substr(open_paren + 2, filename.size() - open_paren - 3);
      if (!digits.empty() &&
          std::ranges::all_of(digits, base::IsAsciiDigit<wchar_t>)) {
        filename.remove_suffix(filename.size() - open_paren);
      }
    }
  }

  // Require a non-empty profile name prefix before " - <product_name>".
  if (!filename.ends_with(product_name)) {
    return false;
  }
  filename.remove_suffix(product_name.size());
  static constexpr std::wstring_view kProfileProductSeparator = L" - ";
  return filename.size() > kProfileProductSeparator.size() &&
         filename.ends_with(kProfileProductSeparator);
}

int MigrateShortcutsInPath(const base::FilePath& chrome_exe,
                           const base::FilePath& path,
                           std::string_view target_location,
                           bool only_profile_shortcuts) {
  // This function may load DLL's so ensure it is running in a foreground
  // thread.
  CHECK_GT(base::PlatformThread::GetCurrentThreadType(),
           base::ThreadType::kBackground, base::NotFatalUntil::M162);

  const std::wstring product_name =
      only_profile_shortcuts
          ? base::AsWString(l10n_util::GetStringUTF16(IDS_SHORT_PRODUCT_NAME))
          : std::wstring();
  const std::wstring filter_pattern =
      only_profile_shortcuts
          ? base::StrCat({L"* - ", product_name, L"*", installer::kLnkExt})
          : base::StrCat({L"*", installer::kLnkExt});

  // Enumerate matching shortcuts in the given path directly. When
  // `only_profile_shortcuts` is true, `filter_pattern` filters by
  // "* - <product_name>*.lnk" at the OS FindFirstFileEx level so non-profile
  // shortcuts in the Start Menu are skipped without opening any files.
  base::FileEnumerator shortcuts_enum(path, /*recursive=*/false,
                                      base::FileEnumerator::FILES,
                                      filter_pattern);

  const bool is_per_user_install = InstallUtil::IsPerUserInstall();
  const bool migrate_shortcut_location =
      base::FeatureList::IsEnabled(win::kMigrateTaskbarShortcutLocation);

  int shortcuts_migrated = 0;
  for (base::FilePath shortcut = shortcuts_enum.Next(); !shortcut.empty();
       shortcut = shortcuts_enum.Next()) {
    if (only_profile_shortcuts &&
        !IsCanonicalProfileShortcutFilename(shortcut.BaseName().value(),
                                            product_name)) {
      continue;
    }

    constexpr uint32_t kResolveOptions =
        base::win::ShortcutProperties::PROPERTIES_TARGET |
        base::win::ShortcutProperties::PROPERTIES_ARGUMENTS |
        base::win::ShortcutProperties::PROPERTIES_APP_ID;
    base::win::ShortcutProperties shortcut_properties;
    if (!base::win::ResolveShortcutProperties(shortcut, kResolveOptions,
                                              &shortcut_properties) ||
        !base::FilePath::CompareEqualIgnoreCase(
            chrome_exe.value(), shortcut_properties.target.value())) {
      continue;
    }
    base::CommandLine command_line(base::CommandLine::FromString(
        base::StrCat({L"\"", shortcut_properties.target.value(), L"\" ",
                      shortcut_properties.arguments})));
    if (only_profile_shortcuts &&
        !command_line.HasSwitch(switches::kProfileDirectory)) {
      continue;
    }

    // Get the expected AppId for this Chrome shortcut.
    std::wstring expected_app_id(
        GetExpectedAppId(command_line, is_per_user_install));
    if (expected_app_id.empty()) {
      continue;
    }

    // Any properties that need to be updated on the shortcut will be stored in
    // `updated_properties`.
    base::win::ShortcutProperties updated_properties;

    // Validate the existing app id for the shortcut.
    if (shortcut_properties.app_id != expected_app_id) {
      updated_properties.set_app_id(expected_app_id);
    }

    // Ensure shortcuts are tagged with
    // `--source-shortcut-location=<target_location>`. Remove any existing
    // switch first in case the shortcut was pinned from another location (e.g.,
    // Desktop or Start Menu).
    if (migrate_shortcut_location &&
        command_line.GetSwitchValueASCII(switches::kSourceShortcutLocation) !=
            target_location) {
      command_line.RemoveSwitch(switches::kSourceShortcutLocation);
      command_line.AppendSwitchASCII(switches::kSourceShortcutLocation,
                                     target_location);
      updated_properties.set_arguments(command_line.GetArgumentsString());
    }

    // Update the shortcut if some of its properties need to be updated.
    if (updated_properties.options &&
        base::win::CreateOrUpdateShortcutLink(
            shortcut, updated_properties,
            base::win::ShortcutOperation::kUpdateExisting)) {
      ++shortcuts_migrated;
    }
  }
  return shortcuts_migrated;
}

}  // namespace

bool SetAsDefaultBrowser() {
  return false;
}

bool SetAsDefaultClientForScheme(const std::string& scheme) {
  return false;
}

std::u16string GetApplicationNameForScheme(const GURL& url) {
  // Query AssocQueryString for a human-readable description of the program
  // that will be invoked given the provided URL spec. This is used only to
  // populate the external scheme dialog box the user sees when invoking
  // an unknown external scheme.
  std::u16string application_name =
      GetForSchemeUsingAssocQuery(url, ASSOCSTR_FRIENDLYAPPNAME);
  if (!application_name.empty()) {
    return application_name;
  }

  return GetAppForSchemeUsingRegistry(url);
}

std::u16string GetProgIdForScheme(const GURL& url) {
  return GetForSchemeUsingAssocQuery(url, ASSOCSTR_PROGID);
}

DefaultWebClientState GetDefaultBrowser() {
  return GetDefaultWebClientStateFromShellUtilDefaultState(
      ShellUtil::GetChromeDefaultState());
}

// This method checks if Firefox is default browser by checking for the default
// HTTP scheme handler. Returns false in case of error or if Firefox is not
// the user's default http scheme client.
bool IsFirefoxDefaultBrowser() {
  return base::StartsWith(GetHttpSchemeUserChoiceProgId(), L"FirefoxURL",
                          base::CompareCase::SENSITIVE);
}

std::string GetFirefoxProgIdSuffix() {
  const std::wstring app_cmd = GetHttpSchemeUserChoiceProgId();
  static constexpr std::wstring_view kFirefoxProgIdPrefix(L"FirefoxURL-");
  if (base::StartsWith(app_cmd, kFirefoxProgIdPrefix,
                       base::CompareCase::SENSITIVE)) {
    // Returns the id that appears after the prefix "FirefoxURL-".
    return std::string(app_cmd.begin() + kFirefoxProgIdPrefix.size(),
                       app_cmd.end());
  }
  return std::string();
}

bool IsIEDefaultBrowser() {
  return GetHttpSchemeUserChoiceProgId() == L"IE.HTTP";
}

DefaultWebClientState IsDefaultClientForScheme(const std::string& scheme) {
  return GetDefaultWebClientStateFromShellUtilDefaultState(
      ShellUtil::GetChromeDefaultProtocolClientState(base::UTF8ToWide(scheme)));
}

DefaultWebClientState IsDefaultHandlerForFileExtension(
    const std::string& file_extension) {
  return GetDefaultWebClientStateFromShellUtilDefaultState(
      ShellUtil::GetChromeDefaultFileHandlerState(
          base::UTF8ToWide(file_extension)));
}

std::string GetDirectLaunchUrlScheme() {
  return install_static::GetDirectLaunchUrlScheme();
}

namespace internal {

DefaultWebClientSetPermission GetPlatformSpecificDefaultWebClientSetPermission(
    WebClientSetMethod method) {
  if (!install_static::SupportsSetAsDefaultBrowser()) {
    return SET_DEFAULT_NOT_ALLOWED;
  }
  // Setting the default web client generally requires user interaction.
  return SET_DEFAULT_INTERACTIVE;
}

}  // namespace internal

namespace win {

BASE_FEATURE(kMigrateTaskbarShortcutLocation,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(base::TimeDelta,
                   kTaskbarShortcutMigrationInterval,
                   &kMigrateTaskbarShortcutLocation,
                   "migration_interval",
                   base::Days(30));

BASE_FEATURE(kOpenSystemSettingsWatchUrlAssociations,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(base::TimeDelta,
                   kOpenSystemSettingsQuietPeriod,
                   &kOpenSystemSettingsWatchUrlAssociations,
                   base::Milliseconds(400));

LocalOnlyAppProtocolState ClassifyLocalOnlyAppProtocolQueryResult(
    HRESULT result) {
  if (result == S_OK) {
    return LocalOnlyAppProtocolState::kLocalOnly;
  }
  // Windows returns S_OK when the marker exists and ERROR_NO_ASSOCIATION when
  // the registration or marker is absent.
  if (result == HRESULT_FROM_WIN32(ERROR_NO_ASSOCIATION)) {
    return LocalOnlyAppProtocolState::kNotLocalOnly;
  }
  return LocalOnlyAppProtocolState::kUnknown;
}

// Fails open so that a transient shell problem cannot break legitimate
// protocol launches.
LocalOnlyAppProtocolState GetLocalOnlyAppProtocolState(
    std::string_view scheme) {
  base::win::AssertComApartmentType(base::win::ComApartmentType::STA);
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);

  if (scheme.empty() || !base::IsStringASCII(scheme) || scheme.ends_with(':')) {
    return LocalOnlyAppProtocolState::kUnknown;
  }

  Microsoft::WRL::ComPtr<IQueryAssociations> query_associations;
  if (FAILED(::AssocCreate(CLSID_QueryAssociations,
                           IID_PPV_ARGS(&query_associations)))) {
    return LocalOnlyAppProtocolState::kUnknown;
  }

  const std::wstring wide_scheme = base::ASCIIToWide(scheme);
  if (FAILED(query_associations->Init(ASSOCF_IS_PROTOCOL, wide_scheme.c_str(),
                                      /*hkProgid=*/nullptr,
                                      /*hwnd=*/nullptr))) {
    return LocalOnlyAppProtocolState::kUnknown;
  }

  // Only the presence of the value matters, so no output buffer is requested:
  // an empty string and any DWORD both mean the scheme is local-only.
  // S_FALSE is also considered successful by SUCCEEDED(), but means the value
  // is absent on some implementations. Only S_OK proves the marker exists.
  const HRESULT result = query_associations->GetData(
      ASSOCF_NONE, ASSOCDATA_VALUE, L"LocalOnly", /*pvOut=*/nullptr,
      /*pcbOut=*/nullptr);
  return ClassifyLocalOnlyAppProtocolQueryResult(result);
}

void SetAsDefaultBrowserUsingSystemSettings(
    base::OnceClosure on_finished_callback) {
  base::FilePath chrome_exe;
  if (!base::PathService::Get(base::FILE_EXE, &chrome_exe)) {
    NOTREACHED() << "Error getting app exe path";
  }

  // The helper manages its own lifetime.
  static constexpr std::wstring_view kSchemes[] = {L"http", L"https"};
  OpenSystemSettingsHelper::Begin(kSchemes, std::move(on_finished_callback));

  ShellUtil::ShowMakeChromeDefaultSystemUI(chrome_exe);
}

void SetAsDefaultClientForSchemeUsingSystemSettings(
    const std::string& scheme,
    base::OnceClosure on_finished_callback) {
  base::FilePath chrome_exe;
  if (!base::PathService::Get(base::FILE_EXE, &chrome_exe)) {
    NOTREACHED() << "Error getting app exe path";
  }

  // The helper manages its own lifetime.
  const std::wstring wscheme(base::UTF8ToWide(scheme));
  OpenSystemSettingsHelper::Begin({wscheme}, std::move(on_finished_callback));

  ShellUtil::ShowMakeChromeDefaultProtocolClientSystemUI(chrome_exe, wscheme);
}

void BeginSystemSettingsMonitorForTesting(
    base::span<const std::wstring_view> schemes,
    base::OnceClosure on_finished_callback,
    SystemSettingsSchemeProgIdCallback prog_id_callback,
    SystemSettingsRegistryWatchCallback watch_callback) {
  OpenSystemSettingsHelper::Begin(schemes, std::move(on_finished_callback),
                                  std::move(prog_id_callback),
                                  std::move(watch_callback));
}

void ResetSystemSettingsMonitorForTesting() {
  OpenSystemSettingsHelper::Reset();
}

std::wstring GetAppUserModelIdForApp(const std::wstring& app_name,
                                     const base::FilePath& profile_path) {
  return GetAppUserModelIdImpl(install_static::GetBaseAppId(), app_name,
                               profile_path);
}

std::wstring GetAppUserModelIdForBrowser(const base::FilePath& profile_path) {
  return GetAppUserModelIdImpl(
      std::wstring(),
      ShellUtil::GetBrowserModelId(InstallUtil::IsPerUserInstall()),
      profile_path);
}

void UnpinShortcuts(const std::vector<base::FilePath>& shortcuts,
                    base::OnceClosure completion_callback) {
  UnpinShortcutsHelper::DoUnpin(shortcuts, std::move(completion_callback));
}

void CreateOrUpdateShortcuts(
    const std::vector<base::FilePath>& shortcuts,
    const std::vector<base::win::ShortcutProperties>& properties,
    base::win::ShortcutOperation operation,
    win::CreateOrUpdateShortcutsResultCallback callback) {
  CreateOrUpdateShortcutsHelper::DoCreateOrUpdateShortcuts(
      shortcuts, properties, operation, std::move(callback));
}

void MigrateTaskbarPins(base::OnceClosure completion_callback) {
  // This needs to happen (e.g. so that the appid is fixed and the
  // run-time Chrome icon is merged with the taskbar shortcut), but it is not an
  // urgent task.
  // MigrateTaskbarPinsCallback just calls MigrateShortcutsInPathInternal
  // several times with different parameters.  Each call may or may not load
  // DLL's. Since the callback may take the loader lock several times, and this
  // is the bulk of the callback's work, run the whole thing on a foreground
  // thread.
  //
  // BEST_EFFORT means it will be scheduled after higher-priority tasks, but
  // MUST_USE_FOREGROUND means that when it is scheduled it will run in the
  // foregound.
  // SKIP_ON_SHUTDOWN means the task won't start after shutdown has started.
  base::ThreadPool::CreateCOMSTATaskRunner(
      {base::MayBlock(), base::TaskPriority::BEST_EFFORT,
       base::ThreadPolicy::MUST_USE_FOREGROUND,
       base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN})
      ->PostTaskAndReply(
          FROM_HERE, base::BindOnce([]() {
            base::FilePath taskbar_path;
            base::FilePath implicit_apps_path;
            base::FilePath start_menu_path;
            base::PathService::Get(base::DIR_TASKBAR_PINS, &taskbar_path);
            base::PathService::Get(base::DIR_IMPLICIT_APP_SHORTCUTS,
                                   &implicit_apps_path);
            if (base::FeatureList::IsEnabled(kMigrateTaskbarShortcutLocation)) {
              base::PathService::Get(base::DIR_START_MENU, &start_menu_path);
            }
            MigrateTaskbarPinsCallback(taskbar_path, implicit_apps_path,
                                       start_menu_path);
          }),
          std::move(completion_callback));
}

void MigrateTaskbarPinsCallback(const base::FilePath& taskbar_path,
                                const base::FilePath& implicit_apps_path,
                                const base::FilePath& start_menu_path) {
  // Get full path of chrome.
  base::FilePath chrome_exe;
  if (!base::PathService::Get(base::FILE_EXE, &chrome_exe))
    return;
  base::FilePath chrome_proxy_path(shortcuts::GetChromeProxyPath());

  int shortcuts_migrated = 0;
  if (!taskbar_path.empty()) {
    shortcuts_migrated += MigrateChromeAndChromeProxyShortcuts(
        chrome_exe, chrome_proxy_path, taskbar_path);
  }
  if (!implicit_apps_path.empty()) {
    base::FileEnumerator directory_enum(implicit_apps_path, /*recursive=*/false,
                                        base::FileEnumerator::DIRECTORIES);
    for (base::FilePath implicit_app_sub_directory = directory_enum.Next();
         !implicit_app_sub_directory.empty();
         implicit_app_sub_directory = directory_enum.Next()) {
      shortcuts_migrated += MigrateChromeAndChromeProxyShortcuts(
          chrome_exe, chrome_proxy_path, implicit_app_sub_directory);
    }
  }
  if (!start_menu_path.empty() &&
      base::FeatureList::IsEnabled(kMigrateTaskbarShortcutLocation)) {
    shortcuts_migrated += MigrateShortcutsInPath(
        chrome_exe, start_menu_path,
        switches::kSourceShortcutLocationStartMenu,
        /*only_profile_shortcuts=*/true);
  }
  base::UmaHistogramCounts100("Windows.TaskbarShortcutMigrationCount",
                              shortcuts_migrated);
}

void GetIsPinnedToTaskbarState(IsPinnedToTaskbarCallback result_callback) {
  IsPinnedToTaskbarHelper::GetState(std::move(result_callback));
}

IsPinnedToTaskbarResult GetIsPinnedToTaskbar3State() {
  base::win::AssertComApartmentType(base::win::ComApartmentType::STA);

  const base::FilePath chrome_exe =
      base::PathService::CheckedGet(base::FILE_EXE);

  bool had_com_error = false;
  base::FilePath taskbar_path;
  const bool got_taskbar =
      base::PathService::Get(base::DIR_TASKBAR_PINS, &taskbar_path) &&
      !taskbar_path.empty();
  if (got_taskbar &&
      CheckShortcutDirectoryForPin(taskbar_path, chrome_exe, had_com_error)) {
    return IsPinnedToTaskbarResult::kPinned;
  }

  base::FilePath implicit_apps_path;
  const bool got_implicit =
      base::PathService::Get(base::DIR_IMPLICIT_APP_SHORTCUTS,
                             &implicit_apps_path) &&
      !implicit_apps_path.empty();
  if (got_implicit && CheckImplicitAppShortcutsForPin(
                          implicit_apps_path, chrome_exe, had_com_error)) {
    return IsPinnedToTaskbarResult::kPinned;
  }

  if ((!got_taskbar && !got_implicit) || had_com_error) {
    return IsPinnedToTaskbarResult::kFailure;
  }

  return IsPinnedToTaskbarResult::kNotPinned;
}

int MigrateShortcutsInPathInternal(const base::FilePath& chrome_exe,
                                   const base::FilePath& path) {
  return MigrateShortcutsInPath(chrome_exe, path,
                                switches::kSourceShortcutLocationTaskbar,
                                /*only_profile_shortcuts=*/false);
}

}  // namespace win

}  // namespace shell_integration
