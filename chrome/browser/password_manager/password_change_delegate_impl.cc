// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/password_change_delegate_impl.h"

#include <algorithm>
#include <utility>

#include "base/metrics/histogram_functions.h"
#include "base/strings/strcat.h"
#include "base/time/time.h"
#include "chrome/browser/affiliations/affiliation_service_factory.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/password_manager/chrome_password_manager_client.h"
#include "chrome/browser/password_manager/password_change/change_password_form_finder.h"
#include "chrome/browser/password_manager/password_change/change_password_form_waiter.h"
#include "chrome/browser/password_manager/password_change/cross_origin_navigation_observer.h"
#include "chrome/browser/password_manager/password_change/features.h"
#include "chrome/browser/password_manager/password_change/glic_password_change_actuator.h"
#include "chrome/browser/password_manager/password_change/login_state_checker.h"
#include "chrome/browser/password_manager/password_change/script_password_change_actuator.h"
#include "chrome/browser/password_manager/password_field_classification_model_handler_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_contents/tab_util.h"
#include "chrome/browser/ui/autofill/autofill_client_provider.h"
#include "chrome/browser/ui/autofill/autofill_client_provider_factory.h"
#include "chrome/browser/ui/passwords/password_change_ui_controller.h"
#include "components/affiliations/core/browser/affiliation_service.h"
#include "components/autofill/content/browser/content_autofill_client.h"
#include "components/autofill/core/browser/integrators/one_time_tokens/otp_field_detector.h"
#include "components/autofill/core/browser/logging/log_manager.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/save_password_progress_logger.h"
#include "components/optimization_guide/core/feature_registry/feature_keys.h"
#include "components/optimization_guide/core/model_execution/model_execution_features_controller.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/password_manager/content/browser/content_password_manager_driver.h"
#include "components/password_manager/core/browser/generation/password_generator.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/url_formatter/elide_url.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "url/gurl.h"

namespace {

using ::password_manager::BrowserSavePasswordProgressLogger;

std::unique_ptr<BrowserSavePasswordProgressLogger> GetLoggerIfAvailable(
    content::WebContents* web_contents) {
  if (!web_contents) {
    return nullptr;
  }
  auto* client = static_cast<password_manager::PasswordManagerClient*>(
      ChromePasswordManagerClient::FromWebContents(web_contents));
  if (!client) {
    return nullptr;
  }

  autofill::LogManager* log_manager = client->GetCurrentLogManager();
  if (log_manager && log_manager->IsLoggingActive()) {
    return std::make_unique<BrowserSavePasswordProgressLogger>(log_manager);
  }

  return nullptr;
}

PasswordChangeDelegateImpl::CoarseFinalPasswordChangeState GetCoarseState(
    PasswordChangeUIDelegate::State state) {
  switch (state) {
    case PasswordChangeUIDelegate::State::kWaitingForAgreement:
    case PasswordChangeUIDelegate::State::kOfferingPasswordChange:
      return PasswordChangeDelegateImpl::CoarseFinalPasswordChangeState::
          kOffered;

    case PasswordChangeUIDelegate::State::kCanceled:
    // Password change is "ongoing", but since the metric is recorded on
    // destruction of PasswordChangeDelegateImpl it means user canceled password
    // change implicitly by closing the tab.
    case PasswordChangeUIDelegate::State::kWaitingForChangePasswordForm:
    case PasswordChangeUIDelegate::State::kChangingPassword:
    case PasswordChangeUIDelegate::State::kLoginFormDetected:
      return PasswordChangeDelegateImpl::CoarseFinalPasswordChangeState::
          kCanceled;

    case PasswordChangeUIDelegate::State::kPasswordSuccessfullyChanged:
      return PasswordChangeDelegateImpl::CoarseFinalPasswordChangeState::
          kSuccessful;

    case PasswordChangeUIDelegate::State::kPasswordChangeFailed:
      return PasswordChangeDelegateImpl::CoarseFinalPasswordChangeState::
          kFailed;

    case PasswordChangeUIDelegate::State::kChangePasswordFormNotFound:
      return PasswordChangeDelegateImpl::CoarseFinalPasswordChangeState::
          kFormNotDetected;

    case PasswordChangeUIDelegate::State::kOtpDetected:
      return PasswordChangeDelegateImpl::CoarseFinalPasswordChangeState::
          kOtpDetected;
    case PasswordChangeUIDelegate::State::kNoState:
      NOTREACHED();
  }
}

PasswordChangeUIDelegate::State ToDelegateState(
    PasswordChangeActuator::State state) {
  switch (state) {
    case PasswordChangeActuator::State::kWaitingForChangePasswordForm:
      return PasswordChangeUIDelegate::State::kWaitingForChangePasswordForm;
    case PasswordChangeActuator::State::kChangePasswordFormNotFound:
      return PasswordChangeUIDelegate::State::kChangePasswordFormNotFound;
    case PasswordChangeActuator::State::kChangingPassword:
      return PasswordChangeUIDelegate::State::kChangingPassword;
    case PasswordChangeActuator::State::kPasswordSuccessfullyChanged:
      return PasswordChangeUIDelegate::State::kPasswordSuccessfullyChanged;
    case PasswordChangeActuator::State::kPasswordChangeFailed:
      return PasswordChangeUIDelegate::State::kPasswordChangeFailed;
    case PasswordChangeActuator::State::kOtpDetected:
      return PasswordChangeUIDelegate::State::kOtpDetected;
  }
}

}  // namespace

