// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_PASSWORDS_MODEL_IOS_CHROME_PASSWORD_MANAGER_CLIENT_H_
#define IOS_CHROME_BROWSER_PASSWORDS_MODEL_IOS_CHROME_PASSWORD_MANAGER_CLIENT_H_

#import <memory>
#import <optional>
#import <string>

#import "base/memory/weak_ptr.h"
#import "base/scoped_observation.h"
#import "base/time/time.h"
#import "components/autofill/core/common/language_code.h"
#import "components/password_manager/core/browser/leak_detection_dialog_utils.h"
#import "components/password_manager/core/browser/password_feature_manager_impl.h"
#import "components/password_manager/core/browser/password_manager.h"
#import "components/password_manager/core/browser/password_manager_client.h"
#import "components/password_manager/core/browser/password_manager_client_helper.h"
#import "components/password_manager/core/browser/password_manager_metrics_recorder.h"
#import "components/password_manager/core/browser/password_manager_metrics_util.h"
#import "components/password_manager/core/browser/password_reuse_manager.h"
#import "components/password_manager/core/browser/sync_credentials_filter.h"
#import "components/password_manager/core/browser/undo_password_change_controller.h"
#import "components/password_manager/ios/password_manager_client_bridge.h"
#import "components/prefs/pref_member.h"
#import "components/sync/service/sync_service.h"
#import "ios/chrome/browser/safe_browsing/model/input_event_observer.h"
#import "ios/chrome/browser/safe_browsing/model/password_protection_java_script_feature.h"
#import "ios/web/public/web_state.h"
#import "ios/web/public/web_state_observer.h"
#import "services/metrics/public/cpp/ukm_source_id.h"

class GURL;
class ProfileIOS;

namespace device_reauth {
class DeviceAuthAvailabilityChecker;
class DeviceAuthenticator;
}  // namespace device_reauth

namespace autofill {
class LogManager;
class LogRouter;
}  // namespace autofill

namespace password_manager {
class PasswordFormManagerForUI;
class PasswordManagerDriver;
}  // namespace password_manager

namespace safe_browsing {
enum class WarningAction;
}

namespace webauthn {
class PasskeyTabHelper;
}

@protocol IOSChromePasswordManagerClientBridge <PasswordManagerClientBridge>

@property(readonly, nonatomic) ProfileIOS* profile;

@end

// Histogram names for Touch to Fill submission metrics.
inline constexpr char kTouchToFillTimeToSuccessfulLoginHistogram[] =
    "PasswordManager.TouchToFill.TimeToSuccessfulLogin";
inline constexpr char kTouchToFillSuccessfulSubmissionWasObservedHistogram[] =
    "PasswordManager.TouchToFill.SuccessfulSubmissionWasObserved";

