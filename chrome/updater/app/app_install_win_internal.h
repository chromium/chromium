// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_UPDATER_APP_APP_INSTALL_WIN_INTERNAL_H_
#define CHROME_UPDATER_APP_APP_INSTALL_WIN_INTERNAL_H_

#include <optional>
#include <string>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/sequence_checker.h"
#include "base/types/optional_ref.h"
#include "chrome/updater/app/app_install_progress.h"
#include "chrome/updater/update_service.h"

namespace base {
class Time;
class TimeDelta;
class Version;
}  // namespace base

namespace updater {

enum class UpdaterScope;

// Forwards `AppInstallProgress` calls to a target which can be replaced while
// an install is in progress. The most recent call is remembered and replayed
// to a new target, so that a UI which takes over mid-install, or after the
// install has completed, shows the current state instead of its initial state.
//
// All methods must be called on the sequence which created this object.
class AppInstallProgressForwarder : public AppInstallProgress {
 public:
  AppInstallProgressForwarder();
  AppInstallProgressForwarder(const AppInstallProgressForwarder&) = delete;
  AppInstallProgressForwarder& operator=(const AppInstallProgressForwarder&) =
      delete;
  ~AppInstallProgressForwarder() override;

  // Sets the target of the forwarded calls and replays the most recent call,
  // if any, to it. The target is not owned; it must outlive this object or be
  // replaced before it is destroyed. A null target drops the calls.
  void SetTarget(AppInstallProgress* target);

  // Overrides for AppInstallProgress.
  void OnCheckingForUpdate() override;
  void OnUpdateAvailable(const std::string& app_id,
                         const std::u16string& app_name,
                         const base::Version& version) override;
  void OnWaitingToDownload(const std::string& app_id,
                           const std::u16string& app_name) override;
  void OnDownloading(const std::string& app_id,
                     const std::u16string& app_name,
                     std::optional<base::TimeDelta> time_remaining,
                     int pos) override;
  void OnWaitingRetryDownload(const std::string& app_id,
                              const std::u16string& app_name,
                              base::Time next_retry_time) override;
  void OnWaitingToInstall(const std::string& app_id,
                          const std::u16string& app_name) override;
  void OnInstalling(const std::string& app_id,
                    const std::u16string& app_name,
                    std::optional<base::TimeDelta> time_remaining,
                    int pos) override;
  void OnPause() override;
  void OnComplete(const ObserverCompletionInfo& observer_info) override;

 private:
  // Runs `call` on the current target, if any, and remembers it for replay.
  void Forward(base::RepeatingCallback<void(AppInstallProgress*)> call);

  SEQUENCE_CHECKER(sequence_checker_);
  raw_ptr<AppInstallProgress> target_ = nullptr;
  base::RepeatingCallback<void(AppInstallProgress*)> last_call_;
};

// Returns true if the registry shows `app_id` as installed for `scope`. Its
// `Clients` key must exist in either registry view. The version in the 32-bit
// view of that key must be newer than `kNullVersion`; if that version is
// missing or invalid, the version in the `ClientState` key must be.
[[nodiscard]] bool IsAppInstalled(UpdaterScope scope,
                                  const std::string& app_id);

// Returns the result of an install that ended in `update_state`, with text
// localized in `lang`. A no-update result reports
// `GOOPDATE_E_NO_UPDATE_RESPONSE` unless `is_app_installed`; other results
// ignore `is_app_installed`. If `update_state.state` is `kUpdateError` or
// `kNotStarted` and `update_state.error_code` is 0, the result reports
// `kErrorNoErrorCode`. A `kUpdateError` state with category `kUpdateCheck` and
// code `ProtocolError::OS_NOT_SUPPORTED` reports `GOOPDATE_E_OS_NOT_SUPPORTED`.
// A `kUpdateError` state with category `kService` and code
// `ServiceError::CANCELLED` sets the app's `is_canceled`, and the result's text
// says that the install was canceled. `update_state.state` must be `kUpdated`,
// `kNoUpdate`, `kUpdateError`, or `kNotStarted`.
[[nodiscard]] ObserverCompletionInfo HandleInstallResult(
    const UpdateService::UpdateState& update_state,
    bool is_app_installed,
    const std::wstring& lang);

// Returns the result of installing `app_id` on an OS that the app doesn't
// support, with text localized in `lang`. The result reports
// `GOOPDATE_E_OS_NOT_SUPPORTED`.
[[nodiscard]] ObserverCompletionInfo MakeOsNotSupportedCompletionInfo(
    const std::string& app_id,
    const std::wstring& lang);

// Returns the exit code of an install that completed with `info`:
// `kErrorNoObserverCompletionInfo` if `info` is empty, else `kErrorOk` if the
// install didn't fail, else `kErrorNoApps` if `info` has no apps, else the
// error code of the first app with the highest-priority completion code. If
// that app has no error code, returns `kErrorOk` if its `is_noupdate` is set,
// else `kErrorNoErrorCode`.
[[nodiscard]] int GetInstallExitCode(
    base::optional_ref<const ObserverCompletionInfo> info);

// Returns the state of an install of `app_id` that completed with `result`
// before the update service reported a final state. `initial_version` and
// `installed_version` are the app's versions before and after the install (an
// invalid version or `kNullVersion` means not installed). For `kSuccess`,
// returns `kUpdated` if `is_offline_install`, if the app wasn't installed and
// now is, or if its version increased, else `kUpdateError` with category
// `kUnknown` and error code 0. For `kUpdateCanceled`, returns `kUpdateError`
// with category `kService` and code `ServiceError::CANCELLED`. For other
// results, returns `kUpdateError` with `result` as the error code, and with
// category `kUpdateCheck` for `kUpdateCheckFailed`, `kInstall` for
// `kInstallFailed`, or else `kUnknown`.
[[nodiscard]] UpdateService::UpdateState MakeUpdateStateForResult(
    const std::string& app_id,
    UpdateService::Result result,
    bool is_offline_install,
    const base::Version& initial_version,
    const base::Version& installed_version);

}  // namespace updater

#endif  // CHROME_UPDATER_APP_APP_INSTALL_WIN_INTERNAL_H_
