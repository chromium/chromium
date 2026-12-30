// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/default_browser/default_browser_manager.h"

#include <algorithm>
#include <array>
#include <memory>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/types/pass_key.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/default_browser/default_browser_features.h"
#include "chrome/browser/default_browser/default_browser_metrics.h"
#include "chrome/browser/default_browser/default_browser_monitor.h"
#include "chrome/browser/default_browser/default_browser_notification_observer.h"
#include "chrome/browser/default_browser/setters/default_browser_annotated_shell_integration_setter.h"
#include "chrome/browser/default_browser/setters/default_browser_visual_guided_setter.h"
#include "chrome/browser/default_browser/setters/shell_integration_default_browser_setter.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/shell_integration.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/hats/hats_service.h"
#include "chrome/browser/ui/hats/hats_service_factory.h"
#include "chrome/browser/ui/hats/survey_config.h"
#include "chrome/browser/ui/toasts/api/toast_id.h"
#include "chrome/browser/ui/toasts/toast_controller.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_WIN)
#include "base/base_paths.h"
#include "base/files/file_path.h"
#include "base/path_service.h"
#include "base/win/registry.h"
#include "chrome/installer/util/shell_util.h"
#endif  // BUILDFLAG(IS_WIN)

namespace default_browser {

namespace {

class ShellDelegateImpl : public DefaultBrowserManager::ShellDelegate {
 public:
  ShellDelegateImpl() = default;
  ~ShellDelegateImpl() override = default;
  ShellDelegateImpl(const ShellDelegateImpl&) = delete;
  ShellDelegateImpl& operator=(const ShellDelegateImpl&) = delete;

  void StartCheckIsDefault(
      shell_integration::DefaultWebClientWorkerCallback callback) override {
    auto worker =
        base::MakeRefCounted<shell_integration::DefaultBrowserWorker>();
    worker->StartCheckIsDefault(std::move(callback));
  }

#if BUILDFLAG(IS_WIN)
  void StartCheckDefaultClientProgId(
      const GURL& scheme,
      base::OnceCallback<void(const std::u16string&)> callback) override {
    auto worker =
        base::MakeRefCounted<shell_integration::DefaultSchemeClientWorker>(
            scheme);
    worker->StartCheckIsDefaultAndGetDefaultClientProgId(base::BindOnce(
        [](base::OnceCallback<void(const std::u16string&)>
               prog_id_handle_callback,
           shell_integration::DefaultWebClientState,
           const std::u16string& prog_id) {
          std::move(prog_id_handle_callback).Run(prog_id);
        },
        std::move(callback)));
  }