PasswordChangeDelegateImpl::PasswordChangeDelegateImpl(
    password_manager::LeakedPasswordDetails details,
    tabs::TabInterface* tab_interface)
    : leak_details_(std::move(details)),
      originator_(tab_interface->GetContents()),
      profile_(Profile::FromBrowserContext(originator_->GetBrowserContext())),
      ukm_source_id_(originator_->GetPrimaryMainFrame()->GetPageUkmSourceId()) {
  CHECK(leak_details_.change_password_url_match.has_value());
  CHECK(
      leak_details_.change_password_url_match->change_password_url.is_valid());
  tab_will_detach_subscription_ = tab_interface->RegisterWillDetach(
      base::BindRepeating(&PasswordChangeDelegateImpl::OnTabWillDetach,
                          weak_ptr_factory_.GetWeakPtr()));
  tab_will_discard_contents_subscription_ =
      tab_interface->RegisterWillDiscardContents(base::BindRepeating(
          &PasswordChangeDelegateImpl::OnTabWillDiscardContents,
          weak_ptr_factory_.GetWeakPtr()));
  ui_controller_ =
      std::make_unique<PasswordChangeUIController>(this, tab_interface);
}

void PasswordChangeDelegateImpl::Start(base::OnceClosure completion_callback) {
  CHECK(!completion_callback_);
  completion_callback_ = std::move(completion_callback);

  if (base::FeatureList::IsEnabled(
          password_change::features::
              kPasswordChangeWithPrivateInferenceLoginCheck)) {
    // This creates `FieldClassificationModelHandler` and should trigger
    // download of a local ML model for field classification.
    // TODO(crbug.com/452883239): Clean this up when model is downloaded on
    // start-up for everybody.
    PasswordFieldClassificationModelHandlerFactory::GetForBrowserContext(
        originator_->GetBrowserContext());

    // Don't show the dialog and don't start the flow if the user navigates to a
    // different site during login check.
    ObserveCrossOriginNavigationInOriginator();
    login_state_checker_ = std::make_unique<LoginStateChecker>(
        originator_.get(),
        ChromePasswordManagerClient::FromWebContents(originator_),
        optimization_guide::ModelExecutionServiceType::kPrivateAi,
        base::BindRepeating(
            &PasswordChangeDelegateImpl::OnLoginStateCheckedWithPIResult,
            weak_ptr_factory_.GetWeakPtr()));
    return;
  }

  // When the flow is started after a leak warning and the user just submitted
  // their credentials, the website may still be waiting for an OTP submission
  // in the `originator_` tab. In this case we need to wait for the OTP to be
  // entered and submitted.
  autofill::ContentAutofillClient* autofill_client =
      autofill::ContentAutofillClient::FromWebContents(originator_);
  autofill::OtpFieldDetector* otp_field_detector =
      autofill_client->GetOtpFieldDetector();
  const bool is_otp_present = otp_field_detector->IsOtpFieldPresent();
  // TODO(crbug.com/462387469): The "InMainTab" suffix is legacy (see also
  // crbug.com/415273270); OtpFieldDetector also considers OTP fields in
  // iframes.
  base::UmaHistogramBoolean(kOtpPresentInMainTabHistogram, is_otp_present);
  if (!is_otp_present) {
    // Proceed with password change immediately if there is no OTP on a page.
    OnOtpNotFound();
    return;
  }

  // Don't show the dialog and don't start the flow if user navigates to a
  // different site instead of entering the OTP.
  ObserveCrossOriginNavigationInOriginator();
  // Register a callback to resume the password flow when the the OTP fields are
  // submitted or gone, assuming that the user has entered and submitted the
  // OTP in this case.
  otp_fields_submitted_subscription_ =
      otp_field_detector->RegisterOtpFieldsSubmittedCallback(
          base::BindRepeating(&PasswordChangeDelegateImpl::OnOtpNotFound,
                              weak_ptr_factory_.GetWeakPtr()));
}

