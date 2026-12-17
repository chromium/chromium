// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/updater/app/app_install.h"

#include <ocidl.h>
#include <windows.h>

#include <olectl.h>
#include <shldisp.h>
#include <shlobj.h>
#include <stdint.h>
#include <winhttp.h>
#include <wrl/client.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check_op.h"
#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/json/json_string_value_serializer.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/notreached.h"
#include "base/sequence_checker.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/time.h"
#include "base/types/optional_ref.h"
#include "base/values.h"
#include "base/version.h"
#include "base/win/elevation_util.h"
#include "base/win/registry.h"
#include "base/win/scoped_com_initializer.h"
#include "base/win/scoped_gdi_object.h"
#include "base/win/win_util.h"
#include "chrome/updater/app/app_install_progress.h"
#include "chrome/updater/app/app_install_util_win.h"
#include "chrome/updater/app/app_install_win_internal.h"
#include "chrome/updater/branded_constants.h"
#include "chrome/updater/constants.h"
#include "chrome/updater/external_constants.h"
#include "chrome/updater/get_updater_scope.h"
#include "chrome/updater/installer.h"
#include "chrome/updater/registration_data.h"
#include "chrome/updater/service_proxy_factory.h"
#include "chrome/updater/update_service.h"
#include "chrome/updater/update_service_internal.h"
#include "chrome/updater/updater_branding.h"
#include "chrome/updater/updater_scope.h"
#include "chrome/updater/util/progress_sampler.h"
#include "chrome/updater/util/util.h"
#include "chrome/updater/util/win_util.h"
#include "chrome/updater/win/installer/exit_code.h"
#include "chrome/updater/win/installer_api.h"
#include "chrome/updater/win/manifest_util.h"
#include "chrome/updater/win/ui/l10n_util.h"
#include "chrome/updater/win/ui/message_loop.h"
#include "chrome/updater/win/ui/progress_wnd.h"
#include "chrome/updater/win/ui/resources/resources.grh"
#include "chrome/updater/win/ui/resources/updater_installer_strings.h"
#include "chrome/updater/win/ui/ui_util.h"
#include "chrome/updater/win/ui/webview2_progress_wnd.h"
#include "chrome/updater/win/win_constants.h"
#include "components/update_client/update_client_errors.h"
#include "third_party/abseil-cpp/absl/strings/str_format.h"
#include "url/gurl.h"

namespace updater {
namespace {

class InstallProgressSilentObserver : public AppInstallProgress {
 public:
  explicit InstallProgressSilentObserver(ui::OmahaWndEvents* events_sink);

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
  SEQUENCE_CHECKER(sequence_checker_);

  // Event sink must out-live this observer.
  raw_ptr<ui::OmahaWndEvents> events_sink_ = nullptr;
};

InstallProgressSilentObserver::InstallProgressSilentObserver(
    ui::OmahaWndEvents* events_sink)
    : events_sink_(events_sink) {
  CHECK(events_sink_);
}

void InstallProgressSilentObserver::OnCheckingForUpdate() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void InstallProgressSilentObserver::OnUpdateAvailable(
    const std::string& app_id,
    const std::u16string& app_name,
    const base::Version& version) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void InstallProgressSilentObserver::OnWaitingToDownload(
    const std::string& app_id,
    const std::u16string& app_name) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void InstallProgressSilentObserver::OnDownloading(
    const std::string& app_id,
    const std::u16string& app_name,
    std::optional<base::TimeDelta> time_remaining,
    int pos) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void InstallProgressSilentObserver::OnWaitingRetryDownload(
    const std::string& app_id,
    const std::u16string& app_name,
    base::Time next_retry_time) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void InstallProgressSilentObserver::OnWaitingToInstall(
    const std::string& app_id,
    const std::u16string& app_name) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void InstallProgressSilentObserver::OnInstalling(
    const std::string& app_id,
    const std::u16string& app_name,
    std::optional<base::TimeDelta> time_remaining,
    int pos) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void InstallProgressSilentObserver::OnPause() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void InstallProgressSilentObserver::OnComplete(
    const ObserverCompletionInfo& observer_info) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(events_sink_);
  VLOG(1) << __func__;

  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          kAlwaysLaunchCmdSwitch)) {
    auto scoped_com_initializer =
        std::make_unique<base::win::ScopedCOMInitializer>(
            base::win::ScopedCOMInitializer::kMTA);
    LaunchCmdLines(observer_info);
  }

  events_sink_->DoExit();
}

// Implements a simple inter-thread communication protocol based on Windows
// messages exchanged between the application installer and its UI.
//
// Since the installer code and the UI code execute on different sequences, the
// installer can't invoke directly functions exposed by the UI.
class AppInstallProgressIPC : public AppInstallProgress {
 public:
  // Used as an inter-thread communication mechanism between the installer and
  // UI threads.
  static constexpr unsigned int WM_PROGRESS_WINDOW_IPC = WM_APP + 1;

  AppInstallProgressIPC(AppInstallProgress* observer, DWORD observer_thread_id)
      : observer_(observer), observer_thread_id_(observer_thread_id) {
    CHECK(observer);
  }

  AppInstallProgressIPC(const AppInstallProgressIPC&) = delete;
  AppInstallProgressIPC& operator=(const AppInstallProgressIPC&) = delete;

  // Called by the window proc when a specific application message is processed
  // by the progress window. This call always occurs in the context of the
  // thread which owns the window.
  void Invoke(WPARAM wparam, LPARAM lparam) {
    CHECK_EQ(observer_thread_id_, ::GetCurrentThreadId());
    CHECK_NE(lparam, 0);
    CHECK_EQ(wparam, WPARAM{0});
    std::unique_ptr<base::OnceClosure> callback_wrapper(
        reinterpret_cast<base::OnceClosure*>(lparam));
    std::move(*callback_wrapper).Run();
  }

  // Overrides for AppInstallProgress.
  void OnCheckingForUpdate() override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    CHECK(observer_);
    PostClosure(base::BindOnce(&AppInstallProgress::OnCheckingForUpdate,
                               base::Unretained(observer_)));
  }

  void OnUpdateAvailable(const std::string& app_id,
                         const std::u16string& app_name,
                         const base::Version& version) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    CHECK(observer_);
    PostClosure(base::BindOnce(&AppInstallProgress::OnUpdateAvailable,
                               base::Unretained(observer_), app_id, app_name,
                               version));
  }

  void OnWaitingToDownload(const std::string& app_id,
                           const std::u16string& app_name) override {}

  void OnDownloading(const std::string& app_id,
                     const std::u16string& app_name,
                     std::optional<base::TimeDelta> time_remaining,
                     int pos) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    CHECK(observer_);
    PostClosure(base::BindOnce(&AppInstallProgress::OnDownloading,
                               base::Unretained(observer_), app_id, app_name,
                               time_remaining, pos));
  }

  void OnWaitingRetryDownload(const std::string& app_id,
                              const std::u16string& app_name,
                              base::Time next_retry_time) override {}

  void OnWaitingToInstall(const std::string& app_id,
                          const std::u16string& app_name) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    CHECK(observer_);
    PostClosure(base::BindOnce(&AppInstallProgress::OnWaitingToInstall,
                               base::Unretained(observer_), app_id, app_name));
  }

  void OnInstalling(const std::string& app_id,
                    const std::u16string& app_name,
                    std::optional<base::TimeDelta> time_remaining,
                    int pos) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    CHECK(observer_);
    PostClosure(base::BindOnce(&AppInstallProgress::OnInstalling,
                               base::Unretained(observer_), app_id, app_name,
                               time_remaining, pos));
  }

  void OnPause() override {}

  void OnComplete(const ObserverCompletionInfo& observer_info) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    CHECK(observer_);
    PostClosure(base::BindOnce(&AppInstallProgress::OnComplete,
                               base::Unretained(observer_), observer_info));
  }

 private:
  void PostClosure(base::OnceClosure closure) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    std::unique_ptr<base::OnceClosure> closure_wrapper =
        std::make_unique<base::OnceClosure>(std::move(closure));
    ::PostThreadMessage(observer_thread_id_, WM_PROGRESS_WINDOW_IPC, 0,
                        reinterpret_cast<LPARAM>(closure_wrapper.release()));
  }

  SEQUENCE_CHECKER(sequence_checker_);

  // This member is not owned by this class.
  raw_ptr<AppInstallProgress> observer_ = nullptr;

  // The thread id of the thread which creates the `observer_`. The thread
  // must have a message queue to enable this IPC class to post messages to it.
  DWORD observer_thread_id_ = 0;
};

