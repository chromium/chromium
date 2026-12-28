// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/win/taskbar_manager.h"

#include <shlobj.h>
#include <stddef.h>

#include <array>
#include <atomic>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/circular_deque.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "base/synchronization/lock.h"
#include "base/task/bind_post_task.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/single_thread_task_runner_thread_mode.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/thread_annotations.h"
#include "base/win/com_init_util.h"
#include "base/win/core_winrt_util.h"
#include "base/win/hstring_reference.h"
#include "base/win/limited_access_features.h"
#include "base/win/post_async_results.h"
#include "base/win/registry.h"
#include "base/win/shortcut.h"
#include "base/win/windows_version.h"
#include "build/branding_buildflags.h"
#include "chrome/browser/shell_integration_win.h"
#include "chrome/installer/util/install_util.h"
#include "chrome/installer/util/shell_util.h"
#include "chrome/installer/util/taskbar_util.h"
#include "chrome/installer/util/util_constants.h"
#include "content/public/browser/browser_thread.h"
#include "taskbar_manager.h"
#include "windows.ui.shell.h"

using ABI::Windows::Foundation::IAsyncOperation;
using ABI::Windows::UI::Shell::IID_ITaskbarManagerStatics;
using ABI::Windows::UI::Shell::ITaskbarManager;
using ABI::Windows::UI::Shell::ITaskbarManagerStatics;
using Microsoft::WRL::ComPtr;

using browser_util::PinResultCallback;
using content::BrowserThread;

namespace browser_util {

namespace {

using ResultMetricCallback = base::OnceCallback<void(PinResultMetric)>;

constexpr const char* kShouldPinToTaskbarResultHistogram =
    "Windows.ShouldPinToTaskbarResult";
constexpr const char* kTaskbarPinResultHistogram = "Windows.TaskbarPinResult";
constexpr const char* kShouldPinToTaskbarFallbackOnErrorResultHistogram =
    "Windows.ShouldPinToTaskbarFallbackOnErrorResult";
constexpr const char* kTaskbarPinFallbackOnErrorResultHistogram =
    "Windows.TaskbarPinFallbackOnErrorResult";

// LINT.IfChange(PinAppToTaskbarChannel)
// These must be kept in sync with the enum in taskbar_manager.h as well as the
// variants list in /tools/metrics/histograms/metadata/windows/histograms.xml.
constexpr std::array kChannels = {
    "DefaultBrowserInfoBar",
    "PinToTaskbarInfoBar",
    "FirstRunExperience",
    "SettingsPage",
    "PinWebApp",
    "DefaultBrowserBubbleDialog",
    "DefaultBrowserModalDialogWithSettingsImage",
    "DefaultBrowserModalDialogWithoutSettingsImage",
    "DefaultBrowserVisualGuidedSetter",
    "OmniboxEverywhere",
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/windows/histograms.xml:PinAppToTaskbarChannel)

// Manages an on-demand dedicated COM STA task runner for taskbar pin flows.
//
// Every taskbar pin flow runs on this sequence, and in particular every update
// of the process-wide App User Model ID (AUMI) happens here.
// `::SetCurrentProcessExplicitAppUserModelID()` frees and replaces a string
// owned by the shell without any internal synchronization, so overlapping
// calls from two threads corrupt the process heap. Keeping all concurrent pin
// work on a single active runner makes updates mutually exclusive.
//
// This sequence also runs the `ITaskbarManager` eligibility getters, which
// issue synchronous, blocking cross-process RPCs to the shell (explorer.exe)
// and therefore must not run on the UI thread.
//
// While `ITaskbarManager` itself supports both STA and MTA
// (`ThreadingModel=Both`), shell COM objects used for shortcut resolution
// (`IShellLink`) and taskbar pinning (`CLSID_TaskbandPin` / `IPinnedList3`)
// require a single-threaded apartment (`ThreadingModel=Apartment`), so this is
// a COM STA thread rather than a plain thread pool sequence.
//
// This must use `DEDICATED` rather than `SHARED`: a `SHARED` `USER_VISIBLE`
// COM STA runner shares the same worker thread as `shell_integration`'s
// `SHARED` `USER_BLOCKING` COM STA runner whenever `kUseUtilityThreadGroup` is
// disabled. In flows that both set Chrome as default and pin to the taskbar
// (such as FRE and Settings), the `USER_BLOCKING` default-browser task then
// preempts `IsPinningAllowed()`, opening Windows Settings and stealing
// foreground focus so `get_IsPinningAllowed()` returns false.
//
// Rather than keeping a permanent idle OS thread alive via a lazy global task
// runner, the dedicated task runner is created on demand and released once all
// in-flight pin tasks and AUMI-owning flows complete, letting the thread pool
// tear down the dedicated thread while idle.
//
// All public methods are thread-safe and may be called from any thread, with
// the invariant that `task_runner_ != nullptr` iff `active_leases_ > 0`. Both
// creating and dropping `task_runner_` happen outside `lock_` so `lock_` is
// never held across ThreadPool locks or `::CreateThread()`.
//
// All tasks that run pin-sequence code must be posted through
// `PinTaskRunnerManager` rather than `SequencedTaskRunner::GetCurrentDefault()`
// so every pending/running task holds a `Lease` and observes
// `RunsTasksInCurrentSequence() == true`. In tests, every pin flow and
// `ScopedClosureRunner` must finish before `~TaskEnvironment()` tears down the
// `ThreadPoolInstance` so `task_runner_` is released before the next test
// starts.
class PinTaskRunnerManager {
 public:
  // Move-only handle that keeps the active dedicated COM STA task runner alive
  // for the duration of a posted task or an in-flight pin flow that owns the
  // process AUMI. May be moved across threads and destroyed on any thread.
  class Lease {
   public:
    Lease() = default;
    Lease(Lease&& other) noexcept = default;
    Lease& operator=(Lease&& other) noexcept {
      if (this != &other) {
        if (state_) {
          state_->ReleaseLease();
        }
        state_ = std::move(other.state_);
      }
      return *this;
    }
    Lease(const Lease&) = delete;
    Lease& operator=(const Lease&) = delete;
    ~Lease() {
      if (state_) {
        state_->ReleaseLease();
      }
    }