void PasswordChangeDelegateImpl::OnOtpNotFound() {
  // Stop listening for the removal of an OTP field.
  otp_fields_submitted_subscription_ = {};

  if (navigation_observer_ && !navigation_observer_->IsSameOrAffiliatedDomain(
                                  originator_->GetLastCommittedURL())) {
    // We may have detected an OTP submission that is actually a cross domain
    // navigation. In this case we want to abort the flow because the user
    // probably did not submit the OTP but navigated somewhere else.
    OnCrossOriginNavigationDetected();
    return;
  }

  if (auto logger = GetLoggerIfAvailable(originator_)) {
    logger->LogMessage(BrowserSavePasswordProgressLogger::
                           STRING_AUTOMATED_PASSWORD_CHANGE_OTP_DISAPPEARED);
  }

  if (auto logger = GetLoggerIfAvailable(originator_)) {
    logger->LogMessage(
        BrowserSavePasswordProgressLogger::STRING_PASSWORD_CHANGE_STARTED);
  }

  UpdateState(IsPrivacyNoticeAcknowledged() ? State::kOfferingPasswordChange
                                            : State::kWaitingForAgreement);
}

PasswordChangeDelegateImpl::~PasswordChangeDelegateImpl() {
  if (logs_uploader_) {
    logs_uploader_->UploadFinalLog();
  }
  base::UmaHistogramEnumeration(kFinalPasswordChangeStatusHistogram,
                                current_state_);
  if (current_state_ != State::kNoState) {
    base::UmaHistogramMediumTimes(kPasswordChangeTimeOverallHistogram,
                                  base::Time::Now() - flow_start_time_);
    base::UmaHistogramEnumeration(kCoarseFinalPasswordChangeStatusHistogram,
                                  GetCoarseState(current_state_));
    ukm::builders::PasswordManager_ChangeFlowOutcome(ukm_source_id_)
        .SetCoarseFinalPasswordChangeStatus(
            static_cast<int>(GetCoarseState(current_state_)))
        .Record(ukm::UkmRecorder::Get());
  }
  if (auto logger = GetLoggerIfAvailable(originator_)) {
    logger->LogBoolean(
        BrowserSavePasswordProgressLogger::STRING_PASSWORD_CHANGE_FINISHED,
        current_state_ == State::kPasswordSuccessfullyChanged);
  }
  switch (current_state_) {
    case State::kNoState:
    case State::kPasswordSuccessfullyChanged:
      break;
    case State::kOfferingPasswordChange:
    case State::kWaitingForAgreement:
    case State::kWaitingForChangePasswordForm:
    case State::kChangePasswordFormNotFound:
    case State::kChangingPassword:
    case State::kPasswordChangeFailed:
    case State::kOtpDetected:
    case State::kCanceled:
    case State::kLoginFormDetected:
      // Set time to throttle APC offering, as we don't want to overprompt in
      // case of a negative experience.
      profile_->GetPrefs()->SetTime(
          password_manager::prefs::kLastNegativePasswordChangeTimestamp,
          base::Time::Now());
  }
}

