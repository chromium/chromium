// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PASSWORD_MANAGER_PASSWORD_CHANGE_SCRIPT_PASSWORD_CHANGE_ACTUATOR_H_
#define CHROME_BROWSER_PASSWORD_MANAGER_PASSWORD_CHANGE_SCRIPT_PASSWORD_CHANGE_ACTUATOR_H_

#include <memory>
#include <optional>
#include <string>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "chrome/browser/password_manager/password_change/change_password_form_filling_submission_helper.h"
#include "chrome/browser/password_manager/password_change/change_password_form_finder.h"
#include "chrome/browser/password_manager/password_change/detached_web_contents.h"
#include "chrome/browser/password_manager/password_change/login_state_checker.h"
#include "chrome/browser/password_manager/password_change/model_quality_logs_uploader.h"
#include "chrome/browser/password_manager/password_change/password_change_actuator.h"
#include "chrome/browser/password_manager/password_change/password_change_submission_verifier.h"
#include "components/affiliations/core/browser/affiliation_service.h"
#include "components/password_manager/core/browser/password_form_manager.h"
#include "components/password_manager/core/browser/password_string.h"

namespace content {
class WebContents;
}

namespace password_manager {
struct LeakedPasswordDetails;
}  // namespace password_manager

class CrossOriginNavigationObserver;
class Profile;

// Actuator implementation that uses DOM/script-based form finding, filling,
// submission, and verification.
class ScriptPasswordChangeActuator : public PasswordChangeActuator {
 public:
  ScriptPasswordChangeActuator(
      password_manager::LeakedPasswordDetails leak_details,
      Profile* profile,
      ModelQualityLogsUploader* logs_uploader);
  ~ScriptPasswordChangeActuator() override;

  ScriptPasswordChangeActuator(const ScriptPasswordChangeActuator&) = delete;
  ScriptPasswordChangeActuator& operator=(const ScriptPasswordChangeActuator&) =
      delete;

  // PasswordChangeActuator:
  void Start() override;
  void Cancel() override;
  content::WebContents* GetExecutorWebContents() const override;
  void OpenPasswordChangeTab(content::WebContents* originator) override;
  NewPasswordResult GetOrGenerateNewPassword(
      password_manager::PasswordFormManager* form_manager) override;
  void AddObserver(Observer* observer) override;
  void RemoveObserver(Observer* observer) override;

#if defined(UNIT_TEST)
  ChangePasswordFormFinder* GetFormFinderForTesting() {
    return form_finder_.get();
  }
  CrossOriginNavigationObserver* GetNavigationObserverForTesting() {
    return navigation_observer_.get();
  }
  ModelQualityLogsUploader* GetLogsUploaderForTesting() {
    return logs_uploader_.get();
  }
  void inject_hidden_executor_for_testing(
      std::unique_ptr<DetachedWebContents> detached_web_contents) {
    hidden_executor_ = std::move(detached_web_contents);
  }
#endif

 private:
  void OnPasswordChangeFormFound(
      password_manager::PasswordFormManager* form_manager);
  void OnPasswordChangeFormNotFound(
      ChangePasswordFormFinder::ErrorCase error_case);
  void OnChangeFormSubmitted(
      ChangePasswordFormFillingSubmissionHelper::SubmissionResult result);
  void OnChangeFormSubmissionVerified(
      PasswordChangeSubmissionVerifier::SubmissionVerificationResult result);
  void OnCrossOriginNavigationDetected();
  void ReportFlowInterruption(ModelQualityLogsUploader::QualityStatus status);
  void NotifyStateChanged(PasswordChangeActuator::State new_state);
  void ResetInternalState();

  const affiliations::AffiliationService::ChangePasswordUrlMatch
      change_password_url_match_;
  const std::u16string username_;
  const password_manager::PasswordString original_password_;
  std::optional<password_manager::PasswordString> generated_password_;

  const raw_ptr<Profile> profile_ = nullptr;
  const raw_ptr<ModelQualityLogsUploader> logs_uploader_ = nullptr;

  std::unique_ptr<DetachedWebContents> hidden_executor_;
  std::unique_ptr<CrossOriginNavigationObserver> navigation_observer_;
  std::unique_ptr<ChangePasswordFormFinder> form_finder_;
  std::unique_ptr<ChangePasswordFormFillingSubmissionHelper>
      form_submission_helper_;
  std::unique_ptr<PasswordChangeSubmissionVerifier> submission_verifier_;
  std::unique_ptr<password_manager::PasswordFormManager> form_manager_;

  base::ObserverList<PasswordChangeActuator::Observer, /*check_empty=*/true>
      observers_;

  base::WeakPtrFactory<ScriptPasswordChangeActuator> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_PASSWORD_MANAGER_PASSWORD_CHANGE_SCRIPT_PASSWORD_CHANGE_ACTUATOR_H_
