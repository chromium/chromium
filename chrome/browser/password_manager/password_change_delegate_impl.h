// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PASSWORD_MANAGER_PASSWORD_CHANGE_DELEGATE_IMPL_H_
#define CHROME_BROWSER_PASSWORD_MANAGER_PASSWORD_CHANGE_DELEGATE_IMPL_H_

#include <string>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "chrome/browser/password_manager/password_change/change_password_form_filling_submission_helper.h"
#include "chrome/browser/password_manager/password_change/change_password_form_finder.h"
#include "chrome/browser/password_manager/password_change/password_change_actuator.h"
#include "chrome/browser/password_manager/password_change/password_change_submission_verifier.h"
#include "chrome/browser/password_manager/password_change_delegate.h"
#include "chrome/browser/ui/passwords/password_change_ui_controller.h"
#include "chrome/browser/ui/passwords/password_change_ui_delegate.h"
#include "components/password_manager/core/browser/leak_detection_dialog_utils.h"
#include "components/password_manager/core/browser/password_change/password_change_credentials_provider.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents_observer.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "ui/accessibility/ax_tree_update.h"
#include "url/gurl.h"

namespace content {
class WebContents;
}

class CrossOriginNavigationObserver;
class ModelQualityLogsUploader;
struct LoginCheckResult;
class LoginStateChecker;
class Profile;