void PasswordChangeDelegateImpl::StartPasswordChangeFlow() {
  if (auto logger = GetLoggerIfAvailable(originator_)) {
    logger->LogMessage(BrowserSavePasswordProgressLogger::
                           STRING_AUTOMATED_PASSWORD_CHANGE_START_FLOW);
  }
  flow_start_time_ = base::Time::Now();

  logs_uploader_ = std::make_unique<ModelQualityLogsUploader>(
      originator_, GetChangePasswordUrl());
  logs_uploader_->SetLoginPasswordFormInfo(leak_details_.credentials);

  if (!actuator_) {
    if (base::FeatureList::IsEnabled(
            password_change::features::kPasswordChangeWithGlic)) {
      actuator_ = std::make_unique<GlicPasswordChangeActuator>(leak_details_,
                                                               originator_);
    } else {
      actuator_ = std::make_unique<ScriptPasswordChangeActuator>(
          leak_details_, profile_, logs_uploader_.get());
    }
    actuator_observation_.Observe(actuator_.get());
  }

  if (base::FeatureList::IsEnabled(
          password_change::features::
              kPasswordChangeWithPrivateInferenceLoginCheck)) {
    CHECK(login_check_result_);
    CHECK(actuator_);

    // Record login check result after user has accepted the feature.
    RecordLoggedInCheckQuality(std::move(*login_check_result_));
    login_check_result_.reset();

    actuator_->Start();
    return;
  }

  UpdateState(State::kWaitingForChangePasswordForm);
  // `UpdateState()` shows the toast and fires synchronous UIA events.
  // Re-entrant tab closure runs `OnTabWillDetach()`, which clears `originator_`
  // immediately while scheduling `this` for async `DeleteSoon()` via `Stop()`.
  if (!originator_) {
    return;
  }
  login_state_checker_ = std::make_unique<LoginStateChecker>(
      originator_.get(),
      ChromePasswordManagerClient::FromWebContents(originator_),
      optimization_guide::ModelExecutionServiceType::kDefault,
      base::BindRepeating(
          &PasswordChangeDelegateImpl::OnLoginStateCheckedWithoutPIResult,
          weak_ptr_factory_.GetWeakPtr()));

  // This creates FieldClassificationModelHandler and should trigger
  // download of a local ML model for field classification.
  // TODO(452883239): Clean this up when model is downloaded on start-up for
  // everybody.
  PasswordFieldClassificationModelHandlerFactory::GetForBrowserContext(
      originator_->GetBrowserContext());
}

void PasswordChangeDelegateImpl::OnLoginStateCheckedWithoutPIResult(
    LoginCheckResult result) {
  CHECK(actuator_);

  switch (result.status) {
    case LoginCheckResult::Status::kLoggedIn:
      login_state_checker_.reset();
      navigation_observer_.reset();
      // User is logged in, start password change process.
      actuator_->Start();
      break;
    case LoginCheckResult::Status::kLoggedOut:
      UpdateState(State::kLoginFormDetected);
      break;
    case LoginCheckResult::Status::kError:
      login_state_checker_.reset();
      navigation_observer_.reset();
      UpdateState(State::kChangePasswordFormNotFound);
      break;
  }
  RecordLoggedInCheckQuality(std::move(result));
}

