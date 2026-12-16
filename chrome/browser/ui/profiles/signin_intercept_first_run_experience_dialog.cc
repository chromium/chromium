// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/profiles/signin_intercept_first_run_experience_dialog.h"

#include <string_view>

#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/enterprise/util/managed_browser_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search/background/ntp_custom_background_service.h"
#include "chrome/browser/search/background/ntp_custom_background_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/themes/theme_helper.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/profiles/profile_customization_synced_theme_waiter.h"
#include "chrome/browser/ui/toolbar/avatar_toolbar_iph_controller.h"
#include "chrome/browser/ui/views/profiles/profile_management_types.h"
#include "chrome/browser/ui/webui/signin/history_sync_optin_helper.h"
#include "chrome/browser/ui/webui/signin/history_sync_optin_service.h"
#include "chrome/browser/ui/webui/signin/history_sync_optin_service_factory.h"
#include "chrome/browser/ui/webui/signin/profile_customization_ui.h"
#include "chrome/browser/ui/webui/signin/signin_url_utils.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/signin_metrics.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/mojom/themes.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace {

bool HasCustomTheme(Profile* profile, ThemeService* theme_service) {
  NtpCustomBackgroundService* ntp_custom_background_service =
      NtpCustomBackgroundServiceFactory::GetForProfile(profile);
  return theme_service->GetThemeID() != ThemeHelper::kDefaultThemeID ||
         // Checked separately because grayscale theme also uses
         // `kDefaultThemeID`.
         theme_service->GetIsGrayscale() ||
         // Checked separately because a custom NTP background can be set with
         // `kDefaultThemeID`.
         (ntp_custom_background_service &&
          ntp_custom_background_service->GetCustomBackground().has_value());
}

}  // namespace

// Delegate class for the History Sync Optin Helper.
class SigninInterceptFirstRunExperienceDialog::
    InterceptHistorySyncOptinHelperDelegate
    : public HistorySyncOptinHelper::Delegate {
 public:
  explicit InterceptHistorySyncOptinHelperDelegate(
      base::WeakPtr<SigninInterceptFirstRunExperienceDialog> dialog);
  ~InterceptHistorySyncOptinHelperDelegate() override;

  // HistorySyncOptinHelper::Delegate:
  void ShowHistorySyncOptinScreen(
      Profile* profile,
      HistorySyncOptinHelper::FlowCompletedCallback callback) override;
  void ShowAccountManagementScreen(
      signin::SigninChoiceCallback on_account_management_screen_closed)
      override;
  void FinishFlowWithoutHistorySyncOptin() override;

  HistorySyncOptinHelper::FlowCompletedCallback
  MoveHistorySyncOptinCompletionCallback();

  base::WeakPtr<SigninInterceptFirstRunExperienceDialog::
                    InterceptHistorySyncOptinHelperDelegate>
  GetWeakPtr();

 private:
  void OnHistorySyncOptinStepFinished(
      Step current_step,
      HistorySyncOptinHelper::ScreenChoiceResult screen_choice_result);

  const base::WeakPtr<SigninInterceptFirstRunExperienceDialog> dialog_;

  HistorySyncOptinHelper::FlowCompletedCallback
      history_sync_optin_completion_callback_;

  base::WeakPtrFactory<InterceptHistorySyncOptinHelperDelegate>
      weak_ptr_factory_{this};
};

SigninInterceptFirstRunExperienceDialog::
    InterceptHistorySyncOptinHelperDelegate::
        InterceptHistorySyncOptinHelperDelegate(
            base::WeakPtr<SigninInterceptFirstRunExperienceDialog> dialog)
    : dialog_(std::move(dialog)) {}

SigninInterceptFirstRunExperienceDialog::
    InterceptHistorySyncOptinHelperDelegate::
        ~InterceptHistorySyncOptinHelperDelegate() = default;

void SigninInterceptFirstRunExperienceDialog::
    InterceptHistorySyncOptinHelperDelegate::ShowAccountManagementScreen(
        signin::SigninChoiceCallback on_account_management_screen_closed) {
  // This flow marks the management as approved and does not invoke this
  // method.
  NOTREACHED();
}