   private:
    friend class PinTaskRunnerManager;

    class State : public base::RefCountedThreadSafe<State> {
     public:
      explicit State(scoped_refptr<base::SingleThreadTaskRunner> task_runner)
          : task_runner_(std::move(task_runner)) {}

      base::SingleThreadTaskRunner* task_runner() const {
        return task_runner_.get();
      }

      void ReleaseLease() {
        if (!released_.exchange(true, std::memory_order_acq_rel)) {
          PinTaskRunnerManager::Get().ReleaseLease(std::move(task_runner_));
        }
      }

     private:
      friend class base::RefCountedThreadSafe<State>;
      ~State() { DCHECK(released_.load(std::memory_order_acquire)); }

      scoped_refptr<base::SingleThreadTaskRunner> task_runner_;
      std::atomic<bool> released_{false};
    };

    explicit Lease(scoped_refptr<State> state) : state_(std::move(state)) {}

    scoped_refptr<State> state_;
  };

  static PinTaskRunnerManager& Get() {
    static base::NoDestructor<PinTaskRunnerManager> instance;
    return *instance;
  }

  Lease AcquireLease() {
    {
      base::AutoLock auto_lock(lock_);
      if (task_runner_) {
        ++active_leases_;
        return Lease(base::MakeRefCounted<Lease::State>(task_runner_));
      }
    }

    scoped_refptr<base::SingleThreadTaskRunner> new_runner =
        base::ThreadPool::CreateCOMSTATaskRunner(
            {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
            base::SingleThreadTaskRunnerThreadMode::DEDICATED);
    scoped_refptr<base::SingleThreadTaskRunner> active_runner;
    {
      base::AutoLock auto_lock(lock_);
      if (!task_runner_) {
        task_runner_ = std::move(new_runner);
      }
      active_runner = task_runner_;
      ++active_leases_;
    }
    // If another thread installed `task_runner_` first, `new_runner` is
    // dropped here outside `lock_`.
    return Lease(base::MakeRefCounted<Lease::State>(std::move(active_runner)));
  }

  void PostTask(const base::Location& from_here, base::OnceClosure task) {
    PostTaskWithLease(from_here, AcquireLease(), std::move(task));
  }

  void PostTaskWithLease(const base::Location& from_here,
                         Lease lease,
                         base::OnceClosure task) {
    scoped_refptr<Lease::State> state = lease.state_;
    scoped_refptr<base::SingleThreadTaskRunner> runner = state->task_runner();
    if (!runner->PostTask(
            from_here,
            base::BindOnce([](base::OnceClosure task,
                              Lease /*lease*/) { std::move(task).Run(); },
                           std::move(task), std::move(lease)))) {
      // `PooledSingleThreadTaskRunner::PostTask()` destroys the closure when
      // the manager is gone, but intentionally leaks it when `WillPostTask()`
      // rejects it during shutdown. `ReleaseLease()` is idempotent so the
      // lease is released exactly once in either case.
      state->ReleaseLease();
    }
  }

  bool RunsTasksInCurrentSequence() const {
    scoped_refptr<base::SingleThreadTaskRunner> runner;
    {
      base::AutoLock auto_lock(lock_);
      runner = task_runner_;
    }
    return runner && runner->RunsTasksInCurrentSequence();
  }

  bool HasActiveRunnerForTesting() const {
    base::AutoLock auto_lock(lock_);
    return task_runner_ != nullptr;
  }

 private:
  friend class base::NoDestructor<PinTaskRunnerManager>;
  PinTaskRunnerManager() = default;

  void ReleaseLease(scoped_refptr<base::SingleThreadTaskRunner> caller_ref) {
    scoped_refptr<base::SingleThreadTaskRunner> manager_ref;
    {
      base::AutoLock auto_lock(lock_);
      CHECK_GT(active_leases_, 0u);
      if (--active_leases_ == 0) {
        manager_ref = std::move(task_runner_);
      }
    }
  }

  mutable base::Lock lock_;
  scoped_refptr<base::SingleThreadTaskRunner> task_runner_ GUARDED_BY(lock_);
  size_t active_leases_ GUARDED_BY(lock_) = 0;
};

// A pin flow waiting for the process App User Model ID to become available.
struct QueuedPinFlow {
  std::wstring app_user_model_id;
  internal::PinFlowCallback flow;
};

// Whether a pin flow currently owns the process App User Model ID. Only
// accessed on the pin sequence.
bool g_app_user_model_id_owned = false;

// Flows waiting for the process App User Model ID. Only accessed on the pin
// sequence.
base::circular_deque<QueuedPinFlow>& GetQueuedPinFlows() {
  static base::NoDestructor<base::circular_deque<QueuedPinFlow>> queued_flows;
  return *queued_flows;
}

// The one and only place that updates the process-wide App User Model ID. See
// `PinTaskRunnerManager` for why this is restricted to the pin sequence.
void SetProcessAppUserModelId(const std::wstring& app_user_model_id) {
  CHECK(PinTaskRunnerManager::Get().RunsTasksInCurrentSequence());
  ::SetCurrentProcessExplicitAppUserModelID(app_user_model_id.c_str());
}

void ReleaseProcessAppUserModelId();

// Gives `flow` exclusive ownership of the process App User Model ID and runs
// it.
void StartPinFlow(const std::wstring& app_user_model_id,
                  internal::PinFlowCallback flow) {
  CHECK(PinTaskRunnerManager::Get().RunsTasksInCurrentSequence());
  CHECK(!g_app_user_model_id_owned);
  g_app_user_model_id_owned = true;

  // Chrome doesn't otherwise set a process App User Model ID, so it is cleared
  // again once the flow is done. ITaskbarManager requires it to match the app
  // requesting the pin, and `get_IsPinningAllowed()` only returns true when
  // there is a Start Menu shortcut with this ID, so it must be set before the
  // eligibility query and stay set for the rest of the flow.
  SetProcessAppUserModelId(app_user_model_id);

  // Hold a lease for the duration of AUMI ownership so the dedicated COM STA
  // thread stays alive until `ReleaseProcessAppUserModelId()` clears the AUMI.
  // Transferring the lease into `PostTaskWithLease()` makes the release hop
  // back to the pin sequence no matter which thread ends up destroying the
  // runner.
  PinTaskRunnerManager::Lease lease =
      PinTaskRunnerManager::Get().AcquireLease();
  std::move(flow).Run(base::ScopedClosureRunner(base::BindOnce(
      [](PinTaskRunnerManager::Lease lease) {
        PinTaskRunnerManager::Get().PostTaskWithLease(
            FROM_HERE, std::move(lease),
            base::BindOnce(&ReleaseProcessAppUserModelId));
      },
      std::move(lease))));
}

// Clears the process App User Model ID and hands it to the next queued flow, if
// any.
void ReleaseProcessAppUserModelId() {
  CHECK(PinTaskRunnerManager::Get().RunsTasksInCurrentSequence());
  CHECK(g_app_user_model_id_owned);

  SetProcessAppUserModelId(std::wstring());
  g_app_user_model_id_owned = false;

  if (GetQueuedPinFlows().empty()) {
    return;
  }
  QueuedPinFlow next = std::move(GetQueuedPinFlows().front());
  GetQueuedPinFlows().pop_front();
  StartPinFlow(next.app_user_model_id, std::move(next.flow));
}

// Returns whether pinning is allowed or not. If it returns std::nullopt, an
// ITaskbarManager method returned an error.
std::optional<bool> IsPinningAllowed(
    const ComPtr<ITaskbarManager>& taskbar_manager) {
  // `get_IsSupported()` and `get_IsPinningAllowed()` issue synchronous,
  // blocking cross-process RPCs to the shell (explorer.exe), so they must not
  // run on the UI thread. The TaskbarManager WinRT object is agile
  // (MarshalingBehavior=Agile, ThreadingModel=Both), so these queries are safe
  // to call from the pin sequence, which is also where the object was created.
  // Only `RequestPinCurrentAppAsync()`, which displays a confirmation dialog,
  // requires the UI thread.
  CHECK(PinTaskRunnerManager::Get().RunsTasksInCurrentSequence());
  boolean supported;
  HRESULT hr = taskbar_manager->get_IsSupported(&supported);
  if (FAILED(hr)) {
    return std::nullopt;
  }
  if (!supported) {
    return false;
  }
  boolean allowed = false;
  hr = taskbar_manager->get_IsPinningAllowed(&allowed);
  if (FAILED(hr)) {
    return std::nullopt;
  }
  return allowed;
}

void PinnedRequestResult(ComPtr<ITaskbarManager> taskbar_manager,
                         ResultMetricCallback callback,
                         boolean pin_request_result) {
  std::move(callback).Run(pin_request_result
                              ? PinResultMetric::kSuccess
                              : PinResultMetric::kPinCurrentAppFailed);
}

// This helper splits `callback` three ways for use with `PostAsyncHandlers`,
// which has three separate paths to outcomes: invoke a success callback, invoke
// an error callback, or return an error.
template <typename... Args>
std::tuple<base::OnceCallback<void(Args...)>,
           base::OnceCallback<void(Args...)>,
           base::OnceCallback<void(Args...)>>
SplitOnceCallbackIntoThree(base::OnceCallback<void(Args...)> callback) {
  auto first_split = base::SplitOnceCallback(std::move(callback));
  auto second_split = base::SplitOnceCallback(std::move(first_split.first));
  return {std::move(first_split.second), std::move(second_split.first),
          std::move(second_split.second)};
}

void OnIsCurrentAppPinnedResult(ComPtr<ITaskbarManager> taskbar_manager,
                                bool check_only,
                                ResultMetricCallback callback,
                                boolean is_current_app_pinned) {
  if (is_current_app_pinned) {
    std::move(callback).Run(PinResultMetric::kAlreadyPinned);
    return;
  }
  if (check_only) {
    // If asking if Chrome should offer to pin, the answer is yes.
    std::move(callback).Run(PinResultMetric::kSuccess);
    return;
  }
  ComPtr<IAsyncOperation<bool>> request_pin_operation = nullptr;
  HRESULT hr =
      taskbar_manager->RequestPinCurrentAppAsync(&request_pin_operation);
  if (FAILED(hr)) {
    std::move(callback).Run(PinResultMetric::kTaskbarManagerError);
    return;
  }

  auto split_callback = SplitOnceCallbackIntoThree(std::move(callback));

  hr = base::win::PostAsyncHandlers(
      request_pin_operation.Get(),
      base::BindOnce(&PinnedRequestResult, std::move(taskbar_manager),
                     std::move(std::get<0>(split_callback))),
      base::BindOnce(
          [](base::OnceCallback<void(PinResultMetric)> pin_callback) {
            std::move(pin_callback)
                .Run(PinResultMetric::kPostAsyncResultsFailed);
          },
          std::move(std::get<1>(split_callback))));
  if (FAILED(hr)) {
    std::move(std::get<2>(split_callback))
        .Run(PinResultMetric::kPostAsyncResultsFailed);
  }
}

// Checks whether the current app is already pinned and, if not (and
// `check_only` is false), requests that it be pinned. This runs on the UI
// thread because `RequestPinCurrentAppAsync()` displays a confirmation dialog.
// Pinning eligibility has already been verified on the pin sequence by the
// caller, which also still owns the process App User Model ID.
void PinCurrentAppOnUIThread(
    ComPtr<ITaskbarManager> taskbar_manager,
    bool check_only,
    base::OnceCallback<void(PinResultMetric)> callback) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  ComPtr<IAsyncOperation<bool>> is_pinned_operation = nullptr;
  HRESULT hr = taskbar_manager->IsCurrentAppPinnedAsync(&is_pinned_operation);
  if (FAILED(hr)) {
    std::move(callback).Run(PinResultMetric::kTaskbarManagerError);
    return;
  }
  auto split_callback = SplitOnceCallbackIntoThree(std::move(callback));
  hr = base::win::PostAsyncHandlers(
      is_pinned_operation.Get(),
      base::BindOnce(&OnIsCurrentAppPinnedResult, std::move(taskbar_manager),
                     check_only, std::move(std::get<0>(split_callback))),
      base::BindOnce(
          [](base::OnceCallback<void(PinResultMetric)> pin_callback) {
            std::move(pin_callback)
                .Run(PinResultMetric::kPostAsyncResultsFailed);
          },
          std::move(std::get<1>(split_callback))));
  if (FAILED(hr)) {
    std::move(std::get<2>(split_callback))
        .Run(PinResultMetric::kPostAsyncResultsFailed);
  }
}

// Attempts to pin a shortcut with the process App User Model ID to the taskbar.
// Runs on the pin sequence, where the process App User Model ID is already set;
// `release_app_user_model_id` keeps it set until this flow completes.
//
// The early-out paths below run `callback` from the pin sequence. That is safe:
// `ShouldOfferToPin()` and `PinAppToTaskbar()` bind the caller's callback with
// `base::BindPostTaskToCurrentDefault()`, so it is still delivered on the
// sequence that requested the pin, and the metrics recorded in between are
// thread-safe.
void PinWithLimitedAccessFeature(
    bool check_only,
    bool check_if_profiles_pinned,
    ResultMetricCallback callback,
    base::ScopedClosureRunner release_app_user_model_id) {
  CHECK(PinTaskRunnerManager::Get().RunsTasksInCurrentSequence());
  base::win::AssertComInitialized();

  // Bind the release into `callback` so that the process App User Model ID
  // stays set until the flow produces a result, and is released even if the
  // callback chain is dropped without ever running.
  callback = base::BindOnce(
      [](base::ScopedClosureRunner release, ResultMetricCallback callback,
         PinResultMetric result) {
        // Release the process App User Model ID before running `callback` so
        // any fallback retry posted to `PinTaskRunnerManager` runs after this
        // flow releases ownership of the ID.
        release.RunAndReset();
        std::move(callback).Run(result);
      },
      std::move(release_app_user_model_id), std::move(callback));

  ComPtr<IInspectable> taskbar_statics_inspectable;

  HRESULT hr = base::win::RoGetActivationFactory(
      base::win::HStringReference(RuntimeClass_Windows_UI_Shell_TaskbarManager)
          .Get(),
      IID_ITaskbarManagerStatics, &taskbar_statics_inspectable);
  if (FAILED(hr)) {
    std::move(callback).Run(PinResultMetric::kCOMError);
    return;
  }

  ComPtr<ITaskbarManagerStatics> taskbar_statics;

  hr = taskbar_statics_inspectable.As(&taskbar_statics);
  if (FAILED(hr)) {
    std::move(callback).Run(PinResultMetric::kCOMError);
    return;
  }

  ComPtr<ITaskbarManager> taskbar_manager;

  hr = taskbar_statics->GetDefault(&taskbar_manager);
  if (FAILED(hr)) {
    std::move(callback).Run(PinResultMetric::kCOMError);
    return;
  }

  // There must be a shortcut with the process App User Model ID in the start
  // menu for this to return true. This is a blocking shell RPC, which is why it
  // runs here rather than on the UI thread.
  std::optional<bool> is_pinning_allowed = IsPinningAllowed(taskbar_manager);
  if (!is_pinning_allowed.has_value()) {
    std::move(callback).Run(PinResultMetric::kTaskbarManagerError);
    return;
  }
  if (!*is_pinning_allowed) {
    std::move(callback).Run(PinResultMetric::kPinningNotAllowed);
    return;
  }

  if (check_if_profiles_pinned && internal::IsAnyProfilePinnedToTaskbar()) {
    std::move(callback).Run(PinResultMetric::kAlreadyPinned);
    return;
  }

  // The remaining work uses the WinRT async machinery and, for
  // `RequestPinCurrentAppAsync()`, displays a confirmation dialog, so it runs
  // on the UI thread.
  content::GetUIThreadTaskRunner({})->PostTask(
      FROM_HERE,
      base::BindOnce(&PinCurrentAppOnUIThread, std::move(taskbar_manager),
                     check_only, std::move(callback)));
}

// Returns true if the "Do not allow pinning programs to the Taskbar" Group
// Policy is set.
bool IsTaskbarPinningDisabledByPolicy() {
  for (HKEY root : {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER}) {
    base::win::RegKey key(root,
                          L"Software\\Policies\\Microsoft\\Windows\\Explorer",
                          KEY_QUERY_VALUE);
    DWORD value = 0;
    if (key.Valid() &&
        key.ReadValueDW(L"NoPinningToTaskbar", &value) == ERROR_SUCCESS &&
        value != 0) {
      return true;
    }
  }
  return false;
}

// Returns a Start Menu or Desktop shortcut for this Chrome install, preferring
// Start Menu over Desktop and per-user over system-level, or an empty path if
// there is none that targets the running executable.
base::FilePath FindShortcutForCurrentExe() {
  base::FilePath current_exe;
  if (!base::PathService::Get(base::FILE_EXE, &current_exe)) {
    return base::FilePath();
  }
  for (ShellUtil::ShortcutLocation location :
       {ShellUtil::SHORTCUT_LOCATION_START_MENU_ROOT,
        ShellUtil::SHORTCUT_LOCATION_DESKTOP}) {
    for (ShellUtil::ShellChange level :
         {ShellUtil::CURRENT_USER, ShellUtil::SYSTEM_LEVEL}) {
      base::FilePath shortcut_dir;
      if (!ShellUtil::GetShortcutPath(location, level, &shortcut_dir)) {
        continue;
      }
      base::FilePath shortcut = shortcut_dir.Append(
          base::StrCat({InstallUtil::GetShortcutName(), installer::kLnkExt}));
      base::FilePath target;
      if (base::PathExists(shortcut) &&
          base::win::ResolveShortcut(shortcut, &target, nullptr) &&
          base::FilePath::CompareEqualIgnoreCase(target.value(),
                                                 current_exe.value())) {
        return shortcut;
      }
    }
  }
  return base::FilePath();
}

// Checks whether a shortcut for the browser is pinned, and (when `check_only`
// is false) pins it with the legacy `IPinnedList3` shell API that PWA pinning
// also uses on older versions of Windows. Used on Windows 10 when
// `ITaskbarManager` is unavailable or fails with a retryable WinRT error.
// Unlike `ITaskbarManager`, pinning via `IPinnedList3` does not show a Windows
// confirmation dialog, so `check_only=false` must only be used after the user
// asked Chrome to pin itself.
void PinWithPinnedList3(bool check_only,
                        bool check_if_profiles_pinned,
                        ResultMetricCallback callback) {
  CHECK(PinTaskRunnerManager::Get().RunsTasksInCurrentSequence());
  if (IsTaskbarPinningDisabledByPolicy()) {
    std::move(callback).Run(PinResultMetric::kPinningNotAllowed);
    return;
  }
  base::FilePath shortcut = FindShortcutForCurrentExe();
  if (shortcut.empty()) {
    std::move(callback).Run(PinResultMetric::kPinningNotAllowed);
    return;
  }
  std::optional<bool> is_pinned = IsShortcutPinnedToTaskbar(shortcut);
  if (!is_pinned.has_value()) {
    std::move(callback).Run(PinResultMetric::kCOMError);
    return;
  }
  if (*is_pinned) {
    std::move(callback).Run(PinResultMetric::kAlreadyPinned);
    return;
  }
  if (check_only) {
    if (check_if_profiles_pinned && internal::IsAnyProfilePinnedToTaskbar()) {
      std::move(callback).Run(PinResultMetric::kAlreadyPinned);
      return;
    }
    std::move(callback).Run(PinResultMetric::kSuccess);
    return;
  }
  if (!PinShortcutToTaskbar(shortcut)) {
    std::move(callback).Run(PinResultMetric::kTaskbarManagerError);
    return;
  }
  ::SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
  std::move(callback).Run(PinResultMetric::kSuccess);
}

// Whether `PinWithPinnedList3()` may stand in for `ITaskbarManager`. It only
// knows how to pin the browser's own shortcut, so it is limited to requests for
// the browser's App User Model ID (not, for example, web apps), and to the
// Windows 10 versions where `IPinnedList3` pinning still works.
bool IsEligibleForPinnedList3Fallback(const std::wstring& app_user_model_id) {
  return base::win::GetVersion() < base::win::Version::WIN11 &&
         CanPinShortcutToTaskbar() &&
         app_user_model_id ==
             ShellUtil::GetBrowserModelId(InstallUtil::IsPerUserInstall());
}

// Returns true for WinRT API errors where `ITaskbarManager` failed before
// obtaining a policy or user decision. Policy blocks (`kPinningNotAllowed`),
// `RequestPinCurrentAppAsync()` rejections (`kPinCurrentAppFailed`), and async
// result failures (`kPostAsyncResultsFailed`, which can fire after the Windows
// confirmation dialog was shown) are intentionally not retried.
bool IsRetryableWinRTError(PinResultMetric result) {
  return result == PinResultMetric::kCOMError ||
         result == PinResultMetric::kTaskbarManagerError;
}

void RetryWithPinnedList3OnError(const std::wstring& app_user_model_id,
                                 bool check_only,
                                 bool check_if_profiles_pinned,
                                 PinResultMetric original_result,
                                 ResultMetricCallback callback) {
  CHECK(PinTaskRunnerManager::Get().RunsTasksInCurrentSequence());
  if (IsEligibleForPinnedList3Fallback(app_user_model_id) &&
      base::FeatureList::IsEnabled(kWin10TaskbarPinFallbackOnError)) {
    ResultMetricCallback record_and_forward = base::BindOnce(
        [](bool check_only, ResultMetricCallback inner_callback,
           PinResultMetric retry_result) {
          base::UmaHistogramEnumeration(
              check_only ? kShouldPinToTaskbarFallbackOnErrorResultHistogram
                         : kTaskbarPinFallbackOnErrorResultHistogram,
              retry_result);
          std::move(inner_callback).Run(retry_result);
        },
        check_only, std::move(callback));
    PinWithPinnedList3(check_only, check_if_profiles_pinned,
                       std::move(record_and_forward));
    return;
  }
  std::move(callback).Run(original_result);
}

void PinAppToTaskbarInternal(const std::wstring& app_user_model_id,
                             PinAppToTaskbarChannel channel,
                             bool check_only,
                             bool check_if_profiles_pinned,
                             PinResultCallback callback) {
  // Do the initial work, which does a lot of COM stuff and issues blocking
  // shell RPCs, on the pin sequence.
  if (!PinTaskRunnerManager::Get().RunsTasksInCurrentSequence()) {
    PinTaskRunnerManager::Get().PostTask(
        FROM_HERE, base::BindOnce(&PinAppToTaskbarInternal, app_user_model_id,
                                  channel, check_only, check_if_profiles_pinned,
                                  std::move(callback)));
    return;
  }

  // Wrap `callback` in a separate closure to record detailed success and
  // failure metrics.
  ResultMetricCallback pin_result_callback(base::BindOnce(
      [](PinResultCallback pin_callback, PinAppToTaskbarChannel channel,
         bool check_only, PinResultMetric result) {
        base::UmaHistogramEnumeration(check_only
                                          ? kShouldPinToTaskbarResultHistogram
                                          : kTaskbarPinResultHistogram,
                                      result);
        base::UmaHistogramEnumeration(
            check_only ? base::StrCat({kShouldPinToTaskbarResultHistogram, ".",
                                       kChannels[static_cast<int>(channel)]})
                       : base::StrCat({kTaskbarPinResultHistogram, ".",
                                       kChannels[static_cast<int>(channel)]}),
            result);
        std::move(pin_callback).Run(result == PinResultMetric::kSuccess);
      },
      std::move(callback), channel, check_only));

  if (!PinLimitedAccessFeatureAvailable()) {
    if (IsEligibleForPinnedList3Fallback(app_user_model_id) &&
        base::FeatureList::IsEnabled(kWin10TaskbarPinFallback)) {
      PinWithPinnedList3(check_only, check_if_profiles_pinned,
                         std::move(pin_result_callback));
      return;
    }
    std::move(pin_result_callback).Run(PinResultMetric::kFeatureNotAvailable);
    return;
  }

  // The rest of the flow needs the process App User Model ID set to
  // `app_user_model_id`, and only one flow may own it at a time.
  internal::RunWithProcessAppUserModelId(
      app_user_model_id,
      base::BindOnce(&PinWithLimitedAccessFeature, check_only,
                     check_if_profiles_pinned,
                     base::BindOnce(&internal::OnLimitedAccessFeatureResult,
                                    app_user_model_id, check_only,
                                    check_if_profiles_pinned,
                                    std::move(pin_result_callback))));
}

}  // namespace

BASE_FEATURE(kWin10TaskbarPinFallback, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kWin10TaskbarPinFallbackOnError,
             base::FEATURE_DISABLED_BY_DEFAULT);

bool PinLimitedAccessFeatureAvailable() {
  static constexpr wchar_t taskbar_api_token[] =
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
      L"InBNYixzyiUzivxj5T/HqA==";
#else
      L"ILzQYl3daXqTIyjmNj5xwg==";
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)
  return base::win::TryToUnlockLimitedAccessFeature(
      L"com.microsoft.windows.taskbar.pin", taskbar_api_token);
}