void PasswordChangeDelegateImpl::OnLoginStateCheckedWithPIResult(
    LoginCheckResult result) {
  switch (result.status) {
    case LoginCheckResult::Status::kLoggedIn:
      login_check_result_ =
          std::make_unique<LoginCheckResult>(std::move(result));
      login_state_checker_.reset();
      navigation_observer_.reset();

      // Offer the feature.
      UpdateState(IsPrivacyNoticeAcknowledged() ? State::kOfferingPasswordChange
                                                : State::kWaitingForAgreement);
      return;
    case LoginCheckResult::Status::kLoggedOut:
      if (!login_state_checker_->ReachedAttemptsLimit()) {
        return;
      }
      // Reached max attempt, treat as an error.
      [[fallthrough]];
    case LoginCheckResult::Status::kError: {
      if (result.error == LoginCheckResult::LoginCheckError::kServerError) {
        ui_controller_->OnLoginCheckFailedWithServerError(leak_details_);
      }
      Stop();
      ResetInternalState();
      return;
    }
  }
}

void PasswordChangeDelegateImpl::RecordLoggedInCheckQuality(
    LoginCheckResult result) {
  if (!logs_uploader_) {
    return;
  }
  logs_uploader_->SetLoggedInCheckQuality(result.state_checks_count,
                                          std::move(result.logging_data));
  logs_uploader_->SetStepDuration(
      ModelQualityLogsUploader::FlowStep::
          PasswordChangeRequest_FlowStep_IS_LOGGED_IN_STEP,
      result.duration);
}

void PasswordChangeDelegateImpl::CancelPasswordChangeFlow() {
  if (auto logger = GetLoggerIfAvailable(originator_)) {
    logger->LogMessage(BrowserSavePasswordProgressLogger::
                           STRING_AUTOMATED_PASSWORD_CHANGE_CANCEL_FLOW);
  }
  CancelOngoingFlow();
  UpdateState(State::kCanceled);
}

void PasswordChangeDelegateImpl::OnActuationStateChanged(
    PasswordChangeActuator::State new_state) {
  UpdateState(ToDelegateState(new_state));
}

void PasswordChangeDelegateImpl::OnTabWillDetach(
    tabs::TabInterface* tab_interface,
    tabs::TabInterface::DetachReason reason) {
  if (reason != tabs::TabInterface::DetachReason::kDelete) {
    return;
  }

  if (auto logger = GetLoggerIfAvailable(originator_)) {
    logger->LogMessage(BrowserSavePasswordProgressLogger::
                           STRING_AUTOMATED_PASSWORD_CHANGE_TAB_DETACH);
  }
  base::UmaHistogramEnumeration("PasswordManager.PasswordChange.UserClosedTab",
                                current_state_);

  StopAndClearOriginator();
}

void PasswordChangeDelegateImpl::OnTabWillDiscardContents(
    tabs::TabInterface* tab_interface,
    content::WebContents* old_contents,
    content::WebContents* new_contents) {
  StopAndClearOriginator();
}

void PasswordChangeDelegateImpl::StopAndClearOriginator() {
  // Reset pointers immediately to avoid keeping dangling pointers to the tab or
  // its `WebContents`.
  tab_will_detach_subscription_ = {};
  tab_will_discard_contents_subscription_ = {};
  CancelOngoingFlow();
  actuator_observation_.Reset();
  actuator_.reset();
  originator_ = nullptr;
  ui_controller_.reset();
  Stop();
}

bool PasswordChangeDelegateImpl::IsPasswordChangeOngoing(
    content::WebContents* web_contents) {
  return web_contents &&
         ((originator_ == web_contents) ||
          (actuator_ && current_state_ != State::kCanceled &&
           actuator_->GetExecutorWebContents() == web_contents));
}

bool PasswordChangeDelegateImpl::IsPasswordChangeExecutor(
    content::WebContents* web_contents) const {
  return web_contents && HasActiveActuation() &&
         actuator_->GetExecutorWebContents() == web_contents;
}