void SigninInterceptFirstRunExperienceDialog::
    InterceptHistorySyncOptinHelperDelegate::
        FinishFlowWithoutHistorySyncOptin() {
  OnHistorySyncOptinStepFinished(
      Step::kStartHistorySyncOptin,
      HistorySyncOptinHelper::ScreenChoiceResult::kScreenSkipped);
}

void SigninInterceptFirstRunExperienceDialog::
    InterceptHistorySyncOptinHelperDelegate::ShowHistorySyncOptinScreen(
        Profile* profile,
        HistorySyncOptinHelper::FlowCompletedCallback
            history_sync_optin_flow_completed_callback) {
  if (!dialog_) {
    std::move(history_sync_optin_flow_completed_callback.value())
        .Run(HistorySyncOptinHelper::ScreenChoiceResult::kScreenSkipped);
    return;
  }
  CHECK(profile);
  CHECK(!history_sync_optin_flow_completed_callback->is_null());

  PrefService* local_state = g_browser_process->local_state();
  if (dialog_->options_.is_forced_intercept ||
      (local_state && !local_state->GetBoolean(prefs::kPromotionsEnabled))) {
    // Don't show the history sync promo if
    // - the user went through the forced interception, or
    // - promotional tabs, or promotions in general, are disabled by policy.
    // Executing this callback moves the current flow to the next `Step`.
    std::move(history_sync_optin_flow_completed_callback.value())
        .Run(HistorySyncOptinHelper::ScreenChoiceResult::kScreenSkipped);
    OnHistorySyncOptinStepFinished(
        Step::kStartHistorySyncOptin,
        HistorySyncOptinHelper::ScreenChoiceResult::kScreenSkipped);
    return;
  }

  auto do_next_step_callback =
      HistorySyncOptinHelper::FlowCompletedCallback(base::BindOnce(
          &SigninInterceptFirstRunExperienceDialog::
              InterceptHistorySyncOptinHelperDelegate::
                  OnHistorySyncOptinStepFinished,
          weak_ptr_factory_.GetWeakPtr(), Step::kShowHistorySyncScreen));

  auto record_history_sync_optin_choice_callback =
      HistorySyncOptinHelper::FlowCompletedCallback(base::BindOnce(
          [](base::WeakPtr<SigninInterceptFirstRunExperienceDialog> dialog,
             HistorySyncOptinHelper::ScreenChoiceResult screen_choice_result) {
            if (!dialog) {
              return;
            }
            switch (screen_choice_result) {
              case HistorySyncOptinHelper::ScreenChoiceResult::kAccepted:
                dialog->RecordDialogEvent(DialogEvent::kHistorySyncOptinAccept);
                break;
              case HistorySyncOptinHelper::ScreenChoiceResult::kDeclined:
                dialog->RecordDialogEvent(DialogEvent::kHistorySyncOptinReject);
                break;
              case HistorySyncOptinHelper::ScreenChoiceResult::kScreenSkipped:
              case HistorySyncOptinHelper::ScreenChoiceResult::kDismissed:
                break;
            }
          },
          dialog_));

  std::vector<HistorySyncOptinHelper::FlowCompletedCallback> callbacks;
  callbacks.emplace_back(std::move(history_sync_optin_flow_completed_callback));
  callbacks.emplace_back(std::move(record_history_sync_optin_choice_callback));
  callbacks.emplace_back(std::move(do_next_step_callback));

  history_sync_optin_completion_callback_ =
      CombineCallbacks<HistorySyncOptinHelper::FlowCompletedCallback,
                       HistorySyncOptinHelper::ScreenChoiceResult>(
          std::move(callbacks));
  dialog_->DoNextStep(Step::kStartHistorySyncOptin,
                      Step::kShowHistorySyncScreen);
}

void SigninInterceptFirstRunExperienceDialog::
    InterceptHistorySyncOptinHelperDelegate::OnHistorySyncOptinStepFinished(
        Step current_step,
        HistorySyncOptinHelper::ScreenChoiceResult screen_choice_result) {
  Step next_step;
  switch (screen_choice_result) {
    case HistorySyncOptinHelper::ScreenChoiceResult::kAccepted:
    case HistorySyncOptinHelper::ScreenChoiceResult::kDeclined:
    case HistorySyncOptinHelper::ScreenChoiceResult::kScreenSkipped:
      next_step = Step::kWaitForSyncedTheme;
      break;
    case HistorySyncOptinHelper::ScreenChoiceResult::kDismissed:
      next_step = Step::kCloseModal;
      break;
  }
  if (dialog_) {
    dialog_->DoNextStep(current_step, next_step);
  }
}