// This class controls password change process including acceptance of privacy
// notice, opening of a new tab, navigation to the change password url, password
// generation and form submission.
class PasswordChangeDelegateImpl
    : public PasswordChangeDelegate,
      public PasswordChangeUIDelegate,
      public PasswordChangeActuator::Observer,
      public password_manager::PasswordChangeCredentialsProvider {
 public:
  static constexpr char kFinalPasswordChangeStatusHistogram[] =
      "PasswordManager.FinalPasswordChangeStatus";
  static constexpr char kCoarseFinalPasswordChangeStatusHistogram[] =
      "PasswordManager.CoarseFinalPasswordChangeStatus";
  static constexpr char kPasswordChangeTimeOverallHistogram[] =
      "PasswordManager.PasswordChangeTimeOverall2";
  static constexpr char kOtpPresentInMainTabHistogram[] =
      "PasswordManager.OtpPresentInMainTab";

  // Password change flow state used for UMA and UKM. Corresponds to
  // `CoarseFinalPasswordChangeState` in enums.xml.
  //
  // These values are persisted to logs.
  // Entries should not be renumbered and numeric values should never be reused.
  // LINT.IfChange(CoarseFinalPasswordChangeState)
  enum class CoarseFinalPasswordChangeState {
    // Password change is being offered to the user, waiting for the user to
    // accept or reject it or waiting for the user to accept privacy notice.
    kOffered = 0,

    // Password change was canceled by the user.
    kCanceled = 1,

    // Password is successfully updated.
    kSuccessful = 2,

    // Password change failed.
    kFailed = 3,

    // Change password form wasn't found.
    kFormNotDetected = 4,

    // One time password (OTP) was detected on a page. The flow is stopped, user
    // input is required.
    kOtpDetected = 5,

    kMaxValue = kOtpDetected,
  };
  // LINT.ThenChange(/tools/metrics/histograms/metadata/password/enums.xml:CoarseFinalPasswordChangeState)

  PasswordChangeDelegateImpl(password_manager::LeakedPasswordDetails details,
                             tabs::TabInterface* tab_interface);
  ~PasswordChangeDelegateImpl() override;

  // Starts the flow. `completion_callback` is run once the flow is stopped and
  // the delegate can be destroyed. It may run from within `Start()` or other
  // methods of the delegate, so the owner must not destroy the delegate
  // synchronously.
  void Start(base::OnceClosure completion_callback);

  PasswordChangeDelegateImpl(const PasswordChangeDelegateImpl&) = delete;
  PasswordChangeDelegateImpl& operator=(const PasswordChangeDelegateImpl&) =
      delete;

  base::WeakPtr<PasswordChangeDelegate> AsWeakPtr() override;

#if defined(UNIT_TEST)
  LoginStateChecker* login_checker() { return login_state_checker_.get(); }
  PasswordChangeActuator* actuator() { return actuator_.get(); }
  PasswordChangeUIController* ui_controller() { return ui_controller_.get(); }
  ModelQualityLogsUploader* logs_uploader() { return logs_uploader_.get(); }

  void SetCustomUIController(
      std::unique_ptr<PasswordChangeUIController> controller) {
    ui_controller_ = std::move(controller);
  }

  void inject_actuator_for_testing(
      std::unique_ptr<PasswordChangeActuator> actuator) {
    CHECK(!actuator_);
    actuator_ = std::move(actuator);
    if (actuator_) {
      actuator_observation_.Observe(actuator_.get());
    }
  }
#endif

  // PasswordChangeActuator::Observer impl
  void OnActuationStateChanged(
      PasswordChangeActuator::State new_state) override;

  // PasswordChangeDelegate:
  bool IsPasswordChangeOngoing(content::WebContents* web_contents) override;
  void Stop() override;

  // PasswordChangeUIDelegate:
  State GetCurrentState() const override;
  const GURL& GetChangePasswordUrl() const override;
  std::u16string GetDisplayOrigin() const override;
  const std::u16string& GetUsername() const override;
  password_manager::PasswordString GetGeneratedPassword() const override;
  void OnPrivacyNoticeAccepted() override;
  void StartPasswordChangeFlow() override;
  void OnPasswordChangeDeclined() override;
  void CancelPasswordChangeFlow() override;
  void RetryLoginCheck() override;
  void OpenPasswordChangeTab() override;
  void OnUiDismissed() override;

  // password_manager::PasswordChangeCredentialsProvider impl
  base::expected<password_manager::PasswordString, Error> GetOldPassword()
      const override;
  base::expected<password_manager::PasswordString, Error> GetNewPassword(
      password_manager::PasswordFormManager* form_manager) override;

  // Returns true if `web_contents` is the executor `WebContents` of an actively
  // executing password-change flow (`kWaitingForChangePasswordForm` or
  // `kChangingPassword`), excluding the originator tab, terminal states, and
  // any other `WebContents`.
  bool IsPasswordChangeExecutor(content::WebContents* web_contents) const;

 private:
  // Returns true while an actuator is actively executing the password-change
  // flow (excluding pre-start, canceled, and terminal UI states).
  bool HasActiveActuation() const;

  void OnOtpNotFound();

  void OnTabWillDetach(tabs::TabInterface* tab_interface,
                       tabs::TabInterface::DetachReason reason);
  void OnTabWillDiscardContents(tabs::TabInterface* tab_interface,
                                content::WebContents* old_contents,
                                content::WebContents* new_contents);

  void OnLoginStateCheckedWithoutPIResult(LoginCheckResult login_status);
  void OnLoginStateCheckedWithPIResult(LoginCheckResult login_status);
  // Updates `current_state_` and notifies `ui_controller_`.
  void UpdateState(State new_state);

  bool IsPrivacyNoticeAcknowledged() const;

  void OnCrossOriginNavigationDetected();

  // Cancels any ongoing flow, clears references to `originator_` and
  // `ui_controller_`, and notifies the owner via `Stop()`.
  void StopAndClearOriginator();

  // Marks an ongoing login check as interrupted, cancels the actuator, and
  // resets internal helpers. Keeps `actuator_` alive so a subsequent
  // `OpenPasswordChangeTab()` from the canceled toast can still open the
  // actuation tab.
  void CancelOngoingFlow();

  // Resets internal helpers other than `actuator_`.
  void ResetInternalState();

  void ObserveCrossOriginNavigationInOriginator();

  void RecordLoggedInCheckQuality(LoginCheckResult result);

  // Leaked credentials for which password change is offered. Also used to
  // show a regular leak warning if password change isn't possible.
  password_manager::LeakedPasswordDetails leak_details_;

  raw_ptr<content::WebContents> originator_ = nullptr;

  const raw_ptr<Profile> profile_ = nullptr;

  State current_state_ = State::kNoState;

  std::unique_ptr<ModelQualityLogsUploader> logs_uploader_;

  std::unique_ptr<PasswordChangeActuator> actuator_;
  base::ScopedObservation<PasswordChangeActuator,
                          PasswordChangeActuator::Observer>
      actuator_observation_{this};

  // Helper class for checking the login state in the main tab.
  std::unique_ptr<LoginStateChecker> login_state_checker_;

  // Stores the login state check result when check is performed via Private
  // Inference before the user accepts the feature.
  std::unique_ptr<LoginCheckResult> login_check_result_;

  // Notifies the owner that the flow is stopped.
  base::OnceClosure completion_callback_;

  // The time when the user started the password change flow.
  base::Time flow_start_time_;

  // The controller for password change views.
  std::unique_ptr<PasswordChangeUIController> ui_controller_;

  std::unique_ptr<CrossOriginNavigationObserver> navigation_observer_;

  base::CallbackListSubscription tab_will_detach_subscription_;
  base::CallbackListSubscription tab_will_discard_contents_subscription_;
  // Subscription on the removal or submission of OTP fields in `originator_`.
  // The password change flow may be started directly after submitting a
  // username/password and can only proceed if the user submits an OTP in case
  // the website requires it. This subscription is only used before the password
  // change flow starts.
  base::CallbackListSubscription otp_fields_submitted_subscription_;

  ukm::SourceId ukm_source_id_ = ukm::kInvalidSourceId;

  base::WeakPtrFactory<PasswordChangeDelegateImpl> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_PASSWORD_MANAGER_PASSWORD_CHANGE_DELEGATE_IMPL_H_