  void ShowMakeChromeDefaultSystemUI(
      base::OnceCallback<void(bool)> callback) override {
    // Querying base::FILE_EXE and launching the Settings shell URI may block,
    // so run it off the UI thread.
    base::ThreadPool::CreateCOMSTATaskRunner(
        {base::MayBlock(), base::TaskPriority::USER_VISIBLE})
        ->PostTaskAndReplyWithResult(
            FROM_HERE, base::BindOnce([]() {
              base::FilePath chrome_exe;
              return base::PathService::Get(base::FILE_EXE, &chrome_exe) &&
                     ShellUtil::ShowMakeChromeDefaultSystemUI(chrome_exe);
            }),
            std::move(callback));
  }
#endif  // BUILDFLAG(IS_WIN)
};

// UMA enum for logging browser state validation result.
//
// LINT.IfChange(DefaultBrowserStateValidationResult)
enum class DefaultBrowserStateValidationResult {
  kTruePositive = 0,
  kTrueNegative = 1,
  kFalsePositive = 2,
  kFalseNegative = 3,
  kMaxValue = kFalseNegative
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/ui/enums.xml:DefaultBrowserStateValidationResult)

// LINT.IfChange(DefaultBrowserHatsPsdFields)
constexpr char kHatsPromptSurfacePsd[] = "Prompt surface";
constexpr char kHatsSetterTypePsd[] = "Setter type";
constexpr char kHatsDismissCountPsd[] = "Dismiss count";
// LINT.ThenChange(//chrome/browser/ui/hats/survey_config.cc:DefaultBrowserHatsPsdFields)

#if BUILDFLAG(IS_WIN)
constexpr wchar_t kHttpUserChoiceKeyPath[] =
    L"Software\\Microsoft\\Windows\\Shell\\Associations\\UrlAssociations\\htt"
    L"p\\UserChoice";

std::wstring GetProgIdFromRegistry(const wchar_t user_choice_path[]) {
  const wchar_t kProgIdEntryName[] = L"ProgId";

  base::win::RegKey key;
  std::wstring prog_id;

  // First, check the current user's choice.
  if (key.Open(HKEY_CURRENT_USER, user_choice_path, KEY_READ) ==
      ERROR_SUCCESS) {
    if (key.ReadValue(kProgIdEntryName, &prog_id) == ERROR_SUCCESS) {
      return prog_id;
    }
  }
  return L"";
}

// Returns whether a give program ID belongs to Chrome.
constexpr bool IsProgIdChrome(const std::u16string& prog_id) {
  constexpr std::array<std::u16string_view, 5> kChromeProgIds = {
      u"ChromeHTML", u"ChromeBHTML", u"ChromeDHTML", u"ChromeSSHTM",
      u"ChromiumHTM"};

  return std::find(kChromeProgIds.begin(), kChromeProgIds.end(), prog_id) !=
         kChromeProgIds.end();
}

// Reports whether the default browser state matches the current default program
// ID for HTTP.
void CompareHttpProgIdWithDefaultState(DefaultBrowserState default_state,
                                       const std::string_view histogram_name,
                                       const std::u16string& http_prog_id) {
  CHECK(default_state == shell_integration::IS_DEFAULT ||
        default_state == shell_integration::NOT_DEFAULT);
  const bool is_http_prog_id_chrome = IsProgIdChrome(http_prog_id);
  const bool is_default = default_state == shell_integration::IS_DEFAULT;

  DefaultBrowserStateValidationResult result;
  if (is_default && is_http_prog_id_chrome) {
    result = DefaultBrowserStateValidationResult::kTruePositive;
  } else if (!is_default && !is_http_prog_id_chrome) {
    result = DefaultBrowserStateValidationResult::kTrueNegative;
  } else if (is_default && !is_http_prog_id_chrome) {
    result = DefaultBrowserStateValidationResult::kFalsePositive;
  } else {
    result = DefaultBrowserStateValidationResult::kFalseNegative;
  }

  base::UmaHistogramEnumeration(histogram_name, result);
}
#endif  // BUILDFLAG(IS_WIN)

}  // namespace

DefaultBrowserManager::ShellDelegate::~ShellDelegate() = default;

DEFINE_USER_DATA(DefaultBrowserManager);

DefaultBrowserManager::DefaultBrowserManager(
    BrowserProcess* browser_process,
    std::unique_ptr<ShellDelegate> shell_delegate,
    ProfileProviderCallback profile_provider_callback,
    std::unique_ptr<DefaultBrowserMonitor> monitor,
    SetterFactory setter_factory)
    : shell_delegate_(std::move(shell_delegate)),
      profile_provider_callback_(std::move(profile_provider_callback)),
      scoped_unowned_user_data_(browser_process->GetUnownedUserDataHost(),
                                *this) {
  CHECK(!profile_provider_callback_.is_null());
  monitor_ =
      monitor ? std::move(monitor) : std::make_unique<DefaultBrowserMonitor>();
  setter_factory_ =
      setter_factory ? std::move(setter_factory)
                     : base::BindRepeating(&DefaultBrowserManager::CreateSetter,
                                           base::Unretained(this));

  monitor_subscription_ = monitor_->RegisterDefaultBrowserChanged(
      base::BindRepeating(&DefaultBrowserManager::OnMonitorDetectedChange,
                          base::Unretained(this)));
  if (IsDefaultBrowserChangedOsNotificationEnabled()) {
    notification_observer_ =
        std::make_unique<DefaultBrowserNotificationObserver>(
            base::BindOnce(
                &DefaultBrowserManager::RegisterDefaultBrowserChanged,
                base::Unretained(this)),
            base::BindOnce(&DefaultBrowserManager::GetDefaultBrowserState,
                           base::Unretained(this)),
            *this);
  }
}

DefaultBrowserManager::~DefaultBrowserManager() = default;

// static
DefaultBrowserManager* DefaultBrowserManager::From(
    BrowserProcess* browser_process) {
  return browser_process ? Get(browser_process->GetUnownedUserDataHost())
                         : nullptr;
}

// static
std::unique_ptr<DefaultBrowserManager::ShellDelegate>
DefaultBrowserManager::CreateDefaultDelegate() {
  return std::make_unique<ShellDelegateImpl>();
}

std::unique_ptr<DefaultBrowserController>
DefaultBrowserManager::CreateControllerFor(
    DefaultBrowserEntrypointType entrypoint) {
  return std::make_unique<DefaultBrowserController>(
      *this, GetDefaultBrowserSetterType(), entrypoint);
}

void DefaultBrowserManager::RunSetter(
    base::PassKey<DefaultBrowserController>,
    DefaultBrowserSetterType setter_type,
    DefaultBrowserEntrypointType ui_entrypoint,
    const DefaultBrowserSetter::ExecuteParams& params,
    DefaultBrowserControllerCompletionCallback callback) {
  CHECK(callback);
  if (current_run_) {
    // The user accepted again before the previous run finished.
    auto previous_run = std::exchange(current_run_, std::nullopt);
    RecordSetterResult(previous_run->ui_entrypoint,
                       previous_run->setter->GetType(), /*success=*/false,
                       base::TimeDelta());
  }

  std::unique_ptr<DefaultBrowserSetter> setter =
      setter_factory_.Run(setter_type);
  CHECK(setter);
  DefaultBrowserSetter* setter_ptr = setter.get();
  current_run_.emplace(std::move(setter), ui_entrypoint, base::TimeTicks::Now(),
                       std::move(callback));
  setter_ptr->Execute(base::BindOnce(&DefaultBrowserManager::OnSetterComplete,
                                     weak_ptr_factory_.GetWeakPtr()),
                      params);
}

std::unique_ptr<DefaultBrowserSetter> DefaultBrowserManager::CreateSetter(
    DefaultBrowserSetterType setter_type) {
  switch (setter_type) {
    case DefaultBrowserSetterType::kShellIntegration:
      return std::make_unique<ShellIntegrationDefaultBrowserSetter>();
    case DefaultBrowserSetterType::kVisualGuide:
      return std::make_unique<DefaultBrowserVisualGuidedSetter>(GetProfile());
    case DefaultBrowserSetterType::kAnnotatedShellIntegration:
      return std::make_unique<DefaultBrowserAnnotatedShellIntegrationSetter>();
  }
  NOTREACHED();
}

void DefaultBrowserManager::OnSetterComplete(DefaultBrowserState state) {
  CHECK(current_run_);
  const DefaultBrowserEntrypointType ui_entrypoint =
      current_run_->ui_entrypoint;
  const DefaultBrowserSetterType setter_type = current_run_->setter->GetType();
  const base::TimeDelta elapsed =
      base::TimeTicks::Now() - current_run_->start_time;
  DefaultBrowserControllerCompletionCallback callback =
      std::move(current_run_->callback);
  current_run_.reset();

  HandleSetterResult(ui_entrypoint, setter_type, elapsed, state);
  std::move(callback).Run(state);
}

Profile& DefaultBrowserManager::GetProfile() {
  return *profile_provider_callback_.Run();
}

void DefaultBrowserManager::GetDefaultBrowserState(
    DefaultBrowserCheckCompletionCallback callback) {
  shell_delegate_->StartCheckIsDefault(
      base::BindOnce(&DefaultBrowserManager::OnDefaultBrowserCheckResult,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

#if BUILDFLAG(IS_WIN)
void DefaultBrowserManager::ShowMakeChromeDefaultSystemUI(
    base::OnceCallback<void(bool)> callback) {
  shell_delegate_->ShowMakeChromeDefaultSystemUI(std::move(callback));
}
#endif  // BUILDFLAG(IS_WIN)

void DefaultBrowserManager::OnDefaultBrowserCheckResult(
    DefaultBrowserCheckCompletionCallback callback,
    DefaultBrowserState default_state) {
  if (default_state == shell_integration::IS_DEFAULT ||
      default_state == shell_integration::NOT_DEFAULT) {
    if (IsPerformDefaultBrowserCheckValidationsEnabled()) {
      PerformDefaultBrowserCheckValidations(default_state);
    }
  }

  std::move(callback).Run(default_state);
}

void DefaultBrowserManager::PerformDefaultBrowserCheckValidations(
    DefaultBrowserState default_state) {
#if BUILDFLAG(IS_WIN)
  shell_delegate_->StartCheckDefaultClientProgId(
      GURL("http://"),
      base::BindOnce(&CompareHttpProgIdWithDefaultState, default_state,
                     "DefaultBrowser.HttpProgIdAssocValidationResult"));
  base::ThreadPool::PostTask(
      FROM_HERE, {base::TaskPriority::BEST_EFFORT, base::MayBlock()},
      base::BindOnce(
          [](DefaultBrowserState default_state) {
            std::wstring prog_id_from_registry =
                GetProgIdFromRegistry(kHttpUserChoiceKeyPath);
            CompareHttpProgIdWithDefaultState(
                default_state,
                "DefaultBrowser.HttpProgIdRegistryValidationResult",
                base::WideToUTF16(prog_id_from_registry));
          },
          default_state));
#endif  // BUILDFLAG(IS_WIN)
}

base::CallbackListSubscription
DefaultBrowserManager::RegisterDefaultBrowserChanged(
    DefaultBrowserChangedCallback callback) {
  if (monitor_) {
    monitor_->StartMonitor();
  }
  return observers_.Add(std::move(callback));
}

void DefaultBrowserManager::OnMonitorDetectedChange() {
  GetDefaultBrowserState(base::BindOnce(&DefaultBrowserManager::NotifyObservers,
                                        weak_ptr_factory_.GetWeakPtr()));
}

void DefaultBrowserManager::NotifyObservers(DefaultBrowserState state) {
  observers_.Notify(state);
}

void DefaultBrowserManager::HandleSetterResult(
    DefaultBrowserEntrypointType ui_entrypoint,
    DefaultBrowserSetterType setter_type,
    base::TimeDelta duration,
    DefaultBrowserState state) {
  const bool success = state == DefaultBrowserState::IS_DEFAULT;
  RecordSetterResult(ui_entrypoint, setter_type, success, duration);

  if (success) {
    if (BrowserWindowInterface* browser =
            GlobalBrowserCollection::GetInstance()->GetLastActiveBrowser()) {
      if (ToastController* toast_controller = ToastController::From(browser)) {
        toast_controller->MaybeShowToast(
            ToastParams(ToastId::kDefaultBrowserUpdateSuccess));
      }
    }
  } else {
    TrackTimeAfterSetterFailure(ui_entrypoint, setter_type);
    MaybeLaunchHatsSurvey(ui_entrypoint, setter_type);
  }
}

void DefaultBrowserManager::TrackTimeAfterSetterFailure(
    DefaultBrowserEntrypointType entrypoint,
    DefaultBrowserSetterType setter) {
  tracker_subscription_ = {};
  tracker_ =
      std::make_unique<TimeAfterSetterFailureTracker>(entrypoint, setter);

  tracker_subscription_ = RegisterDefaultBrowserChanged(base::BindRepeating(
      &DefaultBrowserManager::OnDefaultBrowserStateChangedForTracker,
      weak_ptr_factory_.GetWeakPtr()));

  GetDefaultBrowserState(base::BindOnce(
      &DefaultBrowserManager::OnDefaultBrowserStateChangedForTracker,
      weak_ptr_factory_.GetWeakPtr()));
}

void DefaultBrowserManager::OnDefaultBrowserStateChangedForTracker(
    DefaultBrowserState state) {
  if (tracker_ && state == DefaultBrowserState::IS_DEFAULT) {
    tracker_->OnDefaultBrowserSet();
    tracker_subscription_ = {};
    tracker_.reset();
  }
}

void DefaultBrowserManager::MaybeLaunchHatsSurvey(
    DefaultBrowserEntrypointType entrypoint,
    DefaultBrowserSetterType setter) {
  if (!base::FeatureList::IsEnabled(
          features::kHappinessTrackingSurveysForDesktopDefaultBrowser)) {
    return;
  }

  Profile* const profile = profile_provider_callback_.Run();
  if (!profile) {
    return;
  }

  HatsService* const hats_service =
      HatsServiceFactory::GetForProfile(profile, /*create_if_necessary=*/true);
  if (!hats_service) {
    return;
  }

  const int dismiss_count = g_browser_process->local_state()->GetInteger(
      prefs::kDefaultBrowserDeclinedCount);

  hats_service->LaunchSurvey(
      kHatsSurveyTriggerDefaultBrowser, base::DoNothing(), base::DoNothing(),
      /*product_specific_bits_data=*/{},
      {{kHatsPromptSurfacePsd, UiEntrypointTypeToString(entrypoint)},
       {kHatsSetterTypePsd, SetterTypeToString(setter)},
       {kHatsDismissCountPsd, base::NumberToString(dismiss_count)}});
}

}  // namespace default_browser