HistorySyncOptinHelper::FlowCompletedCallback
SigninInterceptFirstRunExperienceDialog::
    InterceptHistorySyncOptinHelperDelegate::
        MoveHistorySyncOptinCompletionCallback() {
  CHECK(!history_sync_optin_completion_callback_->is_null());
  return std::move(history_sync_optin_completion_callback_);
}

base::WeakPtr<SigninInterceptFirstRunExperienceDialog::
                  InterceptHistorySyncOptinHelperDelegate>
SigninInterceptFirstRunExperienceDialog::
    InterceptHistorySyncOptinHelperDelegate::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

SigninInterceptFirstRunExperienceDialog::
    SigninInterceptFirstRunExperienceDialog(
        BrowserWindowInterface* browser,
        const CoreAccountId& account_id,
        signin_metrics::AccessPoint access_point,
        const SigninInterceptFirstRunExperienceOptions& options,
        base::OnceClosure on_close_callback)
    : SigninModalDialog(std::move(on_close_callback)),
      browser_(browser),
      account_id_(account_id),
      access_point_(access_point),
      options_(options) {
  // This is a brand new profile. There should be no enterprise confirmation
  // screens offering the option to create another profile. This class handles
  // management.
  auto_accept_management_ =
      enterprise_util::EnabledAutomaticManagementDisclaimerAcceptanceUntilReset(
          browser_->GetProfile());
}

void SigninInterceptFirstRunExperienceDialog::Show() {
  RecordDialogEvent(DialogEvent::kStart);
  Step next_step = options_.skip_history_sync_optin
                       ? Step::kWaitForSyncedTheme
                       : Step::kStartHistorySyncOptin;
  DoNextStep(Step::kStart, next_step);
}

SigninInterceptFirstRunExperienceDialog::
    ~SigninInterceptFirstRunExperienceDialog() = default;

void SigninInterceptFirstRunExperienceDialog::CloseModalDialog() {
  if (dialog_delegate_) {
    // Delegate will notify `this` when modal signin is closed.
    dialog_delegate_->CloseModalSignin();
  } else {
    // No dialog is displayed yet, so close `this` directly.
    OnModalDialogClosed();
  }
}
void SigninInterceptFirstRunExperienceDialog::ResizeNativeView(int height) {
  CHECK(dialog_delegate_, base::NotFatalUntil::M162);
  dialog_delegate_->ResizeNativeView(height);
}

content::WebContents*
SigninInterceptFirstRunExperienceDialog::GetModalDialogWebContentsForTesting() {
  return dialog_delegate_ ? dialog_delegate_->GetWebContents() : nullptr;
}

void SigninInterceptFirstRunExperienceDialog::OnModalDialogClosed() {
  CHECK(!dialog_delegate_ ||
            dialog_delegate_observation_.IsObservingSource(dialog_delegate_),
        base::NotFatalUntil::M162);
  dialog_delegate_observation_.Reset();
  dialog_delegate_ = nullptr;
  NotifyModalDialogClosed();
}

void SigninInterceptFirstRunExperienceDialog::DoNextStep(
    Step expected_current_step,
    Step step) {
  CHECK_EQ(expected_current_step, current_step_, base::NotFatalUntil::M162);
  // Going to a previous step is not allowed.
  CHECK_GT(step, current_step_, base::NotFatalUntil::M162);
  current_step_ = step;

  switch (step) {
    case Step::kStart:
      NOTREACHED();
    case Step::kStartHistorySyncOptin:
      DoStartHistorySync();
      return;
    case Step::kShowHistorySyncScreen:
      DoShowHistorySyncOptin();
      return;
    case Step::kWaitForSyncedTheme:
      DoWaitForSyncedTheme();
      return;
    case Step::kProfileCustomization:
      DoProfileCustomization();
      return;
    case Step::kCloseModal:
      DoCloseModal();
      return;
  }
}