void SetUsageStats(UpdaterScope scope,
                   const std::string& app_id,
                   std::optional<bool> usage_stats) {
  if (!usage_stats) {
    return;
  }

  const LONG result =
      base::win::RegKey(
          UpdaterScopeToHKeyRoot(scope),
          base::StrCat({CLIENT_STATE_KEY, base::UTF8ToWide(app_id)}).c_str(),
          Wow6432(KEY_WRITE))
          .WriteValue(L"usagestats", usage_stats.value() ? 1 : 0);
  if (result != ERROR_SUCCESS) {
    VLOG(1) << "Error writing usage stats for " << app_id << ":" << result;
    return;
  }

  if (IsSystemInstall(scope)) {
    base::win::RegKey(
        UpdaterScopeToHKeyRoot(scope),
        base::StrCat({CLIENT_STATE_MEDIUM_KEY, base::UTF8ToWide(app_id)})
            .c_str(),
        Wow6432(KEY_WRITE))
        .DeleteValue(L"usagestats");
  }
}

// Returns true if `version` is valid and newer than `kNullVersion`.
bool IsInstalledVersion(const base::Version& version) {
  return version.IsValid() && version > base::Version(kNullVersion);
}

// Returns the installed version of `app_id` for `scope`, or an invalid version
// if the app isn't installed.
base::Version GetInstalledAppVersion(UpdaterScope scope,
                                     const std::string& app_id) {
  // An uninstaller deletes the `Clients` key, but may leave the `ClientState`
  // key until the updater unregisters the app.
  if (!AppClientsKeyExists(scope, app_id)) {
    return {};
  }
  if (const base::Version clients_version =
          LookupVersion(scope, app_id, /*version_path=*/{}, /*version_key=*/{},
                        /*default_value=*/{});
      clients_version.IsValid()) {
    return IsInstalledVersion(clients_version) ? clients_version
                                               : base::Version();
  }
  std::wstring pv;
  if (base::win::RegKey(UpdaterScopeToHKeyRoot(scope),
                        GetAppClientStateKey(app_id).c_str(), Wow6432(KEY_READ))
          .ReadValue(kRegValuePV, &pv) != ERROR_SUCCESS) {
    return {};
  }
  const base::Version version(base::WideToUTF8(pv));
  return IsInstalledVersion(version) ? version : base::Version();
}

// Implements installing a single application by invoking the code in
// |UpdateService|, listening to |UpdateService| and UI events, and
// driving the UI code by calling the functions exposed by
// |AppInstallProgress|. This class receives state changes for an install
// and it notifies the UI, which is an observer of this class.
//
// The UI code can't run in a thread where the message loop is an instance of
// |base::MessageLoop|. |base::MessageLoop| does not handle all the messages
// needed by the UI, since the UI uses custom |ui::MessageLoop| with filters
// for accelerators, dialog messages, TAB key, etc. Therefore, the UI code
// runs on its own thread. This thread owns all the UI objects, which must be
// created and destroyed on this thread. The rest of the code in this class
// runs on the updater main thread.
//
// This class controls the lifetime of the UI thread. Once the UI thread is
// created, it is going to run a message loop until the main thread initiates
// its teardown by posting a WM_QUIT message to it. This makes the UI message
// loop exit, and after that, the execution flow returns to the scheduler task,
// which has been running the UI message loop. Upon its completion, the task
// posts a reply to the main thread, which makes the main thread exit its run
// loop, and then the main thread returns to the destructor of this class,
// and destructs its class members.
class AppInstallControllerImpl : public AppInstallController,
                                 public ui::ProgressWndEvents,
                                 public ui::MessageFilter {
 public:
  explicit AppInstallControllerImpl(bool is_silent_install);
  AppInstallControllerImpl();

  AppInstallControllerImpl(const AppInstallControllerImpl&) = delete;
  AppInstallControllerImpl& operator=(const AppInstallControllerImpl&) = delete;

  // Override for AppInstallController.
  void Initialize() override;

  void InstallApp(const std::string& app_id,
                  const std::string& app_name,
                  base::OnceCallback<void(int)> callback) override;

  void InstallAppOffline(const std::string& app_id,
                         const std::string& app_name,
                         base::OnceCallback<void(int)> callback) override;
  void Exit(int exit_code) override;

  void set_update_service(
      scoped_refptr<UpdateService> update_service) override {
    update_service_ = update_service;
  }

 private:
  ~AppInstallControllerImpl() override;

  // Overrides for OmahaWndEvents. These functions are called on the UI thread.
  void DoClose() override {}
  void DoExit() override;

  // Overrides for CompleteWndEvents. This function is called on the UI thread.
  bool DoLaunchBrowser(const std::string& url) override;

  // Overrides for ProgressWndEvents. These functions are called on the UI
  // thread.
  bool DoRestartBrowser(bool restart_all_browsers,
                        const std::vector<GURL>& urls) override;
  bool DoReboot() override;
  void DoCancel() override;

  // Overrides for ui::MessageFilter.
  BOOL PreTranslateMessage(MSG* msg) override;

  // This function is called on a dedicated COM STA thread.
  void LoadLogo(const std::string& app_id, HWND progress_hwnd);

  // These functions are called on the UI thread.
  void InitializeUI();
  void RunUI();

  // Sets up `progress_wnd` as the UI of this install and initializes it.
  // Returns the result of initializing the window.
  template <typename ProgressWndType>
  HRESULT InitializeProgressWnd(ProgressWndType& progress_wnd);

  // Shows `progress_wnd` and makes it the target of the progress
  // notifications. Returns the window handle.
  template <typename ProgressWndType>
  HWND ShowProgressWnd(std::unique_ptr<ProgressWndType> progress_wnd);

  // Makes `observer` the UI of this install and the target of the progress
  // notifications.
  void SetObserver(std::unique_ptr<AppInstallProgress> observer);

  // Creates and shows the native progress window, and makes it the target of
  // the progress notifications. Returns the window handle. If the window can't
  // be created, the install proceeds silently, and null is returned.
  HWND ShowNativeProgressWnd(bool is_canceling = false);

  // Called when the WebView2 UI fails after it has been shown.
  // Falls back to the native UI.
  void OnWebViewUIFailed();

  // These functions are called on the main updater sequence.
  void OnUIClosed();
  void CancelInstall();
  void StartOnlineInstall(const RegistrationRequest& request);
  void RegisterAppForOfflineInstall(const RegistrationRequest& request,
                                    base::OnceCallback<void(int)> callback);
  // Sets up completion reporting and returns false if startup was canceled.
  bool PreInstallApp(const std::string& app_id,
                     const std::string& app_name,
                     base::OnceCallback<void(int)> callback);

  // Loads the app logo, if any, and sets it on `observer_hwnd_`.
  void PostLoadLogo();

  // Called after the native UI has replaced the WebView2 UI, with the handle
  // of the native progress window.
  void OnFallbackUIShown(HWND progress_hwnd);

  // Registers the app and installs it with the offline installer that
  // `install_info` describes. If the OS doesn't meet
  // `install_info.requirements`, fails the install with an "OS not supported"
  // message instead, and if `install_info` has no installer, fails it with an
  // install error. `install_info.install_data` is the install data from the
  // app args, if any, else the manifest's.
  void DoInstallAppOffline(OfflineInstallInfo install_info);
  void HandleOsNotSupported();

  // Fails the install because the offline install has no installer.
  void HandleInstallerNotFound();

  void InstallComplete(UpdateService::Result result);

  // Returns the thread id of the thread which owns the progress window.
  DWORD GetUIThreadID() const;

  // Receives the state changes during handling of the Install function call.
  void StateChange(const UpdateService::UpdateState& update_state);

  SEQUENCE_CHECKER(sequence_checker_);

  // Provides an execution environment for the updater main sequence.
  scoped_refptr<base::SequencedTaskRunner> main_task_runner_;

  // Provides an execution environment for the UI code. Typically, it runs
  // a single task which is the UI run loop.
  scoped_refptr<base::SingleThreadTaskRunner> ui_task_runner_;

  // The application ID and the associated application name. The application
  // name is displayed by the UI and it must be localized.
  std::string app_id_;
  std::u16string app_name_;

  // The version of `app_id_` installed when the install started, or an invalid
  // version if the app wasn't installed.
  base::Version initial_version_;

  // True if the install runs the installer from an offline manifest.
  bool is_offline_install_ = false;

  // Accessed on the main sequence. A request can arrive before install RPCs.
  bool cancel_requested_ = false;
  bool install_started_ = false;

  // The out-of-process service used for making RPC calls to install the app.
  scoped_refptr<UpdateService> update_service_;

  // The message loop associated with the UI.
  std::unique_ptr<ui::MessageLoop> ui_message_loop_;

  // Receives the progress notifications from `install_progress_observer_ipc_`
  // on the UI thread and forwards them to `observer_`. Its address is stable
  // for the lifetime of the UI thread, so the UI can be replaced without
  // touching the IPC adapter. Owned by the UI thread.
  std::unique_ptr<AppInstallProgressForwarder> progress_forwarder_;

  // The UI. Owned by the UI thread: created, replaced, and destroyed there.
  std::unique_ptr<AppInstallProgress> observer_;

  // The WebView2 UI replaced by the native UI after a failure. Replacement
  // runs from its window message handler, so keep it alive until the UI
  // thread tears down.
  std::unique_ptr<AppInstallProgress> superseded_observer_;

  // The window handle of the UI, used by the main updater sequence to set the
  // app logo. Written on the UI thread only before `Initialize()` returns.
  // Later updates come through `OnFallbackUIShown` on the main sequence.
  HWND observer_hwnd_ = nullptr;
  DWORD ui_thread_id_ = 0u;

  // The adapter for the inter-thread calls between the updater main thread
  // and the UI thread.
  std::unique_ptr<AppInstallProgressIPC> install_progress_observer_ipc_;

  // Contains the result of installing the application. This is populated by the
  // state change callback or the completion callback, if the former callback
  // was not posted.
  std::optional<ObserverCompletionInfo> observer_completion_info_;

  // Called when InstallApp is done.
  base::OnceCallback<void(int)> callback_;

  const bool is_silent_install_ = false;

  ProgressSampler download_progress_sampler_;
  ProgressSampler install_progress_sampler_;
};