bool PasswordChangeDelegateImpl::HasActiveActuation() const {
  if (!actuator_) {
    return false;
  }
  switch (current_state_) {
    case State::kWaitingForChangePasswordForm:
    case State::kChangingPassword:
      return true;
    case State::kNoState:
    case State::kOfferingPasswordChange:
    case State::kWaitingForAgreement:
    case State::kChangePasswordFormNotFound:
    case State::kPasswordSuccessfullyChanged:
    case State::kPasswordChangeFailed:
    case State::kOtpDetected:
    case State::kCanceled:
    case State::kLoginFormDetected:
      return false;
  }
}

PasswordChangeUIDelegate::State PasswordChangeDelegateImpl::GetCurrentState()
    const {
  return current_state_;
}

const GURL& PasswordChangeDelegateImpl::GetChangePasswordUrl() const {
  return leak_details_.change_password_url_match->change_password_url;
}

const std::u16string& PasswordChangeDelegateImpl::GetUsername() const {
  return leak_details_.credentials.username_value;
}

password_manager::PasswordString
PasswordChangeDelegateImpl::GetGeneratedPassword() const {
  CHECK(actuator_);
  PasswordChangeActuator::NewPasswordResult generated_password =
      actuator_->GetOrGenerateNewPassword(/*form_manager=*/nullptr);
  CHECK(generated_password.has_value());
  return std::move(generated_password).value();
}

void PasswordChangeDelegateImpl::Stop() {
  if (completion_callback_) {
    std::move(completion_callback_).Run();
  }
}

void PasswordChangeDelegateImpl::OpenPasswordChangeTab() {
  CHECK(actuator_);
  actuator_->OpenPasswordChangeTab(originator_);
  Stop();
}

void PasswordChangeDelegateImpl::OnUiDismissed() {
  Stop();
}

void PasswordChangeDelegateImpl::OnPrivacyNoticeAccepted() {
  if (auto logger = GetLoggerIfAvailable(originator_)) {
    logger->LogMessage(
        BrowserSavePasswordProgressLogger::
            STRING_AUTOMATED_PASSWORD_CHANGE_PRIVACY_NOTICE_ACCEPTED);
  }
  if (base::FeatureList::IsEnabled(
          password_change::features::
              kPasswordChangeWithPrivateInferenceLoginCheck)) {
    profile_->GetPrefs()->SetBoolean(
        password_manager::prefs::
            kPasswordChangeWithPrivateInferenceNoticeAgreement,
        true);
  } else {
    // Enable via the Optimization Guide's pref.
    profile_->GetPrefs()->SetInteger(
        optimization_guide::prefs::GetSettingEnabledPrefName(
            optimization_guide::UserVisibleFeatureKey::
                kPasswordChangeSubmission),
        static_cast<int>(
            optimization_guide::prefs::FeatureOptInState::kEnabled));
  }
  StartPasswordChangeFlow();
}

void PasswordChangeDelegateImpl::OnPasswordChangeDeclined() {
  if (auto logger = GetLoggerIfAvailable(originator_)) {
    logger->LogMessage(
        BrowserSavePasswordProgressLogger::
            STRING_AUTOMATED_PASSWORD_CHANGE_PASSWORD_CHANGE_DECLINED);
  }
  Stop();
}

void PasswordChangeDelegateImpl::RetryLoginCheck() {
  CHECK(login_state_checker_);
  login_state_checker_->RetryLoginCheck();
  UpdateState(State::kWaitingForChangePasswordForm);
}

base::expected<password_manager::PasswordString,
               PasswordChangeDelegateImpl::Error>
PasswordChangeDelegateImpl::GetOldPassword() const {
  if (!HasActiveActuation()) {
    return base::unexpected(Error::kNoPasswordChangeFlow);
  }
  return leak_details_.credentials.password_value;
}

base::expected<password_manager::PasswordString,
               PasswordChangeDelegateImpl::Error>
PasswordChangeDelegateImpl::GetNewPassword(
    password_manager::PasswordFormManager* form_manager) {
  // Only the Glic actuator generates the new password on request.
  CHECK(base::FeatureList::IsEnabled(
      password_change::features::kPasswordChangeWithGlic));
  if (!HasActiveActuation()) {
    return base::unexpected(Error::kNoPasswordChangeFlow);
  }
  return actuator_->GetOrGenerateNewPassword(form_manager);
}