void SigninInterceptFirstRunExperienceDialog::DoStartHistorySync() {
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(browser_->GetProfile());
  CHECK(identity_manager);
  auto extended_account_info =
      identity_manager->FindExtendedAccountInfoByAccountId(account_id_);
  auto history_sync_optin_delegate =
      std::make_unique<InterceptHistorySyncOptinHelperDelegate>(
          weak_ptr_factory_.GetWeakPtr());
  history_sync_optin_delegate_ = history_sync_optin_delegate->GetWeakPtr();
  auto* history_sync_optin_service =
      HistorySyncOptinServiceFactory::GetForProfile(browser_->GetProfile());
  CHECK(history_sync_optin_service);
  history_sync_optin_service->StartHistorySyncOptinFlow(
      extended_account_info, std::move(history_sync_optin_delegate),
      access_point_);
}

void SigninInterceptFirstRunExperienceDialog::DoShowHistorySyncOptin() {
  RecordDialogEvent(DialogEvent::kShowHistorySyncOptinScreen);
  CHECK(history_sync_optin_delegate_);
  SetDialogDelegate(
      SigninViewControllerDelegate::CreateSyncHistoryOptInDelegate(
          browser_, /*should_close_modal_dialog=*/false,
          HistorySyncOptinLaunchContext::kModal,
          history_sync_optin_delegate_
              ->MoveHistorySyncOptinCompletionCallback()));
  PreloadProfileCustomizationUI();
}

void SigninInterceptFirstRunExperienceDialog::DoWaitForSyncedTheme() {
  synced_theme_waiter_ =
      std::make_unique<ProfileCustomizationSyncedThemeWaiter>(
          SyncServiceFactory::GetForProfile(browser_->GetProfile()),
          ThemeServiceFactory::GetForProfile(browser_->GetProfile()),
          base::BindOnce(
              &SigninInterceptFirstRunExperienceDialog::OnSyncedThemeReady,
              // Unretained() is fine because `this` owns `synced_theme_waiter_`
              base::Unretained(this)));
  synced_theme_waiter_->Run();
}

void SigninInterceptFirstRunExperienceDialog::DoProfileCustomization() {
  // Don't show the customization bubble if a valid policy theme is set.
  if (ThemeServiceFactory::GetForProfile(browser_->GetProfile())
          ->UsingPolicyTheme()) {
    // Show the profile switch IPH that is normally shown after the
    // customization bubble.
    DoNextStep(Step::kProfileCustomization, Step::kCloseModal);
    return;
  }

  RecordDialogEvent(DialogEvent::kShowProfileCustomization);
  if (!dialog_delegate_) {
    // Modal dialog doesn't exist yet, create a new one. The delegate closes
    // itself and handles `show_profile_switch_iph` after running the callback.
    SetDialogDelegate(
        SigninViewControllerDelegate::CreateProfileCustomizationDelegate(
            browser_, ProfileCustomizationStyle::kSignedInProfileCreation,
            // TODO(crbug.com/351333491) Clarify if we want the IPH when a new
            // profile is created following a context-signin.
            /*show_supervised_user_iph=*/false,
            /*show_profile_switch_iph=*/options_.show_profile_switch_iph,
            base::BindOnce(&SigninInterceptFirstRunExperienceDialog::
                               RecordProfileCustomizationResult,
                           weak_ptr_factory_.GetWeakPtr())));
    return;
  }

  CHECK(profile_customization_preloaded_contents_, base::NotFatalUntil::M162);
  dialog_delegate_->SetWebContents(
      profile_customization_preloaded_contents_.get());
  dialog_delegate_->ResizeNativeView(ProfileCustomizationUI::kPreferredHeight);
}

void SigninInterceptFirstRunExperienceDialog::DoCloseModal() {
  if (options_.show_profile_switch_iph) {
    AvatarToolbarIphController::From(browser_)->MaybeShowProfileSwitchIPH();
  }
  CloseModalDialog();
}

void SigninInterceptFirstRunExperienceDialog::RecordDialogEvent(
    DialogEvent event) const {
  std::string_view histogram_name;
  switch (access_point_) {
    case signin_metrics::AccessPoint::kSigninInterceptFirstRunExperience:
      histogram_name = "Signin.Intercept.FRE.Event";
      break;
    case signin_metrics::AccessPoint::kAccountSwitchingPromo:
      histogram_name = "Signin.AccountSwitchingPromo.FRE.Event";
      break;
    default:
      NOTREACHED() << "Unsupported access point for FRE dialog metrics: "
                   << static_cast<int>(access_point_);
  }
  base::UmaHistogramEnumeration(histogram_name, event);
}