AppInstallControllerImpl::AppInstallControllerImpl(bool is_silent_install)
    : main_task_runner_(base::SequencedTaskRunner::GetCurrentDefault()),
      ui_task_runner_(base::ThreadPool::CreateSingleThreadTaskRunner(
          {base::TaskPriority::USER_BLOCKING,
           base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN},
          base::SingleThreadTaskRunnerThreadMode::DEDICATED)),
      is_silent_install_(is_silent_install),
      download_progress_sampler_(base::Seconds(5), base::Seconds(1)),
      install_progress_sampler_(base::Seconds(5), base::Seconds(1)) {}
AppInstallControllerImpl::~AppInstallControllerImpl() = default;

void AppInstallControllerImpl::Initialize() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  base::WaitableEvent ui_initialized_event;
  ui_task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](scoped_refptr<AppInstallControllerImpl> self,
             base::WaitableEvent& event) {
            self->InitializeUI();
            event.Signal();
          },
          base::WrapRefCounted(this), std::ref(ui_initialized_event)));

  ui_initialized_event.Wait();

  // The UI thread runs the observer, through the forwarder.
  install_progress_observer_ipc_ = std::make_unique<AppInstallProgressIPC>(
      progress_forwarder_.get(), ui_thread_id_);

  // At this point, the UI has been initialized, which means the UI
  // can be used from now on as an observer of the application
  // install. The task below runs the UI message loop for the UI until
  // it exits when a WM_QUIT message has been posted to it.
  ui_task_runner_->PostTask(
      FROM_HERE, base::BindOnce(&AppInstallControllerImpl::RunUI, this));
}

void AppInstallControllerImpl::InstallApp(
    const std::string& app_id,
    const std::string& app_name,
    base::OnceCallback<void(int)> callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (!PreInstallApp(app_id, app_name, std::move(callback))) {
    return;
  }

  RegistrationRequest request;
  request.app_id = app_id_;
  request.version = kNullVersion;
  std::optional<tagging::AppArgs> app_args = GetAppArgs(app_id_);
  std::optional<tagging::TagArgs> tag_args = GetTagArgs().tag_args;
  if (app_args) {
    request.ap = app_args->ap;
  }
  if (tag_args) {
    request.brand_code = tag_args->brand_code;
    request.install_id = tag_args->installation_id;

    if (!tag_args->referral_id.empty()) {
      // For backwards compatibility, record the referral id in ClientState,
      // since some applications read it from there.
      SetRegistryKey(UpdaterScopeToHKeyRoot(GetUpdaterScope()),
                     GetAppClientStateKey(base::UTF8ToWide(app_id_)),
                     kRegValueReferralId,
                     base::UTF8ToWide(tag_args->referral_id));
    }
  }

  base::ThreadPool::PostTaskAndReply(
      FROM_HERE,
      base::BindOnce(&SetUsageStats, GetUpdaterScope(), app_id_,
                     tag_args ? tag_args->usage_stats_enable : std::nullopt),
      base::BindOnce(&AppInstallControllerImpl::StartOnlineInstall, this,
                     std::move(request)));
}

void AppInstallControllerImpl::StartOnlineInstall(
    const RegistrationRequest& request) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (cancel_requested_) {
    InstallComplete(UpdateService::Result::kUpdateCanceled);
    return;
  }

  install_started_ = true;
  update_service_->Install(
      request, GetDecodedInstallDataFromAppArgs(app_id_),
      GetInstallDataIndexFromAppArgs(app_id_),
      UpdateService::Priority::kForeground, GetTagLanguage(),
      base::BindRepeating(&AppInstallControllerImpl::StateChange, this),
      base::BindOnce(&AppInstallControllerImpl::InstallComplete, this));
}

bool AppInstallControllerImpl::PreInstallApp(
    const std::string& app_id,
    const std::string& app_name,
    base::OnceCallback<void(int)> callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  app_id_ = app_id;
  app_name_ = base::UTF8ToUTF16(app_name);
  callback_ = std::move(callback);
  initial_version_ = GetInstalledAppVersion(GetUpdaterScope(), app_id_);

  if (cancel_requested_) {
    InstallComplete(UpdateService::Result::kUpdateCanceled);
    return false;
  }

  PostLoadLogo();
  return true;
}

void AppInstallControllerImpl::PostLoadLogo() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // The app logo is expected to be hosted at `{AppLogoURL}{url escaped
  // app_id_}.bmp`. If `{url escaped app_id_}.bmp` exists, a logo is shown in
  // the updater UI for that app install.
  //
  // For example, if `app_id_` is `{8A69D345-D564-463C-AFF1-A69D9E530F96}`,
  // the `{url escaped app_id_}.bmp` is
  // `%7b8A69D345-D564-463C-AFF1-A69D9E530F96%7d.bmp`.
  //
  // `AppLogoURL` is specified in external constants.
  base::ThreadPool::CreateCOMSTATaskRunner({base::MayBlock()})
      ->PostTask(FROM_HERE, base::BindOnce(&AppInstallControllerImpl::LoadLogo,
                                           this, app_id_, observer_hwnd_));
}

void AppInstallControllerImpl::OnFallbackUIShown(HWND progress_hwnd) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  observer_hwnd_ = progress_hwnd;

  // If the install has already started, the logo was loaded for the WebView2
  // window, which is gone. Load it again for the native window, if there is
  // one. Otherwise, `PreInstallApp` loads it for the native window when the
  // install starts.
  if (!cancel_requested_ && !app_id_.empty() && progress_hwnd) {
    PostLoadLogo();
  }
}