void PasswordChangeDelegateImpl::UpdateState(State new_state) {
  // `StopAndClearOriginator()` resets `ui_controller_` synchronously while
  // `this` stays alive until `DeleteSoon()` runs.
  if (new_state == current_state_ || !ui_controller_) {
    return;
  }
  current_state_ = new_state;
  ui_controller_->UpdateState(new_state);

  if (auto logger = GetLoggerIfAvailable(originator_)) {
    logger->LogNumber(BrowserSavePasswordProgressLogger::
                          STRING_AUTOMATED_PASSWORD_CHANGE_STATE_CHANGED,
                      static_cast<int>(new_state));
  }
}

bool PasswordChangeDelegateImpl::IsPrivacyNoticeAcknowledged() const {
  if (base::FeatureList::IsEnabled(
          password_change::features::
              kPasswordChangeWithPrivateInferenceLoginCheck)) {
    return profile_->GetPrefs()->GetBoolean(
        password_manager::prefs::
            kPasswordChangeWithPrivateInferenceNoticeAgreement);
  }

  const OptimizationGuideKeyedService* const opt_guide_keyed_service =
      OptimizationGuideKeyedServiceFactory::GetForProfile(profile_);
  return opt_guide_keyed_service &&
         opt_guide_keyed_service->ShouldFeatureBeCurrentlyEnabledForUser(
             optimization_guide::UserVisibleFeatureKey::
                 kPasswordChangeSubmission);
}

std::u16string PasswordChangeDelegateImpl::GetDisplayOrigin() const {
  return url_formatter::FormatUrlForSecurityDisplay(
      GetChangePasswordUrl(), url_formatter::SchemeDisplay::OMIT_CRYPTOGRAPHIC);
}

void PasswordChangeDelegateImpl::OnCrossOriginNavigationDetected() {
  if (auto logger = GetLoggerIfAvailable(originator_)) {
    logger->LogMessage(
        BrowserSavePasswordProgressLogger::
            STRING_AUTOMATED_PASSWORD_CHANGE_CROSS_ORIGIN_NAVIGATION);
  }
  navigation_observer_.reset();

  Stop();
  ResetInternalState();
}

base::WeakPtr<PasswordChangeDelegate> PasswordChangeDelegateImpl::AsWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

void PasswordChangeDelegateImpl::CancelOngoingFlow() {
  if (login_state_checker_ && logs_uploader_) {
    logs_uploader_->SetFlowInterrupted(
        ModelQualityLogsUploader::FlowStep::
            PasswordChangeRequest_FlowStep_IS_LOGGED_IN_STEP,
        ModelQualityLogsUploader::QualityStatus::
            PasswordChangeQuality_StepQuality_SubmissionStatus_FLOW_INTERRUPTED);
  }
  if (actuator_ && current_state_ != State::kCanceled) {
    actuator_observation_.Reset();
    actuator_->Cancel();
  }
  ResetInternalState();
}

void PasswordChangeDelegateImpl::ResetInternalState() {
  navigation_observer_.reset();
  login_state_checker_.reset();
  login_check_result_.reset();
  otp_fields_submitted_subscription_ = {};
}

void PasswordChangeDelegateImpl::ObserveCrossOriginNavigationInOriginator() {
  if (!originator_ || !originator_->GetURL().is_valid() ||
      !originator_->GetURL().SchemeIsHTTPOrHTTPS()) {
    return;
  }
  navigation_observer_ = std::make_unique<CrossOriginNavigationObserver>(
      originator_.get(), originator_->GetURL(),
      AffiliationServiceFactory::GetForProfile(profile_),
      base::BindOnce(
          &PasswordChangeDelegateImpl::OnCrossOriginNavigationDetected,
          weak_ptr_factory_.GetWeakPtr()));
}