void SigninInterceptFirstRunExperienceDialog::RecordProfileCustomizationResult(
    ProfileCustomizationHandler::CustomizationResult customization_result)
    const {
  switch (customization_result) {
    case ProfileCustomizationHandler::CustomizationResult::kDone:
      RecordDialogEvent(DialogEvent::kProfileCustomizationClickDone);
      break;
    case ProfileCustomizationHandler::CustomizationResult::kSkip:
      RecordDialogEvent(DialogEvent::kProfileCustomizationClickSkip);
      break;
  }
}

void SigninInterceptFirstRunExperienceDialog::SetDialogDelegate(
    SigninViewControllerDelegate* delegate) {
  CHECK(!dialog_delegate_, base::NotFatalUntil::M162);
  CHECK(!dialog_delegate_observation_.IsObserving(), base::NotFatalUntil::M162);
  dialog_delegate_ = delegate;
  dialog_delegate_observation_.Observe(dialog_delegate_);
}

void SigninInterceptFirstRunExperienceDialog::PreloadProfileCustomizationUI() {
  profile_customization_preloaded_contents_ =
      content::WebContents::Create(content::WebContents::CreateParams(
          browser_->GetProfile(),
          content::SiteInstance::Create(browser_->GetProfile())));
  profile_customization_preloaded_contents_->GetController().LoadURL(
      AppendProfileCustomizationQueryParams(
          GURL(chrome::kChromeUIProfileCustomizationURL),
          ProfileCustomizationStyle::kSignedInProfileCreation),
      content::Referrer(), ui::PAGE_TRANSITION_AUTO_TOPLEVEL, std::string());
  ProfileCustomizationUI* web_ui =
      profile_customization_preloaded_contents_->GetWebUI()
          ->GetController()
          ->GetAs<ProfileCustomizationUI>();
  CHECK(web_ui, base::NotFatalUntil::M162);
  web_ui->Initialize(
      base::BindOnce(&SigninInterceptFirstRunExperienceDialog::
                         ProfileCustomizationCloseOnCompletion,
                     // Unretained is fine because `this` owns the web contents.
                     base::Unretained(this)));
}

void SigninInterceptFirstRunExperienceDialog::MaybeApplyDefaultProfileColor(
    ThemeService* theme_service) {
  if (options_.default_profile_color.has_value() &&
      !theme_service->UsingPolicyTheme() &&
      !HasCustomTheme(browser_->GetProfile(), theme_service)) {
    theme_service->SetUserColorAndBrowserColorVariant(
        *options_.default_profile_color,
        ui::mojom::BrowserColorVariant::kTonalSpot);
  }
}

void SigninInterceptFirstRunExperienceDialog::OnSyncedThemeReady(
    ProfileCustomizationSyncedThemeWaiter::Outcome outcome) {
  synced_theme_waiter_.reset();
  Profile* profile = browser_->GetProfile();
  ThemeService* theme_service = ThemeServiceFactory::GetForProfile(profile);
  Step next_step;
  switch (outcome) {
    case ProfileCustomizationSyncedThemeWaiter::Outcome::kSyncSuccess:
      if (options_.skip_profile_customization_if_synced_theme &&
          HasCustomTheme(profile, theme_service)) {
        next_step = Step::kCloseModal;
      } else {
        MaybeApplyDefaultProfileColor(theme_service);
        next_step = Step::kProfileCustomization;
      }
      break;
    case ProfileCustomizationSyncedThemeWaiter::Outcome::kSyncCannotStart:
      MaybeApplyDefaultProfileColor(theme_service);
      next_step = Step::kProfileCustomization;
      break;
    case ProfileCustomizationSyncedThemeWaiter::Outcome::
        kSyncPassphraseRequired:
    case ProfileCustomizationSyncedThemeWaiter::Outcome::kTimeout:
      next_step = Step::kCloseModal;
      break;
  }
  DoNextStep(Step::kWaitForSyncedTheme, next_step);
}

void SigninInterceptFirstRunExperienceDialog::
    ProfileCustomizationCloseOnCompletion(
        ProfileCustomizationHandler::CustomizationResult customization_result) {
  RecordProfileCustomizationResult(customization_result);
  DoNextStep(Step::kProfileCustomization, Step::kCloseModal);
}