void AppInstallControllerImpl::InstallAppOffline(
    const std::string& app_id,
    const std::string& app_name,
    base::OnceCallback<void(int)> callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  is_offline_install_ = true;
  if (!PreInstallApp(app_id, app_name, std::move(callback))) {
    return;
  }

  // An offline install runs the installer as soon as the manifest is read and
  // cannot be cancelled, so the UI enters the installing state right away.
  install_progress_observer_ipc_->OnInstalling(app_id_, app_name_, std::nullopt,
                                               0);

  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock()},
      base::BindOnce(
          [](const std::string& app_id) {
            OfflineInstallInfo install_info = ReadOfflineInstallInfo(
                base::CommandLine::ForCurrentProcess()->GetSwitchValueNative(
                    kOfflineDirSwitch),
                app_id, GetInstallDataIndexFromAppArgs(app_id));

            // Install data in the app args overrides the manifest's.
            std::string client_install_data =
                GetDecodedInstallDataFromAppArgs(app_id);
            if (!client_install_data.empty()) {
              install_info.install_data = std::move(client_install_data);
            }
            return install_info;
          },
          app_id_),
      base::BindOnce(&AppInstallControllerImpl::DoInstallAppOffline,
                     base::WrapRefCounted(this)));
}

void AppInstallControllerImpl::DoInstallAppOffline(
    OfflineInstallInfo install_info) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (cancel_requested_) {
    InstallComplete(UpdateService::Result::kUpdateCanceled);
    return;
  }

  if (!IsOsSupported(install_info.requirements)) {
    HandleOsNotSupported();
    return;
  }

  if (install_info.installer_path.empty()) {
    HandleInstallerNotFound();
    return;
  }

  base::DictValue install_settings_dict;
  install_settings_dict.Set(kInstallerVersion, install_info.installer_version);

  const base::CommandLine cmd_line(*base::CommandLine::ForCurrentProcess());
  install_settings_dict.Set(kEnterpriseSwitch,
                            cmd_line.HasSwitch(kEnterpriseSwitch));
  install_settings_dict.Set(kSessionIdSwitch,
                            cmd_line.GetSwitchValueUTF8(kSessionIdSwitch));
  install_settings_dict.Set(kInstallSourceSwitch,
                            cmd_line.GetSwitchValueUTF8(kInstallSourceSwitch));

  std::string install_settings;
  if (!JSONStringValueSerializer(&install_settings)
           .Serialize(install_settings_dict)) {
    VLOG(1) << "Failed to serialize install settings.";
  }

  RegistrationRequest request;
  request.app_id = app_id_;
  const base::Version installed_version =
      LookupVersion(GetUpdaterScope(), app_id_, {}, {}, {});
  request.version = installed_version.IsValid() ? installed_version.GetString()
                                                : kNullVersion;

  std::optional<tagging::AppArgs> app_args = GetAppArgs(app_id_);
  if (app_args) {
    request.ap = app_args->ap;
  }
  std::optional<tagging::TagArgs> tag_args = GetTagArgs().tag_args;
  if (tag_args) {
    request.brand_code = tag_args->brand_code;
    request.install_id = tag_args->installation_id;

    if (!tag_args->referral_id.empty()) {
      // For backwards compatibility, record the referral id in ClientState,
      // since some applications read it from there.
      SetRegistryKey(UpdaterScopeToHKeyRoot(GetUpdaterScope()),
                     GetAppClientStateKey(base::UTF8ToWide(app_id_)),
                     kRegValueReferralId,
                     base::UTF8ToWide(tag_args->referral_id));
    }
  }

  VLOG(1) << __func__ << ": " << install_info.installer_path << ": "
          << install_info.install_args << ": " << install_info.install_data;

  base::ThreadPool::PostTaskAndReply(
      FROM_HERE,
      base::BindOnce(&SetUsageStats, GetUpdaterScope(), app_id_,
                     tag_args ? tag_args->usage_stats_enable : std::nullopt),
      base::BindOnce(
          &AppInstallControllerImpl::RegisterAppForOfflineInstall, this,
          std::move(request),
          base::BindOnce(
              [](scoped_refptr<AppInstallControllerImpl> self,
                 const base::FilePath& installer_path,
                 const std::string& install_args,
                 const std::string& install_data,
                 const std::string& install_settings,
                 const std::string& language, int result) {
                if (self->cancel_requested_) {
                  self->InstallComplete(UpdateService::Result::kUpdateCanceled);
                  return;
                }
                if (result != kRegistrationSuccess) {
                  VLOG(1) << "Registration failed: " << result;
                  self->InstallComplete(UpdateService::Result::kServiceFailed);
                  return;
                }
                self->install_started_ = true;
                self->update_service_->RunInstaller(
                    self->app_id_, installer_path, install_args, install_data,
                    install_settings, language,
                    base::BindRepeating(&AppInstallControllerImpl::StateChange,
                                        self),
                    base::BindOnce(&AppInstallControllerImpl::InstallComplete,
                                   self));
              },
              base::WrapRefCounted(this),
              std::move(install_info.installer_path),
              std::move(install_info.install_args),
              std::move(install_info.install_data), std::move(install_settings),
              GetTagLanguage())));
}

void AppInstallControllerImpl::RegisterAppForOfflineInstall(
    const RegistrationRequest& request,
    base::OnceCallback<void(int)> callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (cancel_requested_) {
    InstallComplete(UpdateService::Result::kUpdateCanceled);
    return;
  }
  update_service_->RegisterApp(request, std::move(callback));
}

void AppInstallControllerImpl::HandleOsNotSupported() {
  observer_completion_info_ = MakeOsNotSupportedCompletionInfo(
      app_id_, base::UTF8ToWide(GetTagLanguage()));
  InstallComplete(UpdateService::Result::kInstallFailed);
}

void AppInstallControllerImpl::HandleInstallerNotFound() {
  VLOG(1) << "No offline installer for " << app_id_;
  UpdateService::UpdateState update_state;
  update_state.app_id = app_id_;
  update_state.state = UpdateService::UpdateState::State::kUpdateError;
  update_state.error_category = UpdateService::ErrorCategory::kInstall;
  // These are the codes that the updater reports when an update response
  // doesn't name an installer.
  update_state.error_code = GOOPDATEINSTALL_E_FILENAME_INVALID;
  update_state.extra_code1 = kErrorMissingInstallParams;
  observer_completion_info_ =
      HandleInstallResult(update_state, /*is_app_installed=*/false,
                          base::UTF8ToWide(GetTagLanguage()));
  InstallComplete(UpdateService::Result::kInstallFailed);
}

void AppInstallControllerImpl::InstallComplete(UpdateService::Result result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  VLOG(1) << __func__;

  // Make a best-effort result if none is available because no final state
  // arrived. This happens if the execution path returns early, before it
  // reaches the state machine of the component in `update_client`, or if the
  // final state was lost over RPC.
  if (!observer_completion_info_.has_value()) {
    observer_completion_info_ = HandleInstallResult(
        MakeUpdateStateForResult(
            app_id_, result, is_offline_install_, initial_version_,
            GetInstalledAppVersion(GetUpdaterScope(), app_id_)),
        /*is_app_installed=*/false, base::UTF8ToWide(GetTagLanguage()));
  }
  update_service_ = nullptr;
  CHECK(observer_completion_info_.has_value());
  install_progress_observer_ipc_->OnComplete(observer_completion_info_.value());
}