// An iOS implementation of password_manager::PasswordManagerClient.
// TODO(crbug.com/41456340): write unit tests for this class.
class IOSChromePasswordManagerClient
    : public password_manager::PasswordManagerClient {
 public:
  explicit IOSChromePasswordManagerClient(
      id<IOSChromePasswordManagerClientBridge> bridge);

  IOSChromePasswordManagerClient(const IOSChromePasswordManagerClient&) =
      delete;
  IOSChromePasswordManagerClient& operator=(
      const IOSChromePasswordManagerClient&) = delete;

  ~IOSChromePasswordManagerClient() override;

  // password_manager::PasswordManagerClient implementation.
  bool PromptUserToSaveOrUpdatePassword(
      std::unique_ptr<password_manager::PasswordFormManagerForUI> form_to_save,
      bool update_password) override;
  void PromptUserToMovePasswordToAccount(
      std::unique_ptr<password_manager::PasswordFormManagerForUI> form_to_move)
      override;
  void ShowManualFallbackForSaving(
      std::unique_ptr<password_manager::PasswordFormManagerForUI> form_to_save,
      bool has_generated_password,
      bool is_update) override;
  void HideManualFallbackForSaving() override;
  void FocusedInputChanged(
      password_manager::PasswordManagerDriver* driver,
      autofill::FieldRendererId focused_field_id,
      autofill::mojom::FocusedFieldType focused_field_type) override;
  bool PromptUserToChooseCredentials(
      std::vector<std::unique_ptr<password_manager::PasswordForm>> local_forms,
      const url::Origin& origin,
      CredentialsCallback callback) override;
  bool IsReauthBeforeFillingRequired(
      device_reauth::DeviceAuthAvailabilityChecker* checker) override;
  bool IsReauthBeforeFillingRequiredLegacy(
      device_reauth::DeviceAuthenticator* authenticator) override;
  std::unique_ptr<device_reauth::DeviceAuthAvailabilityChecker>
  GetDeviceAuthAvailabilityChecker() override;
  std::unique_ptr<device_reauth::DeviceAuthenticator> GetDeviceAuthenticator()
      override;
  void AutomaticPasswordSave(
      std::unique_ptr<password_manager::PasswordFormManagerForUI>
          saved_form_manager,
      bool is_update_confirmation) override;
  void PromptUserToEnableAutosignin() override;
  bool IsOffTheRecord() const override;
  const password_manager::PasswordManager* GetPasswordManager() const override;
  const password_manager::PasswordFeatureManager* GetPasswordFeatureManager()
      const override;
  PrefService* GetPrefs() const override;
  PrefService* GetLocalStatePrefs() const override;
  metrics::ProfileMetricsService* GetProfileMetricsService() override;
  const syncer::SyncService* GetSyncService() const override;
  affiliations::AffiliationService* GetAffiliationService() override;
  password_manager::PasswordStoreInterface* GetProfilePasswordStore()
      const override;
  password_manager::PasswordStoreInterface* GetAccountPasswordStore()
      const override;
  password_manager::PasswordReuseManager* GetPasswordReuseManager()
      const override;
  password_manager::PasswordChangeServiceInterface* GetPasswordChangeService()
      const override;
  void NotifyUserAutoSignin(
      std::vector<std::unique_ptr<password_manager::PasswordForm>> local_forms,
      const url::Origin& origin) override;
  void NotifyUserCouldBeAutoSignedIn(
      std::unique_ptr<password_manager::PasswordForm> form) override;
  void NotifySuccessfulLoginWithExistingPassword(
      std::unique_ptr<password_manager::PasswordFormManagerForUI>
          submitted_manager) override;
  void NotifyOnSuccessfulLogin(
      const std::u16string& submitted_username) override;
  void StartSubmissionTrackingAfterTouchToFill(
      const std::u16string& filled_username) override;
  void ResetSubmissionTrackingAfterTouchToFill() override;
  bool IsPasswordChangeOngoing() override;
  bool IsActorTaskActive() const override;
  bool HasActorTaskOnTab() const override;
  void MaybeReportEnterpriseLoginEvent(
      const GURL& url,
      bool is_federated,
      const url::SchemeHostPort& federated_origin,
      const std::u16string& login_user_name) const override;
  void MaybeReportEnterprisePasswordBreachEvent(
      const std::vector<std::pair<GURL, std::u16string>>& identities)
      const override;
  void NotifyStorePasswordCalled() override;
  void NotifyUserCredentialsWereLeaked(
      password_manager::LeakedPasswordDetails details) override;
  void NotifyKeychainError() override;
  bool IsSavingAndFillingEnabled(const url::Origin& origin) const override;
  bool IsFillingEnabled(const url::Origin& origin) const override;
  bool IsFieldFilledWithOtp(autofill::FormGlobalId form_id,
                            autofill::FieldGlobalId field_id) override;
  bool IsCommittedMainFrameSecure() const override;
  const GURL& GetLastCommittedURL() const override;
  url::Origin GetLastCommittedOrigin() const override;
  autofill::LanguageCode GetPageLanguage() const override;
  const password_manager::CredentialsFilter* GetStoreResultFilter()
      const override;
  autofill::LogManager* GetCurrentLogManager() override;
  ukm::SourceId GetUkmSourceId() override;
  password_manager::PasswordManagerMetricsRecorder* GetMetricsRecorder()
      override;
  signin::IdentityManager* GetIdentityManager() override;
  const signin::IdentityManager* GetIdentityManager() const override;
  scoped_refptr<network::SharedURLLoaderFactory> GetURLLoaderFactory() override;
  password_manager::PasswordRequirementsService*
  GetPasswordRequirementsService() override;
  void UpdateFormManagers() override;
  bool IsIsolationForPasswordSitesEnabled() const override;
  bool IsNewTabPage() const override;
  password_manager::WebAuthnCredentialsDelegate*
  GetWebAuthnCredentialsDelegateForDriver(
      password_manager::PasswordManagerDriver* driver) override;
  safe_browsing::PasswordProtectionService* GetPasswordProtectionService()
      const override;
  autofill::AutofillCrowdsourcingManager* GetAutofillCrowdsourcingManager()
      override;
  password_manager::UndoPasswordChangeController*
  GetUndoPasswordChangeController() override;

  // Tears down the `UndoPasswordChangeController` before `PasswordManager`
  // destruction. Subsequent calls to `GetUndoPasswordChangeController()` return
  // `nullptr`.
  void ResetUndoPasswordChangeController();

 private:
  // Returns the PasskeyTabHelper for the associated web state, or nullptr.
  webauthn::PasskeyTabHelper* GetPasskeyTabHelper() const;

  // Records a successful password login on the associated web state from
  // `form_manager` to establish automatic passkey upgrade eligibility.
  void RecordPasswordLogin(
      const password_manager::PasswordFormManagerForUI* form_manager);

  __weak id<IOSChromePasswordManagerClientBridge> bridge_;

  password_manager::PasswordFeatureManagerImpl password_feature_manager_;

  // The preference associated with
  // password_manager::prefs::kCredentialsEnableService.
  BooleanPrefMember saving_passwords_enabled_;

  const password_manager::SyncCredentialsFilter credentials_filter_;

  const raw_ptr<autofill::LogRouter> log_router_;
  std::unique_ptr<autofill::LogManager> log_manager_;

  // Recorder of metrics that is associated with the last committed navigation
  // of the tab owning this ChromePasswordManagerClient. May be unset at
  // times. Sends statistics on destruction.
  std::optional<password_manager::PasswordManagerMetricsRecorder>
      metrics_recorder_;

  // Helper for performing logic that is common between
  // ChromePasswordManagerClient and IOSChromePasswordManagerClient.
  password_manager::PasswordManagerClientHelper helper_;

  // Controller tracking password changes that can be undone. Initialized
  // in-place and reset via `ResetUndoPasswordChangeController()` before
  // `PasswordManager` teardown.
  std::optional<password_manager::UndoPasswordChangeController>
      undo_password_change_controller_;

  // State tracking credential data and timestamp when Touch to Fill was used.
  struct TouchToFillState {
    std::u16string username;
    base::TimeTicks fill_time;
  };

  std::optional<TouchToFillState> touch_to_fill_state_;

  base::WeakPtrFactory<IOSChromePasswordManagerClient> weak_factory_{this};
};

#endif  // IOS_CHROME_BROWSER_PASSWORDS_MODEL_IOS_CHROME_PASSWORD_MANAGER_CLIENT_H_
