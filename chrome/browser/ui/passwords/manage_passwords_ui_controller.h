// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_PASSWORDS_MANAGE_PASSWORDS_UI_CONTROLLER_H_
#define CHROME_BROWSER_UI_PASSWORDS_MANAGE_PASSWORDS_UI_CONTROLLER_H_

#include <list>
#include <memory>
#include <optional>
#include <vector>

#include "base/auto_reset.h"
#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/timer/timer.h"
#include "chrome/browser/ui/autofill/bubble_controller_base.h"
#include "chrome/browser/ui/passwords/manage_passwords_state.h"
#include "chrome/browser/ui/passwords/passwords_client_ui_delegate.h"
#include "chrome/browser/ui/passwords/passwords_leak_dialog_delegate.h"
#include "chrome/browser/ui/passwords/passwords_model_delegate.h"
#include "chrome/common/buildflags.h"
#include "components/password_manager/core/browser/password_manager_client.h"
#include "components/password_manager/core/browser/password_manager_metrics_util.h"
#include "components/password_manager/core/browser/password_store/actionable_error.h"
#include "components/password_manager/core/browser/password_store/password_store_interface.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/ui/post_save_compromised_helper.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "content/public/browser/web_contents_observer.h"
#include "google_apis/gaia/core_account_id.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

namespace base {
class TimeDelta;
}

namespace content {
class WebContents;
}

namespace tabs {
class TabInterface;
}

namespace password_manager {
enum class CredentialType;
struct InteractionsStats;
struct PasswordForm;
class MovePasswordToAccountStoreHelper;
class PasswordFeatureManager;
class PasswordFormManagerForUI;
class PostSaveCompromisedHelper;
}  // namespace password_manager

namespace {
inline constexpr int kMaxNumberOfTimesBiometricAuthForFillingPromoWillBeShown =
    3;
}

namespace actions {
class ActionItem;
}

class AccountChooserPrompt;
class AutoSigninFirstRunPrompt;
class CredentialLeakPrompt;
class CredentialLeakDialogController;
class CredentialManagerDialogController;
class PasswordBaseDialogController;
class ManagePasswordsPageActionController;
class ManagePasswordsAutoSigninToastDelegate;