void AppInstallControllerImpl::Exit(int exit_code) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  VLOG(1) << __func__;

  update_service_ = nullptr;

  if (exit_code == kErrorOk) {
    install_progress_observer_ipc_->OnComplete({});
    return;
  }

  UpdateService::UpdateState update_state;
  update_state.state = UpdateService::UpdateState::State::kNotStarted;
  update_state.error_code = exit_code;
  install_progress_observer_ipc_->OnComplete(
      HandleInstallResult(update_state, /*is_app_installed=*/false,
                          base::UTF8ToWide(GetTagLanguage())));
}
void AppInstallControllerImpl::StateChange(
    const UpdateService::UpdateState& update_state) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  CHECK_EQ(app_id_, update_state.app_id);

  switch (update_state.state) {
    case UpdateService::UpdateState::State::kCheckingForUpdates:
      install_progress_observer_ipc_->OnCheckingForUpdate();
      break;

    case UpdateService::UpdateState::State::kUpdateAvailable:
      install_progress_observer_ipc_->OnUpdateAvailable(
          app_id_, app_name_, base::Version(update_state.next_version));
      break;

    case UpdateService::UpdateState::State::kDownloading: {
      const auto pos = GetDownloadProgress(update_state.downloaded_bytes,
                                           update_state.total_bytes);
      if (pos < 100) {
        if (pos >= 0) {
          download_progress_sampler_.AddSample(update_state.downloaded_bytes);
        }
        install_progress_observer_ipc_->OnDownloading(
            app_id_, app_name_,
            download_progress_sampler_.GetRemainingTime(
                update_state.total_bytes),
            pos >= 0 ? pos : 0);
      } else {
        install_progress_observer_ipc_->OnDownloading(app_id_, app_name_,
                                                      base::Seconds(0), pos);
        install_progress_observer_ipc_->OnWaitingToInstall(app_id_, app_name_);
      }
      break;
    }

    case UpdateService::UpdateState::State::kDecompressing:
    case UpdateService::UpdateState::State::kPatching:
      // TODO(crbug.com/439625645): Treat decompression / patching differently
      // from installation.
      install_progress_observer_ipc_->OnInstalling(
          app_id_, app_name_, install_progress_sampler_.GetRemainingTime(100),
          0);
      break;

    case UpdateService::UpdateState::State::kInstalling: {
      const int pos = update_state.install_progress;  // [0..100]
      if (pos >= 0) {
        install_progress_sampler_.AddSample(pos);
      }
      install_progress_observer_ipc_->OnInstalling(
          app_id_, app_name_, install_progress_sampler_.GetRemainingTime(100),
          pos >= 0 ? pos : 0);
      break;
    }

    case UpdateService::UpdateState::State::kUpdated:
    case UpdateService::UpdateState::State::kNoUpdate:
    case UpdateService::UpdateState::State::kUpdateError: {
      // Only a no-update result depends on whether the app is installed. Check
      // it when the install ends, since another client may have installed the
      // app meanwhile.
      const bool is_app_installed =
          update_state.state == UpdateService::UpdateState::State::kNoUpdate &&
          IsAppInstalled(GetUpdaterScope(), app_id_);
      observer_completion_info_ = HandleInstallResult(
          update_state, is_app_installed, base::UTF8ToWide(GetTagLanguage()));
      break;
    }

    case UpdateService::UpdateState::State::kUnknown:
    case UpdateService::UpdateState::State::kNotStarted:
      break;
  }
}

// Loads the logos in BMP format if they exist for the provided `app_id`, and
// sets the resultant images onto the app bitmap for the progress window.
// It attempts to load both theme-specific square logos (`{app_id}_light.bmp`
// and `{app_id}_dark.bmp`).
// Fallback priority:
// 1. Active theme logo first: Queries the active theme's logo first based on
//    `ui::IsDarkModeOn()` (`_dark.bmp` in dark mode, `_light.bmp` in light
//    mode).
// 2. Dual-themed logos: If the active theme's logo exists, queries the
//    alternate theme's logo and passes both to the UI window to support dynamic
//    theme switching.
// 3. Single-themed logo fallback: If the active theme's logo exists but the
//    alternate theme is missing, the active logo is used for both themes.
// 4. Unthemed legacy logo: If the active theme's logo is not found, the server
//    is assumed to not support themed logo pairs. Querying the alternate theme
//    is skipped to avoid an extra blocking 404 roundtrip, and the legacy
//    `{app_id}.bmp` logo is fetched directly as the fallback for all themes.
void AppInstallControllerImpl::LoadLogo(const std::string& app_id,
                                        HWND progress_hwnd) {
  const GURL raw_logo_base_url = CreateExternalConstants()->AppLogoURL();
  if (!raw_logo_base_url.is_valid()) {
    VLOG(1) << __func__ << "No valid app logo URL specified";
    return;
  }
  // `AppLogoURL` represents a directory and must end with a trailing slash
  // (e.g. "https://dl.google.com/.../icons/"). `GURL::Resolve` treats base
  // URLs without a trailing slash as filenames and will replace the final path
  // component instead of appending to it. We enforce the trailing slash here
  // defensively to guard against override configurations omitting it.
  GURL logo_base_url = raw_logo_base_url;
  if (!logo_base_url.path().empty() && !logo_base_url.path().ends_with('/')) {
    const std::string new_path = base::StrCat({logo_base_url.path(), "/"});
    GURL::Replacements replacements;
    replacements.SetPathStr(new_path);
    logo_base_url = logo_base_url.ReplaceComponents(replacements);
  }

  const std::string escaped_app_id = base::EscapeUrlEncodedData(app_id, false);
  const std::string lang = base::WideToUTF8(GetPreferredLanguage());

  auto get_logo_url = [&logo_base_url, &escaped_app_id,
                       &lang](const std::string& suffix) {
    const GURL resolved_url = logo_base_url.Resolve(
        absl::StrFormat("%s%s.bmp?lang=%s", escaped_app_id, suffix, lang));
    return resolved_url.is_valid() ? base::UTF8ToWide(resolved_url.spec())
                                   : std::wstring();
  };

  auto load_picture =
      [](const std::wstring& url) -> Microsoft::WRL::ComPtr<IPicture> {
    if (url.empty()) {
      return nullptr;
    }

    // `OleLoadPicturePath` expects a mutable `LPOLESTR`.
    std::wstring mutable_url = url;
    Microsoft::WRL::ComPtr<IPicture> picture;
    const HRESULT hr = ::OleLoadPicturePath(mutable_url.data(), nullptr, 0, 0,
                                            IID_PPV_ARGS(&picture));
    if (FAILED(hr)) {
      VLOG(1) << "::OleLoadPicturePath failed for logo: " << url << ": "
              << absl::StreamFormat("%#x", hr) << ": "
              << logging::SystemErrorCodeToString(hr);
      return nullptr;
    }
    return picture;
  };

  const bool is_dark_mode = ui::IsDarkModeOn();
  const std::string primary_suffix = is_dark_mode ? "_dark" : "_light";
  const std::string secondary_suffix = is_dark_mode ? "_light" : "_dark";

  // Query the active theme's logo first to prioritize the user's active theme.
  // If the active theme's logo is found, query the alternate theme's logo to
  // support dynamic theme switching. If the active theme's logo is not found,
  // assume the server lacks themed pairs, skip querying the alternate theme to
  // avoid an unnecessary blocking 404 network roundtrip, and fetch the legacy
  // unthemed fallback logo directly.
  Microsoft::WRL::ComPtr<IPicture> primary_picture =
      load_picture(get_logo_url(primary_suffix));
  Microsoft::WRL::ComPtr<IPicture> secondary_picture;
  Microsoft::WRL::ComPtr<IPicture> fallback_picture;

  if (primary_picture) {
    secondary_picture = load_picture(get_logo_url(secondary_suffix));
  } else {
    fallback_picture = load_picture(get_logo_url(""));
  }

  Microsoft::WRL::ComPtr<IPicture> light_picture =
      fallback_picture ? fallback_picture
                       : (is_dark_mode ? secondary_picture : primary_picture);
  Microsoft::WRL::ComPtr<IPicture> dark_picture =
      fallback_picture ? nullptr
                       : (is_dark_mode ? primary_picture : secondary_picture);

  auto create_standalone_bitmap =
      [](const Microsoft::WRL::ComPtr<IPicture>& picture)
      -> base::win::ScopedGDIObject<HBITMAP> {
    if (!picture) {
      return {};
    }
    OLE_HANDLE ole_handle = 0;
    const HRESULT hr = picture->get_Handle(&ole_handle);
    if (FAILED(hr)) {
      VLOG(1) << "picture->get_Handle failed: " << absl::StreamFormat("%#x", hr)
              << ": " << logging::SystemErrorCodeToString(hr);
      return {};
    }
    // Explicitly cast through `LONG` and `intptr_t` to guarantee correct
    // sign-extension for 64-bit GDI handles on Win64 regardless of whether the
    // SDK toolchain defines `OLE_HANDLE` as signed (`LONG`) or unsigned
    // (`UINT`).
    const HBITMAP bitmap = reinterpret_cast<HBITMAP>(
        static_cast<intptr_t>(static_cast<LONG>(ole_handle)));
    base::win::ScopedGDIObject<HBITMAP> standalone_bitmap(
        reinterpret_cast<HBITMAP>(::CopyImage(bitmap, IMAGE_BITMAP, 0, 0, 0)));
    if (!standalone_bitmap.is_valid()) {
      VLOG(1) << "::CopyImage failed";
      return {};
    }
    return standalone_bitmap;
  };

  base::win::ScopedGDIObject<HBITMAP> light_bitmap =
      create_standalone_bitmap(light_picture);
  base::win::ScopedGDIObject<HBITMAP> dark_bitmap =
      create_standalone_bitmap(dark_picture);

  if (!light_bitmap.is_valid() && !dark_bitmap.is_valid()) {
    VLOG(1) << __func__ << "No valid app logo bitmaps could be loaded";
    return;
  }

  // Transfer ownership of the bitmap handles to the UI thread via `WPARAM`
  // (light logo) and `LPARAM` (dark logo).
  // The UI window takes ownership upon receiving WM_SET_APP_LOGO; if posting
  // fails, clean up immediately. If `progress_hwnd` is destroyed before the
  // posted message is dispatched (e.g. installer is cancelled), the message
  // is purged from the queue and the handles are reclaimed upon process exit.
  const HBITMAP light_bitmap_handle = light_bitmap.release();
  const HBITMAP dark_bitmap_handle = dark_bitmap.release();
  if (!::PostMessage(progress_hwnd, ui::WM_SET_APP_LOGO,
                     reinterpret_cast<WPARAM>(light_bitmap_handle),
                     reinterpret_cast<LPARAM>(dark_bitmap_handle))) {
    VLOG(1) << __func__ << "::PostMessage WM_SET_APP_LOGO failed";
    if (light_bitmap_handle) {
      ::DeleteObject(light_bitmap_handle);
    }
    if (dark_bitmap_handle) {
      ::DeleteObject(dark_bitmap_handle);
    }
  }
}