void ShouldOfferToPin(const std::wstring& app_user_model_id,
                      PinAppToTaskbarChannel channel,
                      bool check_if_profiles_pinned,
                      PinResultCallback callback) {
  auto callback_on_current_thread =
      base::BindPostTaskToCurrentDefault(std::move(callback), FROM_HERE);

  PinAppToTaskbarInternal(app_user_model_id, channel, /*check_only=*/true,
                          check_if_profiles_pinned,
                          std::move(callback_on_current_thread));
}

void PinAppToTaskbar(const std::wstring& app_user_model_id,
                     PinAppToTaskbarChannel channel,
                     PinResultCallback callback) {
  auto callback_on_current_thread =
      base::BindPostTaskToCurrentDefault(std::move(callback), FROM_HERE);

  PinAppToTaskbarInternal(app_user_model_id, channel, /*check_only=*/false,
                          /*check_if_profiles_pinned=*/false,
                          std::move(callback_on_current_thread));
}

namespace internal {

void RunWithProcessAppUserModelId(const std::wstring& app_user_model_id,
                                  PinFlowCallback flow) {
  if (!PinTaskRunnerManager::Get().RunsTasksInCurrentSequence()) {
    PinTaskRunnerManager::Get().PostTask(
        FROM_HERE, base::BindOnce(&RunWithProcessAppUserModelId,
                                  app_user_model_id, std::move(flow)));
    return;
  }

  // Another flow still owns the process App User Model ID. Wait for it rather
  // than overwriting the ID it is using.
  if (g_app_user_model_id_owned) {
    GetQueuedPinFlows().push_back({app_user_model_id, std::move(flow)});
    return;
  }

  StartPinFlow(app_user_model_id, std::move(flow));
}

// Checking this requires scanning taskbar shortcut directories because the
// Windows API to check whether an icon is pinned only works on icons with a
// corresponding Start Menu entry (which per-profile icons don't have).
bool IsAnyProfilePinnedToTaskbar() {
  return shell_integration::win::GetIsPinnedToTaskbar3State() ==
         shell_integration::win::IsPinnedToTaskbarResult::kPinned;
}

void OnLimitedAccessFeatureResult(const std::wstring& app_user_model_id,
                                  bool check_only,
                                  bool check_if_profiles_pinned,
                                  ResultMetricCallback callback,
                                  PinResultMetric result) {
  if (!IsRetryableWinRTError(result)) {
    std::move(callback).Run(result);
    return;
  }

  // Always post to `PinTaskRunnerManager` (even when already running on it) so
  // this executes after `ReleaseProcessAppUserModelId()` posted by
  // `PinWithLimitedAccessFeature()`, and so eligibility checks and
  // `PinWithPinnedList3()` always run on the COM STA pin sequence.
  PinTaskRunnerManager::Get().PostTask(
      FROM_HERE, base::BindOnce(&RetryWithPinnedList3OnError, app_user_model_id,
                                check_only, check_if_profiles_pinned, result,
                                std::move(callback)));
}

bool HasActivePinTaskRunnerForTesting() {
  return PinTaskRunnerManager::Get().HasActiveRunnerForTesting();  // IN-TEST
}

}  // namespace internal

}  // namespace browser_util
