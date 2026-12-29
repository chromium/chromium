// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_PROFILES_SIGNIN_INTERCEPT_FIRST_RUN_EXPERIENCE_DIALOG_H_
#define CHROME_BROWSER_UI_PROFILES_SIGNIN_INTERCEPT_FIRST_RUN_EXPERIENCE_DIALOG_H_

#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/ui/profiles/profile_customization_synced_theme_waiter.h"
#include "chrome/browser/ui/profiles/signin_intercept_first_run_experience_options.h"
#include "chrome/browser/ui/signin/signin_modal_dialog.h"
#include "chrome/browser/ui/signin/signin_view_controller_delegate.h"
#include "chrome/browser/ui/webui/signin/profile_customization_handler.h"
#include "components/signin/public/base/signin_metrics.h"
#include "google_apis/gaia/core_account_id.h"

class BrowserWindowInterface;
class ThemeService;

// First run experience modal dialog shown after the user created a new profile
// through the signin interception.
//
// First run consists of the following steps in order:
// - History sync opt-in, if history sync can be enabled for this account
// - Profile customization, if profile theme isn't overridden by a policy
// - Profile switching IPH (outside of the dialog, after it closes)
// If neither of the conditions is satisfied, the dialog never shows and
// silently deletes itself through calling `on_close_callback`.
class SigninInterceptFirstRunExperienceDialog
    : public SigninModalDialog,
      public SigninViewControllerDelegate::Observer {
 public:
  // Dialog steps and user actions that occur during the first run experience.
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // TODO(crbug.com/40209493): Add further buckets to track engagement
  // with the profile customization dialog (customized name / customized color).
  //
  // LINT.IfChange(SigninInterceptFREDialogEvent)
  enum class DialogEvent {
    // FRE started.
    kStart = 0,
    // Obsolete: Sync confirmation was replaced by History Sync opt-in.
    // kShowSyncConfirmation = 1,
    // kSyncConfirmationClickConfirm = 2,
    // kSyncConfirmationClickCancel = 3,
    // kSyncConfirmationClickSettings = 4,
    // Profile customization was shown to the user.
    kShowProfileCustomization = 5,
    // The user completed profile customization.
    kProfileCustomizationClickDone = 6,
    // The user skipped profile customization.
    kProfileCustomizationClickSkip = 7,

    // History sync optin screen was shown to the user.
    kShowHistorySyncOptinScreen = 8,
    // The user turned on history syncing.
    kHistorySyncOptinAccept = 9,
    // The user rejected history syncing.
    kHistorySyncOptinReject = 10,

    kMaxValue = kHistorySyncOptinReject
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/signin/enums.xml:SigninInterceptFREDialogEvent)

  SigninInterceptFirstRunExperienceDialog(
      BrowserWindowInterface* browser,
      const CoreAccountId& account_id,
      signin_metrics::AccessPoint access_point,
      const SigninInterceptFirstRunExperienceOptions& options,
      base::OnceClosure on_close_callback);
  ~SigninInterceptFirstRunExperienceDialog() override;

  // Shows the dialog. The dialog might decide to close synchronously which
  // shouldn't happen within a constructor.
  void Show();

  // SigninModalDialog:
  void CloseModalDialog() override;
  void ResizeNativeView(int height) override;
  content::WebContents* GetModalDialogWebContentsForTesting() override;

  // SigninViewControllerDelegate::Observer:
  void OnModalDialogClosed() override;

 private:
  class InterceptHistorySyncOptinHelperDelegate;
  friend class SigninInterceptFirstRunExperienceDialogBrowserTestBase;

  // Ordered list of first run steps. Some steps might be skipped but they
  // always appear in this order.
  enum class Step {
    kStart,
    kStartHistorySyncOptin,
    kShowHistorySyncScreen,
    kWaitForSyncedTheme,
    kProfileCustomization,
    // Final closing step. Optionally shows the Profile Switch IPH (when
    // `options_.show_profile_switch_iph` is true) and closes the modal dialog.
    kCloseModal,
  };

  // Moves the dialog from `expected_current_step` to `step`.
  void DoNextStep(Step expected_current_step, Step step);

  // Actions executed right after moving to a corresponding step.
  void DoStartHistorySync();
  void DoShowHistorySyncOptin();

  void DoWaitForSyncedTheme();
  void DoProfileCustomization();
  void DoCloseModal();

  void RecordDialogEvent(DialogEvent event) const;
  void RecordProfileCustomizationResult(
      ProfileCustomizationHandler::CustomizationResult customization_result)
      const;
  void SetDialogDelegate(SigninViewControllerDelegate* delegate);
  void PreloadProfileCustomizationUI();
  void MaybeApplyDefaultProfileColor(ThemeService* theme_service);
  void OnSyncedThemeReady(
      ProfileCustomizationSyncedThemeWaiter::Outcome outcome);
  void ProfileCustomizationCloseOnCompletion(
      ProfileCustomizationHandler::CustomizationResult customization_result);

  const raw_ptr<BrowserWindowInterface> browser_;
  const CoreAccountId account_id_;
  const signin_metrics::AccessPoint access_point_;
  const SigninInterceptFirstRunExperienceOptions options_;

  Step current_step_ = Step::kStart;

  raw_ptr<SigninViewControllerDelegate> dialog_delegate_ = nullptr;
  base::ScopedObservation<SigninViewControllerDelegate,
                          SigninViewControllerDelegate::Observer>
      dialog_delegate_observation_{this};

  base::WeakPtr<InterceptHistorySyncOptinHelperDelegate>
      history_sync_optin_delegate_;

  std::unique_ptr<content::WebContents>
      profile_customization_preloaded_contents_;
  std::unique_ptr<ProfileCustomizationSyncedThemeWaiter> synced_theme_waiter_;
  base::ScopedClosureRunner auto_accept_management_;

  base::WeakPtrFactory<SigninInterceptFirstRunExperienceDialog>
      weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_UI_PROFILES_SIGNIN_INTERCEPT_FIRST_RUN_EXPERIENCE_DIALOG_H_