// Creates the install progress observer. The observer has thread affinity. It
// must be created, process its messages, and be destroyed on the same thread.
void AppInstallControllerImpl::InitializeUI() {
  CHECK(ui_task_runner_->RunsTasksInCurrentSequence());

  base::ScopedDisallowBlocking no_blocking_allowed_on_ui_thread;

  ui_message_loop_ = std::make_unique<ui::MessageLoop>();
  ui_message_loop_->AddMessageFilter(this);
  ui_thread_id_ = ::GetCurrentThreadId();
  progress_forwarder_ = std::make_unique<AppInstallProgressForwarder>();

  if (is_silent_install_) {
    SetObserver(std::make_unique<InstallProgressSilentObserver>(this));
    return;
  }

  if (base::CommandLine::ForCurrentProcess()->HasSwitch(kWebViewUISwitch)) {
    auto wnd = std::make_unique<ui::WebView2ProgressWnd>();
    const HRESULT hr = InitializeProgressWnd(*wnd);
    if (SUCCEEDED(hr)) {
      // The native UI takes over if asynchronous creation or runtime use of
      // WebView2 fails.
      wnd->set_creation_failed_callback(
          base::BindOnce(&AppInstallControllerImpl::OnWebViewUIFailed, this));
      observer_hwnd_ = ShowProgressWnd(std::move(wnd));
      return;
    }
    LOG(WARNING) << "WebView2 UI is unavailable: "
                 << absl::StreamFormat("%#x", hr)
                 << ". Falling back to the native UI.";
  }

  observer_hwnd_ = ShowNativeProgressWnd();
}

template <typename ProgressWndType>
HRESULT AppInstallControllerImpl::InitializeProgressWnd(
    ProgressWndType& progress_wnd) {
  CHECK_EQ(GetUIThreadID(), GetCurrentThreadId());

  std::optional<tagging::TagArgs> tag_args = GetTagArgs().tag_args;
  if (tag_args) {
    progress_wnd.set_bundle_name(base::UTF8ToUTF16(tag_args->bundle_name));
  }
  progress_wnd.SetEventSink(this);
  return progress_wnd.Initialize();
}

template <typename ProgressWndType>
HWND AppInstallControllerImpl::ShowProgressWnd(
    std::unique_ptr<ProgressWndType> progress_wnd) {
  CHECK_EQ(GetUIThreadID(), GetCurrentThreadId());

  progress_wnd->Show();
  const HWND hwnd = progress_wnd->hwnd();
  SetObserver(std::move(progress_wnd));
  return hwnd;
}

void AppInstallControllerImpl::SetObserver(
    std::unique_ptr<AppInstallProgress> observer) {
  CHECK_EQ(GetUIThreadID(), GetCurrentThreadId());

  observer_ = std::move(observer);

  // The forwarder replays the most recent progress notification, if any, so
  // a UI which takes over mid-install shows the current state.
  progress_forwarder_->SetTarget(observer_.get());
}

HWND AppInstallControllerImpl::ShowNativeProgressWnd(bool is_canceling) {
  CHECK_EQ(GetUIThreadID(), GetCurrentThreadId());

  auto wnd = std::make_unique<ui::ProgressWnd>(ui_message_loop_.get(), nullptr);
  if (const HRESULT hr = InitializeProgressWnd(*wnd); FAILED(hr)) {
    // Proceed as a silent install: the silent observer ends the UI message
    // loop when the install completes, and runs the launch commands if
    // requested, which a `ProgressWnd` without a window would not do.
    LOG(ERROR) << "Failed to initialize the native UI: "
               << absl::StreamFormat("%#x", hr)
               << ". The install proceeds silently.";
    SetObserver(std::make_unique<InstallProgressSilentObserver>(this));
    return nullptr;
  }
  auto* const native_wnd = wnd.get();
  const HWND hwnd = ShowProgressWnd(std::move(wnd));
  if (is_canceling) {
    native_wnd->SetCanceling();
  }
  return hwnd;
}

void AppInstallControllerImpl::OnWebViewUIFailed() {
  CHECK_EQ(GetUIThreadID(), GetCurrentThreadId());
  CHECK(observer_);
  const bool is_canceling =
      static_cast<ui::WebView2ProgressWnd*>(observer_.get())->is_canceling();

  // This runs from a posted message of the WebView2 window, which is still
  // visible so that the native window can take the foreground, and which
  // closes itself afterwards. The window can't be destroyed here, so keep it
  // alive until the UI thread tears down.
  superseded_observer_ = std::move(observer_);

  // Makes the native window the target of the progress notifications. The
  // handle is null if the native UI is unavailable too.
  const HWND hwnd = ShowNativeProgressWnd(is_canceling);

  // `observer_hwnd_` and the app logo are handled on the main sequence.
  main_task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(&AppInstallControllerImpl::OnFallbackUIShown, this, hwnd));
}

void AppInstallControllerImpl::RunUI() {
  CHECK(ui_task_runner_->RunsTasksInCurrentSequence());
  CHECK_EQ(GetUIThreadID(), GetCurrentThreadId());

  ui_message_loop_->Run();
  ui_message_loop_->RemoveMessageFilter(this);

  // These objects are owned by the UI thread and must be destroyed on this
  // thread. The forwarder goes first, since it points to `observer_`.
  progress_forwarder_ = nullptr;
  observer_ = nullptr;
  superseded_observer_ = nullptr;

  main_task_runner_->PostTask(
      FROM_HERE, base::BindOnce(&AppInstallControllerImpl::OnUIClosed, this));
}

void AppInstallControllerImpl::OnUIClosed() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (callback_) {
    std::move(callback_).Run(GetInstallExitCode(observer_completion_info_));
  }
}

void AppInstallControllerImpl::DoExit() {
  CHECK_EQ(GetUIThreadID(), GetCurrentThreadId());
  PostThreadMessage(GetCurrentThreadId(), WM_QUIT, 0, 0);
}

BOOL AppInstallControllerImpl::PreTranslateMessage(MSG* msg) {
  if (const auto ui_thread_id = GetUIThreadID(); ui_thread_id != 0) {
    CHECK_EQ(ui_thread_id, GetCurrentThreadId());
  } else {
    VLOG(1) << "Can't find a thread id for the message: " << msg->message;
  }
  if (msg->message == AppInstallProgressIPC::WM_PROGRESS_WINDOW_IPC) {
    install_progress_observer_ipc_->Invoke(msg->wParam, msg->lParam);
    return true;
  }
  return false;
}