// Per-tab class to control the Omnibox password icon and bubble.
class ManagePasswordsUIController
    : public content::WebContentsObserver,
      public password_manager::PasswordStoreInterface::Observer,
      public PasswordsLeakDialogDelegate,
      public PasswordsModelDelegate,
      public PasswordsClientUIDelegate,
      public autofill::BubbleControllerBase {
 public:
  DECLARE_USER_DATA(ManagePasswordsUIController);

  ManagePasswordsUIController(tabs::TabInterface& tab,
                              content::WebContents* web_contents);
  ManagePasswordsUIController(const ManagePasswordsUIController&) = delete;
  ManagePasswordsUIController& operator=(const ManagePasswordsUIController&) =
      delete;

  ~ManagePasswordsUIController() override;

  static ManagePasswordsUIController* From(tabs::TabInterface* tab);
  static ManagePasswordsUIController* FromWebContents(
      content::WebContents* web_contents);

  // PasswordsClientUIDelegate:
  void OnPasswordSubmitted(
      std::unique_ptr<password_manager::PasswordFormManagerForUI> form_manager)
      override;
  void OnUpdatePasswordSubmitted(
      std::unique_ptr<password_manager::PasswordFormManagerForUI> form_manager)
      override;
  void OnShowManualFallbackForSaving(
      std::unique_ptr<password_manager::PasswordFormManagerForUI> form_manager,
      bool has_generated_password,
      bool is_update) override;
  void OnHideManualFallbackForSaving() override;
  void OnOpenPasswordDetailsBubble(
      const password_manager::PasswordForm& form) override;
  bool OnChooseCredentials(
      std::vector<std::unique_ptr<password_manager::PasswordForm>>
          local_credentials,
      const url::Origin& origin,
      ManagePasswordsState::CredentialsCallback callback) override;
  void OnAutoSignin(
      std::vector<std::unique_ptr<password_manager::PasswordForm>> local_forms,
      const url::Origin& origin) override;
  void OnPromptEnableAutoSignin() override;
  void OnAutomaticPasswordSave(
      std::unique_ptr<password_manager::PasswordFormManagerForUI> form_manager,
      bool is_update_confirmation) override;

  void OnPasswordAutofilled(
      base::span<const password_manager::StoredCredential> password_credentials,
      const url::Origin& origin,
      base::span<const password_manager::StoredCredential> federated_matches)
      override;
  void OnCredentialLeak(
      password_manager::LeakedPasswordDetails details) override;
  void OnShowMoveToAccountBubble(
      std::unique_ptr<password_manager::PasswordFormManagerForUI> form_to_move)
      override;
  void OnBiometricAuthenticationForFilling(PrefService* prefs) override;
  void ShowBiometricActivationConfirmation() override;
  void ShowMovePasswordBubble(
      const password_manager::PasswordForm& form) override;
  void OnBiometricAuthBeforeFillingDeclined() override;
  void OnAddUsernameSaveClicked(
      const std::u16string& username,
      const password_manager::PasswordForm& form_to_update) override;
  void OnKeychainError() override;
  void OnPasskeySaved(bool gpm_pin_created, std::string passkey_rp_id) override;
  void OnPasskeyDeleted() override;
  void OnPasskeyUpdated(std::string passkey_rp_id) override;
  void OnPasskeyNotAccepted(std::string passkey_rp_id) override;
  void OnPasskeyUpgrade(std::string passkey_rp_id) override;

  // PasswordStoreInterface::Observer:
  void OnLoginsChanged(
      password_manager::PasswordStoreInterface* store,
      const password_manager::PasswordStoreChangeList& changes) override;
  void OnLoginsRetained(password_manager::PasswordStoreInterface* store,
                        const std::vector<password_manager::StoredCredential>&
                            retained_passwords) override;
  void OnErrorStateChanged(
      password_manager::PasswordStoreInterface* store,
      password_manager::ActionableError new_state) override;

  // True iff the bubble is to be opened automatically.
  bool IsAutomaticallyOpeningBubble() const {
    return bubble_status_ == BubbleStatus::SHOULD_POP_UP;
  }

  // Calls the bubble manager to show the bubble if bubble manager is enabled.
  // Otherwise just shows the bubble.
  // `user_action` indicates whether the bubble is opened via user action or
  // automatically.
  void QueueOrShowBubble(bool user_action);

  // virtual to be overridden in tests.
  virtual base::WeakPtr<PasswordsModelDelegate> GetModelDelegateProxy();

  // PasswordsModelDelegate:
  content::WebContents* GetWebContents() const override;
  url::Origin GetOrigin() const override;
  password_manager::PasswordFormMetricsRecorder*
  GetPasswordFormMetricsRecorder() override;
  password_manager::PasswordFeatureManager* GetPasswordFeatureManager()
      override;
  password_manager::ui::State GetState() const override;
  const password_manager::PasswordForm& GetPendingPassword() const override;
  password_manager::metrics_util::CredentialSourceType GetCredentialSource()
      const override;
  const std::vector<std::unique_ptr<password_manager::PasswordForm>>&
  GetCurrentForms() const override;
  const std::optional<password_manager::PasswordForm>&
  GetManagePasswordsSingleCredentialDetailsModeCredential() const override;
  const password_manager::InteractionsStats* GetCurrentInteractionStats()
      const override;
  size_t GetTotalNumberCompromisedPasswords() const override;
  bool BubbleIsManualFallbackForSaving() const override;
  bool GpmPinCreatedDuringRecentPasskeyCreation() const override;
  const std::string& PasskeyRpId() const override;
  const std::u16string& PasswordChangeUsername() const override;
  const std::u16string& PasswordChangeNewPassword() const override;
  void OnBubbleShown() override;
  void OnBubbleHidden() override;
  void OnNoInteraction() override;
  void OnNopeUpdateClicked() override;
  void NeverSavePassword() override;
  void OnNotNowClicked() override;
  void OnPasswordsRevealed() override;
  void SavePassword(const std::u16string& username,
                    const password_manager::PasswordString& password) override;
  void MovePasswordToAccountStore() override;
  void MovePendingPasswordToAccountStoreUsingHelper(
      const password_manager::PasswordForm& form,
      password_manager::metrics_util::MoveToAccountStoreTrigger trigger)
      override;
  void BlockMovingPasswordToAccountStore() override;
  void ChooseCredential(
      const password_manager::PasswordForm& form,
      password_manager::CredentialType credential_type) override;
  void NavigateToPasswordManagerSettingsPage(
      password_manager::ManagePasswordsReferrer referrer) override;
  void NavigateToPasswordDetailsPageInPasswordManager(
      const std::string& password_domain_name,
      password_manager::ManagePasswordsReferrer referrer) override;
  void OnDialogHidden() override;
  void AuthenticateUserWithMessage(const std::u16string& message,
                                   AvailabilityCallback callback) override;
  void MaybeShowCrossDevicePasswordPromo() override;
  void RelaunchChrome() override;
  void NavigateToPasswordChangeSettings() override;
  void OnMouseEntered() override;
  void OnMouseExited() override;
  std::optional<password_manager::ActionableError>
  GetRecoverableErrorBlockingSaving() const override;
  void SavePasswordAfterErrorResolution(
      const std::u16string& username,
      const password_manager::PasswordString& password) override;
  void StartErrorResolutionFlow(
      password_manager::ActionableError error) override;
  // Skips user os level authentication during the life time of the returned
  // object. To be used in tests of flows that require user authentication.
  [[nodiscard]] std::unique_ptr<base::AutoReset<bool>>
  BypassUserAuthtForTesting();
#if defined(UNIT_TEST)
  // Returns the dialog controller to check if there is a dialog open.
  PasswordBaseDialogController* dialog_controller() {
    return dialog_controller_.get();
  }
  static void set_save_fallback_timeout_in_seconds(int timeout) {
    save_fallback_timeout_in_seconds_ = timeout;
  }
  // Overwrites the client for |passwords_data_|.
  void set_client(password_manager::PasswordManagerClient* client) {
    passwords_data_.set_client(client);
  }
#endif  // defined(UNIT_TEST)

  // BubbleControllerBase:
  void ShowBubble() override;
  void HideBubble(bool initiated_by_bubble_manager) override;
  void OnBubbleDiscarded() override {}
  bool CanBeReshown() const override;
  bool ShouldReshowOnTabVisible() const override;
  autofill::BubbleType GetBubbleType() const override;
  bool IsShowingBubble() const override;
  bool IsMouseHovered() const override;
  base::WeakPtr<BubbleControllerBase> GetBubbleControllerBaseWeakPtr() override;

  // PasswordsLeakDialogDelegate:
  void NavigateToPasswordCheckup(
      password_manager::PasswordCheckReferrer referrer) override;
  void OnLeakDialogHidden() override;
  void OnPasswordChangeFinishedSuccessfully() override;
  void ShowChangePasswordBubble(const std::u16string& username,
                                const std::u16string& new_password) override;

  void ShowAutoSignInToast();

 protected:
  // Called when a PasswordForm is autofilled, when a new PasswordForm is
  // submitted, or when a navigation occurs to update the visibility of the
  // manage passwords icon and bubble.
  virtual void UpdateBubbleAndIconVisibility();

  // Called when the manage passwords icon needs to be shown and it sets the
  // state of the icon, and shows the associated bubble without user
  // interaction.
  void UpdatePasswordIconAndBubbleState(
      ManagePasswordsPageActionController* controller,
      actions::ActionItem* passwords_action_item);

  // Called to create the account chooser dialog. Mocked in tests.
  virtual std::unique_ptr<AccountChooserPrompt> CreateAccountChooser(
      CredentialManagerDialogController* controller);

  // Called to create the auto sign-in prompt dialog. Mocked in tests.
  virtual std::unique_ptr<AutoSigninFirstRunPrompt> CreateAutoSigninPrompt(
      CredentialManagerDialogController* controller);

  // Called to create the credentials leaked dialog.
  virtual std::unique_ptr<CredentialLeakPrompt> CreateCredentialLeakPrompt(
      CredentialLeakDialogController* controller);

  // Check if |web_contents()| is attached to some Browser. Mocked in tests.
  virtual bool HasBrowserWindow() const;

  // Creates new MovePasswordToAccountStoreHelper object and thus starts the
  // moving process for the pending password.
  virtual std::unique_ptr<password_manager::MovePasswordToAccountStoreHelper>
  CreateMovePasswordToAccountStoreHelper(
      const password_manager::PasswordForm& form,
      password_manager::metrics_util::MoveToAccountStoreTrigger trigger,
      base::OnceCallback<void()> on_move_finished);

  // Returns whether the bubble is currently open.
  bool IsShowingBubbleForTest() const { return IsShowingBubble(); }

  // content::WebContentsObserver:
  void PrimaryPageChanged(content::Page& page) override;
  void OnVisibilityChanged(content::Visibility visibility) override;

  PasswordsLeakDialogDelegate* GetPasswordsLeakDialogDelegate() override;

 private:
  // Opens the password details bubble for `form` if `auth_success` is true and
  // the bubble is not suppressed due to fullscreen.
  void OnOpenPasswordDetailsBubbleAuthCompleted(
      const password_manager::PasswordForm& form,
      bool auth_success);
  void OnReauthCompleted();

  enum class BubbleStatus {
    NOT_SHOWN,
    // The bubble is to be popped up in the next call to
    // UpdateBubbleAndIconVisibility().
    SHOULD_POP_UP,
    SHOWN,
    // Same as SHOWN but the icon is to be updated when the bubble is closed.
    SHOWN_PENDING_ICON_UPDATE,
    // The bubble is to be popped up in the next call to
    // UpdateBubbleAndIconVisibility() and will be focused automatically.
    SHOULD_POP_UP_WITH_FOCUS,
  };

  // The status of the saving prompt.
  enum class SavingPromptStatus {
    // The prompt can show.
    kCanShow,
    // The current site is explicitly blocklisted.
    kExplicitlyBlocklisted,
    // The bubble for the current site is implicitly blocked.
    kImplicitlyBlocked
  };

  // Returns whether saving credentials prompts for the current form in
  // |passwords_data_| is blocked due to explicit action of the user asking to
  // never save passwords for this form, or because the user ignored the bubble
  // multiple times that the browser will automatically suppress further save
  // prompts.
  SavingPromptStatus GetSavingPromptStatus() const;

  // Returns whether the current site is explicitly blocklisted.
  bool IsExplicitlyBlocklisted() const;

  // Returns whether the specified store is used for saving the pending
  // credentials.
  bool IsStoreUsedForSavingPendingCredentials(
      password_manager::PasswordStoreInterface* store) const;

  // Returns true if the pending password should be (and can be) automatically
  // saved after error resolution.
  bool IsAutoSaveAfterErrorResolutionValid() const;

  // Resets the state tracking automatic password saving after error resolution
  // and, if `outcome` is provided and an error-resolution save was pending,
  // records `*outcome` to `PasswordManager.SaveWithTrustedVaultError.Outcome`
  // or `PasswordManager.SaveWithCustomPassphraseError.Outcome` depending on
  // the pending error.
  void ResetAutoSaveAfterErrorResolution(
      std::optional<
          password_manager::metrics_util::SaveWithTrustedVaultErrorOutcome>
          outcome);

  // Completes saving the password after the blocking error is resolved.
  void CompleteSavePasswordAfterErrorResolution();

  // Saves the pending password currently held in the form manager and performs
  // post-save actions. When `may_show_cross_device_signin_promo` is true, the
  // caller then attempts the cross-device sign-in QR promo (see
  // `MaybeShowCrossDevicePasswordPromo()`), which replaces the post-save IPH.
  void SavePendingPassword(bool may_show_cross_device_signin_promo = false);

  // Returns the timeout for the manual save fallback.
  static base::TimeDelta GetTimeoutForSaveFallback();

  // Shows the password bubble without user interaction.
  void ShowBubbleWithoutUserInteraction();

  // Resets |bubble_status_| signalling that if the bubble was due to pop up,
  // it shouldn't anymore.
  void ClearPopUpFlagForBubble();

  // Closes the process-global `PasswordBubbleViewBase` instance only if it is
  // anchored to this tab's `web_contents()`, avoiding cross-tab or cross-window
  // dismissal when unrelated tabs update their password state.
  void CloseBubbleIfOwnedByThisTab();

  // Returns true if a different browser window currently owns the
  // process-global password bubble while this tab's browser window is
  // unfocused, preventing automatic bubbles in background windows from stealing
  // the active bubble.
  bool IsBlockedByOtherWindowBubble() const;

  // Closes the account chooser gracefully so the callback is called. Closes the
  // password bubble. Then sets the state to MANAGE_STATE.
  void DestroyPopups();

  // content::WebContentsObserver:
  void WebContentsDestroyed() override;
  void Cleanup();

  void OnTriggerPostSaveCompromisedBubble(
      password_manager::PostSaveCompromisedHelper::BubbleType type,
      size_t count_compromised_passwords_);

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  // Called right before a password save in this tab opens the cross-device
  // sign-in QR promo bubble. Hands this controller's `BubbleManager` slot and
  // `kActionShowPasswordsBubbleOrPage` off to the QR promo bubble.
  void PrepareForCrossDeviceSigninQrPromo();
#endif

  void OnMovePasswordToAccountStoreComplete(
      std::list<std::unique_ptr<
          password_manager::MovePasswordToAccountStoreHelper>>::iterator
          done_helper_it);

  // Cancels current authentication and releases |biometric_authenticator_|.
  void CancelAnyOngoingBiometricAuth();

  // Returns true if the password that is about to be changed was previously
  // phished.
  bool IsPendingPasswordPhished() const;

  // Returns true if password changing is currently running.
  bool IsPasswordChangeOngoing() const;

  // Invoked after a user accepted the update bubble. If the credentials were
  // not manually modified and if `password` is the backup password of an
  // existing credential, then records the end of the password recovery flow and
  // attempts to display a hats survey. Has to be called before `SavePassword`
  // because otherwise we cannot tell if the credentials were modified manually.
  void HandlePasswordRecoveryFinished(
      const std::u16string& username,
      const password_manager::PasswordString& password,
      const std::u16string& password_backup) const;

  // Returns true if there exists a password manager bubble yet to be shown in
  // the `autofill::BubbleManager` queue.
  bool BubbleManagerHasPasswordBubbleInQueue() const;

  // Called when the auto sign-in toast is closed.
  void OnAutoSignInToastClosed();

  // Timeout in seconds for the manual fallback for saving.
  static int save_fallback_timeout_in_seconds_;

  std::unique_ptr<ManagePasswordsAutoSigninToastDelegate>
      auto_signin_toast_delegate_;

  // The wrapper around current state and data.
  ManagePasswordsState passwords_data_;

  // The controller for the blocking dialogs.
  std::unique_ptr<PasswordBaseDialogController> dialog_controller_;

  // The helper to pop up a reminder about compromised passwords.
  std::unique_ptr<password_manager::PostSaveCompromisedHelper>
      post_save_compromised_helper_;

  BubbleStatus bubble_status_ = BubbleStatus::NOT_SHOWN;

  // The timer that controls whether the fallback for saving should be
  // available. Should be reset once the fallback is not needed (an automatic
  // popup will be shown or the user saved/updated the password with the
  // fallback).
  base::OneShotTimer save_fallback_timer_;

  // Contains the helpers currently executing moving tasks. This will almost
  // always contain either 0 or 1 items.
  std::list<std::unique_ptr<password_manager::MovePasswordToAccountStoreHelper>>
      move_to_account_store_helpers_;

  std::unique_ptr<device_reauth::DeviceAuthenticator> biometric_authenticator_;

  // Used to bypass user authentication in integration tests.
  bool bypass_user_auth_for_testing_ = false;

  password_manager::ui::State last_page_action_state_ =
      password_manager::ui::INACTIVE_STATE;

  // Whether the mouse is currently hovering over the bubble.
  bool is_mouse_hovered_ = false;

  // Bool to indicate that the bubble is shown by the user gesture. This value
  // is cached when the bubble is requested to be shown.
  bool user_action_ = false;

  // The current class observes changes in the password store's error state. If
  // set, holds the blocking error for which automatic password saving was
  // requested, and the pending password will be saved upon receiving a
  // notification that the blocking error state is resolved.
  std::optional<password_manager::ActionableError> pending_auto_save_error_;

  // The account for which error resolution was started. Used to verify that the
  // primary account hasn't changed before automatically saving the password
  // once the error is resolved.
  CoreAccountId account_id_for_error_resolution_;

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
  bool was_biometric_authentication_for_filling_promo_shown_ = false;
#endif

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  // Whether the most recent password save that may show the cross-device
  // sign-in QR promo targeted account storage (or legacy Sync-the-feature),
  // rather than updating a profile-store-only credential.
  bool last_saved_to_account_or_sync_ = false;
#endif

  base::CallbackListSubscription tab_will_detach_subscription_;

  ui::ScopedUnownedUserData<ManagePasswordsUIController>
      scoped_unowned_user_data_;

  // The bubbles of different types can pop up unpredictably superseding each
  // other. However, closing the bubble may affect the state of
  // ManagePasswordsUIController internally. This is undesired if
  // ManagePasswordsUIController is in the process of opening a new bubble. The
  // situation is worse on Windows where the bubble is destroyed asynchronously.
  // Thus, OnBubbleHidden() can be called after the new one is shown. By that
  // time the internal state of ManagePasswordsUIController has nothing to do
  // with the old bubble.
  // Invalidating all the weak pointers will detach the current bubble.
  base::WeakPtrFactory<ManagePasswordsUIController> weak_ptr_factory_{this};

  // Invalidated only on `Cleanup()` and destruction (not bubble detachment).
  // Used for async callbacks (such as device auth) and synchronous
  // destruction/cleanup guards across re-entrant calls.
  base::WeakPtrFactory<ManagePasswordsUIController> lifecycle_weak_ptr_factory_{
      this};
};

#endif  // CHROME_BROWSER_UI_PASSWORDS_MANAGE_PASSWORDS_UI_CONTROLLER_H_