DWORD AppInstallControllerImpl::GetUIThreadID() const {
  CHECK_NE(ui_thread_id_, 0u);
  return ui_thread_id_;
}

bool AppInstallControllerImpl::DoLaunchBrowser(const std::string& url) {
  CHECK_EQ(GetUIThreadID(), GetCurrentThreadId());

  return SUCCEEDED(base::win::RunDeElevatedNoWait(
      base::UTF8ToWide(url), {}, base::FilePath::kCurrentDirectory));
}

bool AppInstallControllerImpl::DoRestartBrowser(bool restart_all_browsers,
                                                const std::vector<GURL>& urls) {
  CHECK_EQ(GetUIThreadID(), GetCurrentThreadId());
  return false;
}

bool AppInstallControllerImpl::DoReboot() {
  CHECK_EQ(GetUIThreadID(), GetCurrentThreadId());
  return false;
}

void AppInstallControllerImpl::DoCancel() {
  CHECK_EQ(GetUIThreadID(), GetCurrentThreadId());
  main_task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(&AppInstallControllerImpl::CancelInstall, this));
}

void AppInstallControllerImpl::CancelInstall() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  cancel_requested_ = true;
  if (install_started_ && update_service_) {
    update_service_->CancelInstalls(app_id_);
  }
}

std::wstring GetTextForStartupError(int error_code, const std::wstring& lang) {
  switch (error_code) {
    case kErrorWrongUser:
      return GetLocalizedString(
          ::IsUserAnAdmin() ? IDS_WRONG_USER_DEELEVATION_REQUIRED_ERROR_BASE
                            : IDS_WRONG_USER_ELEVATION_REQUIRED_ERROR_BASE,
          lang);
    case kErrorFailedToLockSetupMutex:
      return GetLocalizedString(IDS_UNABLE_TO_GET_SETUP_LOCK_BASE, lang);
    default:
      return GetLocalizedStringF(IDS_GENERIC_STARTUP_ERROR_BASE,
                                 GetTextForSystemError(error_code), lang);
  }
}

// Returns the completion code for an install that ended with `error_code`.
// `has_launch_command` is true if the installer asked to run a command.
CompletionCodes GetAppCompletionCode(int error_code, bool has_launch_command) {
  switch (error_code) {
    case kErrorOk:
      // A launch command makes the interactive UI run the command and exit.
      return has_launch_command
                 ? CompletionCodes::
                       COMPLETION_CODE_EXIT_SILENTLY_ON_LAUNCH_COMMAND
                 : CompletionCodes::COMPLETION_CODE_SUCCESS;
    case ERROR_SUCCESS_REBOOT_INITIATED:
    case ERROR_SUCCESS_REBOOT_REQUIRED:
    case ERROR_SUCCESS_RESTART_REQUIRED:
      return CompletionCodes::COMPLETION_CODE_REBOOT_NOTICE_ONLY;
    default:
      return CompletionCodes::COMPLETION_CODE_ERROR;
  }
}

// Returns true if `update_state` reports a canceled install.
bool IsCanceled(const UpdateService::UpdateState& update_state) {
  return update_state.error_category ==
             UpdateService::ErrorCategory::kService &&
         update_state.error_code ==
             std::to_underlying(update_client::ServiceError::CANCELLED);
}

// Returns true if the update server reported that the app doesn't support the
// OS.
bool IsOsNotSupported(const UpdateService::UpdateState& update_state) {
  return update_state.error_category ==
             UpdateService::ErrorCategory::kUpdateCheck &&
         update_state.error_code ==
             std::to_underlying(update_client::ProtocolError::OS_NOT_SUPPORTED);
}

// Returns the `ObserverCompletionInfo::apps_info` entry for `update_state`,
// with `error_code` as its error code. The entry names the updater if the
// install didn't start. `update_state.state` must be `kUpdated`, `kNoUpdate`,
// `kUpdateError`, or `kNotStarted`.
AppCompletionInfo MakeAppCompletionInfo(
    const UpdateService::UpdateState& update_state,
    int error_code) {
  switch (update_state.state) {
    case UpdateService::UpdateState::State::kNotStarted:
      return {.app_id = kUpdaterAppId,
              .completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
              .error_code = error_code};
    case UpdateService::UpdateState::State::kNoUpdate:
      // `HandleInstallResult()` reports `kErrorOk` only for an installed app.
      return {.app_id = update_state.app_id,
              .completion_code = error_code == kErrorOk
                                     ? CompletionCodes::COMPLETION_CODE_SUCCESS
                                     : CompletionCodes::COMPLETION_CODE_ERROR,
              .error_code = error_code,
              .is_noupdate = true};
    case UpdateService::UpdateState::State::kUpdated:
    case UpdateService::UpdateState::State::kUpdateError: {
      AppCompletionInfo app_info = {
          .app_id = update_state.app_id,
          .completion_message = base::UTF8ToUTF16(update_state.installer_text),
          .completion_code = GetAppCompletionCode(
              error_code, !update_state.installer_cmd_line.empty()),
          .error_code = error_code,
          .extra_code1 = update_state.extra_code1,
          .is_canceled = IsCanceled(update_state),
          .post_install_launch_command_line = update_state.installer_cmd_line,
      };
      VLOG(1) << app_info.app_id << " installation completed: error category["
              << update_state.error_category << "], error_code["
              << app_info.error_code << "], extra_code1["
              << app_info.extra_code1 << "], completion_message["
              << app_info.completion_message
              << "], post_install_launch_command_line["
              << app_info.post_install_launch_command_line << "]";
      return app_info;
    }
    default:
      NOTREACHED();
  }
}

}  // namespace

AppInstallProgressForwarder::AppInstallProgressForwarder() = default;

AppInstallProgressForwarder::~AppInstallProgressForwarder() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void AppInstallProgressForwarder::SetTarget(AppInstallProgress* target) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  target_ = target;
  if (target_ && last_call_) {
    last_call_.Run(target_);
  }
}

void AppInstallProgressForwarder::OnCheckingForUpdate() {
  Forward(base::BindRepeating(
      [](AppInstallProgress* target) { target->OnCheckingForUpdate(); }));
}

void AppInstallProgressForwarder::OnUpdateAvailable(
    const std::string& app_id,
    const std::u16string& app_name,
    const base::Version& version) {
  Forward(base::BindRepeating(
      [](const std::string& app_id, const std::u16string& app_name,
         const base::Version& version, AppInstallProgress* target) {
        target->OnUpdateAvailable(app_id, app_name, version);
      },
      app_id, app_name, version));
}

void AppInstallProgressForwarder::OnWaitingToDownload(
    const std::string& app_id,
    const std::u16string& app_name) {
  Forward(base::BindRepeating(
      [](const std::string& app_id, const std::u16string& app_name,
         AppInstallProgress* target) {
        target->OnWaitingToDownload(app_id, app_name);
      },
      app_id, app_name));
}

void AppInstallProgressForwarder::OnDownloading(
    const std::string& app_id,
    const std::u16string& app_name,
    std::optional<base::TimeDelta> time_remaining,
    int pos) {
  Forward(base::BindRepeating(
      [](const std::string& app_id, const std::u16string& app_name,
         std::optional<base::TimeDelta> time_remaining, int pos,
         AppInstallProgress* target) {
        target->OnDownloading(app_id, app_name, time_remaining, pos);
      },
      app_id, app_name, time_remaining, pos));
}

void AppInstallProgressForwarder::OnWaitingRetryDownload(
    const std::string& app_id,
    const std::u16string& app_name,
    base::Time next_retry_time) {
  Forward(base::BindRepeating(
      [](const std::string& app_id, const std::u16string& app_name,
         base::Time next_retry_time, AppInstallProgress* target) {
        target->OnWaitingRetryDownload(app_id, app_name, next_retry_time);
      },
      app_id, app_name, next_retry_time));
}

void AppInstallProgressForwarder::OnWaitingToInstall(
    const std::string& app_id,
    const std::u16string& app_name) {
  Forward(base::BindRepeating(
      [](const std::string& app_id, const std::u16string& app_name,
         AppInstallProgress* target) {
        target->OnWaitingToInstall(app_id, app_name);
      },
      app_id, app_name));
}

void AppInstallProgressForwarder::OnInstalling(
    const std::string& app_id,
    const std::u16string& app_name,
    std::optional<base::TimeDelta> time_remaining,
    int pos) {
  Forward(base::BindRepeating(
      [](const std::string& app_id, const std::u16string& app_name,
         std::optional<base::TimeDelta> time_remaining, int pos,
         AppInstallProgress* target) {
        target->OnInstalling(app_id, app_name, time_remaining, pos);
      },
      app_id, app_name, time_remaining, pos));
}

void AppInstallProgressForwarder::OnPause() {
  Forward(base::BindRepeating(
      [](AppInstallProgress* target) { target->OnPause(); }));
}

void AppInstallProgressForwarder::OnComplete(
    const ObserverCompletionInfo& observer_info) {
  Forward(base::BindRepeating(
      [](const ObserverCompletionInfo& observer_info,
         AppInstallProgress* target) { target->OnComplete(observer_info); },
      observer_info));
}

void AppInstallProgressForwarder::Forward(
    base::RepeatingCallback<void(AppInstallProgress*)> call) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  last_call_ = std::move(call);
  if (target_) {
    last_call_.Run(target_);
  }
}

bool IsAppInstalled(UpdaterScope scope, const std::string& app_id) {
  return GetInstalledAppVersion(scope, app_id).IsValid();
}

ObserverCompletionInfo HandleInstallResult(
    const UpdateService::UpdateState& update_state,
    bool is_app_installed,
    const std::wstring& lang) {
  CompletionCodes completion_code = CompletionCodes::COMPLETION_CODE_ERROR;
  std::wstring completion_text;
  int error_code = update_state.error_code;
  switch (update_state.state) {
    case UpdateService::UpdateState::State::kUpdated:
      VLOG(1) << "Update success.";
      completion_code = CompletionCodes::COMPLETION_CODE_SUCCESS;
      completion_text =
          GetLocalizedString(IDS_BUNDLE_INSTALLED_SUCCESSFULLY_BASE, lang);
      break;
    case UpdateService::UpdateState::State::kNoUpdate:
      completion_code = CompletionCodes::COMPLETION_CODE_ERROR;
      completion_text = GetLocalizedString(IDS_NO_UPDATE_RESPONSE_BASE, lang);
      if (!is_app_installed) {
        error_code = GOOPDATE_E_NO_UPDATE_RESPONSE;
      }
      VLOG(1) << "No update, error: " << error_code << ".";
      break;
    case UpdateService::UpdateState::State::kUpdateError:
      completion_code = CompletionCodes::COMPLETION_CODE_ERROR;
      completion_text = GetLocalizedString(
          IsCanceled(update_state) ? IDS_SERVICE_ERROR_CANCELLED_BASE
                                   : IDS_INSTALL_UPDATER_FAILED_BASE,
          lang);
      if (error_code == kErrorOk) {
        error_code = kErrorNoErrorCode;
      } else if (IsOsNotSupported(update_state)) {
        // Report the same code as an offline install for an unsupported OS.
        error_code = GOOPDATE_E_OS_NOT_SUPPORTED;
      }
      VLOG(1) << "Updater error: " << error_code << ".";
      break;
    case UpdateService::UpdateState::State::kNotStarted:
      completion_code = CompletionCodes::COMPLETION_CODE_ERROR;
      if (error_code == kErrorOk) {
        error_code = kErrorNoErrorCode;
      }
      completion_text = GetTextForStartupError(error_code, lang);
      VLOG(1) << "Updater error: " << error_code << ".";
      break;
    default:
      NOTREACHED();
  }

  return {
      .completion_code = completion_code,
      .completion_text = base::WideToUTF16(completion_text),
      .help_url = GURL(absl::StrFormat(
          "%s?product=%s&error=%d", HELP_CENTER_URL,
          base::EscapeUrlEncodedData(update_state.app_id, false), error_code)),
      .apps_info = {MakeAppCompletionInfo(update_state, error_code)}};
}

ObserverCompletionInfo MakeOsNotSupportedCompletionInfo(
    const std::string& app_id,
    const std::wstring& lang) {
  UpdateService::UpdateState update_state;
  update_state.app_id = app_id;
  update_state.state = UpdateService::UpdateState::State::kUpdateError;
  update_state.error_category = UpdateService::ErrorCategory::kInstall;
  update_state.error_code = GOOPDATE_E_OS_NOT_SUPPORTED;
  ObserverCompletionInfo info =
      HandleInstallResult(update_state, /*is_app_installed=*/false, lang);
  info.completion_text = base::WideToUTF16(
      GetLocalizedString(IDS_UPDATER_OS_NOT_SUPPORTED_BASE, lang));
  return info;
}

int GetInstallExitCode(base::optional_ref<const ObserverCompletionInfo> info) {
  if (!info) {
    return kErrorNoObserverCompletionInfo;
  }

  if (info->completion_code != CompletionCodes::COMPLETION_CODE_ERROR) {
    return kErrorOk;
  }

  if (info->apps_info.empty()) {
    return kErrorNoApps;
  }

  const AppCompletionInfo& app_info = *std::ranges::max_element(
      info->apps_info, {}, [](const AppCompletionInfo& app) {
        return GetPriority(app.completion_code);
      });
  if (app_info.error_code != kErrorOk) {
    return app_info.error_code;
  }

  // Only a no-update result for an installed app has no error code, and that
  // install succeeds because the app stays installed. Other failed installs
  // must not exit with `kErrorOk`, which reports success.
  return app_info.is_noupdate ? kErrorOk : kErrorNoErrorCode;
}

UpdateService::UpdateState MakeUpdateStateForResult(
    const std::string& app_id,
    UpdateService::Result result,
    bool is_offline_install,
    const base::Version& initial_version,
    const base::Version& installed_version) {
  UpdateService::UpdateState update_state;
  update_state.app_id = app_id;
  update_state.state = UpdateService::UpdateState::State::kUpdateError;
  update_state.error_code = std::to_underlying(result);
  switch (result) {
    case UpdateService::Result::kSuccess:
      // An offline install reports `kSuccess` only if the installer succeeded,
      // but an online install can report it even if the app's install failed.
      // A version increase counts as success even if another client installed
      // the app meanwhile.
      if (is_offline_install || (IsInstalledVersion(installed_version) &&
                                 (!IsInstalledVersion(initial_version) ||
                                  installed_version > initial_version))) {
        update_state.state = UpdateService::UpdateState::State::kUpdated;
      } else {
        update_state.error_category = UpdateService::ErrorCategory::kUnknown;
      }
      break;
    case UpdateService::Result::kUpdateCheckFailed:
      update_state.error_category = UpdateService::ErrorCategory::kUpdateCheck;
      break;
    case UpdateService::Result::kInstallFailed:
      update_state.error_category = UpdateService::ErrorCategory::kInstall;
      break;
    case UpdateService::Result::kUpdateCanceled:
      // Match the update service's cancellation error, so that
      // `HandleInstallResult()` sets `is_canceled` and the install exits with
      // `ServiceError::CANCELLED`.
      update_state.error_category = UpdateService::ErrorCategory::kService;
      update_state.error_code =
          std::to_underlying(update_client::ServiceError::CANCELLED);
      break;
    default:
      // Use `kUnknown`, not `kService`: some `Result` values equal
      // `ServiceError` values (`kRetryLater` equals `ServiceError::CANCELLED`).
      update_state.error_category = UpdateService::ErrorCategory::kUnknown;
      break;
  }
  return update_state;
}

scoped_refptr<App> MakeAppInstall(bool is_silent_install) {
  if (!is_silent_install) {
    base::win::EnableHighDPISupport();
  }

  if (IsSystemInstall()) {
    if (base::CommandLine::ForCurrentProcess()->HasSwitch(kOemSwitch)) {
      const bool success = SetOemInstallState();
      LOG_IF(ERROR, !success) << "SetOemInstallState failed";
    }
  }
  return base::MakeRefCounted<AppInstall>(base::BindRepeating(
      [](bool is_silent_install) -> scoped_refptr<AppInstallController> {
        return base::MakeRefCounted<AppInstallControllerImpl>(
            is_silent_install);
      },
      is_silent_install));
}

}  // namespace updater
