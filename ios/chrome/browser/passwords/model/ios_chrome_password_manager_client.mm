// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/passwords/model/ios_chrome_password_manager_client.h"

#import <memory>
#import <optional>
#import <utility>

#import "base/feature_list.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/metrics/histogram_functions.h"
#import "base/notimplemented.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversions.h"
#import "base/time/time.h"
#import "base/types/optional_util.h"
#import "components/autofill/core/browser/integrators/password_manager/password_manager_autofill_helper_delegate.h"
#import "components/autofill/core/browser/logging/log_manager.h"
#import "components/autofill/core/browser/logging/log_router.h"
#import "components/autofill/ios/browser/autofill_client_ios.h"
#import "components/device_reauth/device_auth_availability_checker.h"
#import "components/device_reauth/device_authenticator.h"
#import "components/device_reauth/device_authenticator_common.h"
#import "components/enterprise/connectors/core/features.h"
#import "components/enterprise/connectors/core/reporting_event_router.h"
#import "components/keyed_service/core/service_access_type.h"
#import "components/password_manager/core/browser/features/password_features.h"
#import "components/password_manager/core/browser/password_form.h"
#import "components/password_manager/core/browser/password_form_manager_for_ui.h"
#import "components/password_manager/core/browser/password_manager.h"
#import "components/password_manager/core/browser/password_manager_constants.h"
#import "components/password_manager/core/browser/password_manager_driver.h"
#import "components/password_manager/core/browser/password_requirements_service.h"
#import "components/password_manager/core/browser/password_sync_util.h"
#import "components/password_manager/core/common/password_manager_pref_names.h"
#import "components/password_manager/ios/ios_password_manager_driver.h"
#import "components/password_manager/ios/password_manager_ios_util.h"
#import "components/sync/service/sync_service.h"
#import "components/translate/core/browser/language_state.h"
#import "components/translate/core/browser/translate_manager.h"
#import "components/ukm/ios/ukm_url_recorder.h"
#import "components/webauthn/ios/features.h"
#import "components/webauthn/ios/ios_webauthn_credentials_delegate_factory.h"
#import "components/webauthn/ios/passkey_tab_helper.h"
#import "ios/chrome/browser/device_reauth/model/ios_device_auth_availability_checker.h"
#import "ios/chrome/browser/device_reauth/model/ios_device_authenticator_factory.h"
#import "ios/chrome/browser/device_reauth/model/reauthentication_service.h"
#import "ios/chrome/browser/device_reauth/model/reauthentication_service_factory.h"
#import "ios/chrome/browser/enterprise/connectors/reporting/ios_reporting_event_router_factory.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_control_state.h"
#import "ios/chrome/browser/metrics/model/ios_profile_metrics_service_factory.h"
#import "ios/chrome/browser/passwords/model/features.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_account_password_store_factory.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_password_reuse_manager_factory.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_profile_password_store_factory.h"
#import "ios/chrome/browser/passwords/model/ios_password_requirements_service_factory.h"
#import "ios/chrome/browser/passwords/model/password_manager_log_router_factory.h"
#import "ios/chrome/browser/passwords/model/password_manager_reauth_util.h"
#import "ios/chrome/browser/safe_browsing/model/chrome_password_protection_service.h"
#import "ios/chrome/browser/safe_browsing/model/chrome_password_protection_service_factory.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/credential_provider_promo_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/public/features/system_flags.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/translate/model/chrome_ios_translate_client.h"
#import "ios/web/public/web_state.h"
#import "net/cert/cert_status_flags.h"
#import "services/metrics/public/cpp/metrics_utils.h"
#import "services/metrics/public/cpp/ukm_builders.h"
#import "services/metrics/public/cpp/ukm_recorder.h"
#import "services/network/public/cpp/shared_url_loader_factory.h"
#import "url/gurl.h"
#import "url/origin.h"

using password_manager::PasswordFormManagerForUI;
using password_manager::PasswordManagerMetricsRecorder;
using password_manager::PasswordStore;
using password_manager::PasswordStoreInterface;
using password_manager::metrics_util::PasswordType;

namespace {

// The check was triggered by the user entering a password on a webpage.
inline constexpr char kPasswordBreachEntryTrigger[] = "PASSWORD_ENTRY";

// Threshold within which a login submission is associated with Touch to Fill.
constexpr base::TimeDelta kTouchToFillSubmissionTimeout = base::Minutes(1);

// Returns the actor control state for `web_state`, or std::nullopt if
// unavailable.
std::optional<actor::ActorControlState> GetActorControlState(
    web::WebState* web_state) {
  if (!web_state) {
    return std::nullopt;
  }
  ActorTabHelper* actor_tab_helper = ActorTabHelper::FromWebState(web_state);
  if (!actor_tab_helper) {
    return std::nullopt;
  }
  return actor_tab_helper->GetControlState();
}

}  // namespace

IOSChromePasswordManagerClient::IOSChromePasswordManagerClient(
    id<IOSChromePasswordManagerClientBridge> bridge)
    : bridge_(bridge),
      password_feature_manager_(
          GetPrefs(),
          GetLocalStatePrefs(),
          SyncServiceFactory::GetForProfileIfExists(bridge_.profile)),
      credentials_filter_(this),
      log_router_(
          ios::PasswordManagerLogRouterFactory::GetForProfile(bridge_.profile)),
      helper_(this) {
  saving_passwords_enabled_.Init(
      password_manager::prefs::kCredentialsEnableService, GetPrefs());
}

IOSChromePasswordManagerClient::~IOSChromePasswordManagerClient() = default;

bool IOSChromePasswordManagerClient::PromptUserToChooseCredentials(
    std::vector<std::unique_ptr<password_manager::PasswordForm>> local_forms,
    const url::Origin& origin,
    CredentialsCallback callback) {
  NOTIMPLEMENTED();
  return false;
}

// Keep `IsReauthBeforeFillingRequired()` and
// `IsReauthBeforeFillingRequiredLegacy()` in sync with
// `CheckIfPasswordManagerReauthBeforeFillingRequired()` in
// `password_manager_reauth_util.mm`, which implements the same policy
// asynchronously.
bool IOSChromePasswordManagerClient::IsReauthBeforeFillingRequired(
    device_reauth::DeviceAuthAvailabilityChecker* checker) {
  CHECK(checker);
  return checker->CanAuthenticateWithBiometricOrScreenLock();
}

bool IOSChromePasswordManagerClient::IsReauthBeforeFillingRequiredLegacy(
    device_reauth::DeviceAuthenticator* authenticator) {
  CHECK(authenticator);
  return authenticator->CanAuthenticateWithBiometricOrScreenLock();
}

std::unique_ptr<device_reauth::DeviceAuthAvailabilityChecker>
IOSChromePasswordManagerClient::GetDeviceAuthAvailabilityChecker() {
  ProfileIOS* profile = bridge_.profile;
  CHECK(profile);
  id<ReauthenticationProtocol> reauthModule =
      ReauthenticationServiceFactory::GetForProfile(profile)->GetReauthModule();
  return CreateIOSDeviceAuthAvailabilityChecker(reauthModule);
}

std::unique_ptr<device_reauth::DeviceAuthenticator>
IOSChromePasswordManagerClient::GetDeviceAuthenticator() {
  ProfileIOS* profile = bridge_.profile;
  CHECK(profile);
  id<ReauthenticationProtocol> reauthModule =
      ReauthenticationServiceFactory::GetForProfile(profile)->GetReauthModule();
  DeviceAuthenticatorProxy* proxy =
      DeviceAuthenticatorProxyFactory::GetForProfile(profile);
  return CreatePasswordManagerDeviceAuthenticator(reauthModule, proxy);
}

bool IOSChromePasswordManagerClient::PromptUserToSaveOrUpdatePassword(
    std::unique_ptr<PasswordFormManagerForUI> form_to_save,
    bool update_password) {
  if (form_to_save->IsBlocklisted()) {
    return false;
  }

  RecordPasswordLogin(form_to_save.get());

  [bridge_ removePasswordInfoBarManualFallback:YES];

  if (update_password) {
    [bridge_ showUpdatePasswordInfoBar:std::move(form_to_save) manual:NO];
  } else {
    [bridge_ showSavePasswordInfoBar:std::move(form_to_save) manual:NO];
  }

  return true;
}

void IOSChromePasswordManagerClient::PromptUserToMovePasswordToAccount(
    std::unique_ptr<password_manager::PasswordFormManagerForUI> form_to_move) {
  NOTIMPLEMENTED();
}

void IOSChromePasswordManagerClient::ShowManualFallbackForSaving(
    std::unique_ptr<password_manager::PasswordFormManagerForUI> form_to_save,
    bool has_generated_password,
    bool is_update) {
  if (is_update) {
    [bridge_ showUpdatePasswordInfoBar:std::move(form_to_save) manual:YES];
  } else {
    [bridge_ showSavePasswordInfoBar:std::move(form_to_save) manual:YES];
  }
}

void IOSChromePasswordManagerClient::HideManualFallbackForSaving() {
  [bridge_ removePasswordInfoBarManualFallback:YES];
}

void IOSChromePasswordManagerClient::FocusedInputChanged(
    password_manager::PasswordManagerDriver* driver,
    autofill::FieldRendererId focused_field_id,
    autofill::mojom::FocusedFieldType focused_field_type) {
  NOTIMPLEMENTED();
}

void IOSChromePasswordManagerClient::AutomaticPasswordSave(
    std::unique_ptr<PasswordFormManagerForUI> saved_form_manager,
    bool is_update_confirmation) {
  RecordPasswordLogin(saved_form_manager.get());

  if (base::FeatureList::IsEnabled(kPasswordSavedInfobar)) {
    [bridge_ showPasswordSavedInfoBar:std::move(saved_form_manager)];
  }
}

void IOSChromePasswordManagerClient::PromptUserToEnableAutosignin() {
  NOTIMPLEMENTED();
}

bool IOSChromePasswordManagerClient::IsOffTheRecord() const {
  return (bridge_.profile)->IsOffTheRecord();
}

const password_manager::PasswordManager*
IOSChromePasswordManagerClient::GetPasswordManager() const {
  return bridge_.passwordManager;
}

const password_manager::PasswordFeatureManager*
IOSChromePasswordManagerClient::GetPasswordFeatureManager() const {
  return &password_feature_manager_;
}

PrefService* IOSChromePasswordManagerClient::GetPrefs() const {
  return (bridge_.profile)->GetPrefs();
}

PrefService* IOSChromePasswordManagerClient::GetLocalStatePrefs() const {
  return GetApplicationContext()->GetLocalState();
}

metrics::ProfileMetricsService*
IOSChromePasswordManagerClient::GetProfileMetricsService() {
  return IOSProfileMetricsServiceFactory::GetForProfile(bridge_.profile);
}

const syncer::SyncService* IOSChromePasswordManagerClient::GetSyncService()
    const {
  return SyncServiceFactory::GetForProfileIfExists(bridge_.profile);
}

affiliations::AffiliationService*
IOSChromePasswordManagerClient::GetAffiliationService() {
  // Not used on IOS platform.
  return nullptr;
}

PasswordStoreInterface*
IOSChromePasswordManagerClient::GetProfilePasswordStore() const {
  return IOSChromeProfilePasswordStoreFactory::GetForProfile(
             bridge_.profile, ServiceAccessType::EXPLICIT_ACCESS)
      .get();
}

PasswordStoreInterface*
IOSChromePasswordManagerClient::GetAccountPasswordStore() const {
  return IOSChromeAccountPasswordStoreFactory::GetForProfile(
             bridge_.profile, ServiceAccessType::EXPLICIT_ACCESS)
      .get();
}

password_manager::PasswordReuseManager*
IOSChromePasswordManagerClient::GetPasswordReuseManager() const {
  return IOSChromePasswordReuseManagerFactory::GetForProfile(bridge_.profile);
}

password_manager::PasswordChangeServiceInterface*
IOSChromePasswordManagerClient::GetPasswordChangeService() const {
  return nullptr;
}

void IOSChromePasswordManagerClient::NotifyUserAutoSignin(
    std::vector<std::unique_ptr<password_manager::PasswordForm>> local_forms,
    const url::Origin& origin) {
  NOTIMPLEMENTED();
}

void IOSChromePasswordManagerClient::NotifyUserCouldBeAutoSignedIn(
    std::unique_ptr<password_manager::PasswordForm> form) {
  helper_.NotifyUserCouldBeAutoSignedIn(std::move(form));
}

void IOSChromePasswordManagerClient::NotifySuccessfulLoginWithExistingPassword(
    std::unique_ptr<password_manager::PasswordFormManagerForUI>
        submitted_manager) {
  RecordPasswordLogin(submitted_manager.get());
  helper_.NotifySuccessfulLoginWithExistingPassword(
      std::move(submitted_manager));
  [bridge_
      showCredentialProviderPromo:CredentialProviderPromoTrigger::
                                      SuccessfulLoginUsingExistingPassword];
  GetLocalStatePrefs()->SetTime(prefs::kIosSuccessfulLoginWithExistingPassword,
                                base::Time::Now());
}

bool IOSChromePasswordManagerClient::IsPasswordChangeOngoing() {
  return false;
}

bool IOSChromePasswordManagerClient::IsActorTaskActive() const {
  return GetActorControlState(bridge_.webState) ==
         actor::ActorControlState::kActorControlled;
}

bool IOSChromePasswordManagerClient::HasActorTaskOnTab() const {
  std::optional<actor::ActorControlState> control_state =
      GetActorControlState(bridge_.webState);
  return control_state.has_value() &&
         control_state != actor::ActorControlState::kInactive;
}

void IOSChromePasswordManagerClient::MaybeReportEnterpriseLoginEvent(
    const GURL& url,
    bool is_federated,
    const url::SchemeHostPort& federated_origin,
    const std::u16string& login_user_name) const {
  if (!bridge_.profile) {
    return;
  }

  enterprise_connectors::ReportingEventRouter* router =
      enterprise_connectors::IOSReportingEventRouterFactory::GetForProfile(
          bridge_.profile);
  CHECK(router);

  // The router is responsible for checking if the reporting of this event type
  // is enabled by the admin.
  router->OnLoginEvent(url, is_federated, federated_origin, login_user_name,
                       /*initiator=*/std::nullopt);
}

void IOSChromePasswordManagerClient::MaybeReportEnterprisePasswordBreachEvent(
    const std::vector<std::pair<GURL, std::u16string>>& identities) const {
  if (!bridge_.profile) {
    return;
  }

  enterprise_connectors::ReportingEventRouter* router =
      enterprise_connectors::IOSReportingEventRouterFactory::GetForProfile(
          bridge_.profile);
  CHECK(router);

  // The router is responsible for checking if the reporting of this event type
  // is enabled by the admin.
  router->OnPasswordBreach(kPasswordBreachEntryTrigger, identities);
}

void IOSChromePasswordManagerClient::NotifyStorePasswordCalled() {
  helper_.NotifyStorePasswordCalled();
}

void IOSChromePasswordManagerClient::NotifyUserCredentialsWereLeaked(
    password_manager::LeakedPasswordDetails details) {
  [bridge_ showPasswordBreachForLeakType:details.leak_type
                                     URL:details.credentials.url
                                username:details.credentials.username_value];
}

void IOSChromePasswordManagerClient::NotifyKeychainError() {}

void IOSChromePasswordManagerClient::NotifyOnSuccessfulLogin(
    const std::u16string& submitted_username) {
  if (!touch_to_fill_state_) {
    return;
  }

  const base::TimeDelta delta =
      base::TimeTicks::Now() - touch_to_fill_state_->fill_time;
  // Filter out unrelated logins or negative elapsed times (e.g. clock anomaly).
  if (delta >= base::TimeDelta() && delta < kTouchToFillSubmissionTimeout &&
      touch_to_fill_state_->username == submitted_username) {
    base::UmaHistogramMediumTimes(kTouchToFillTimeToSuccessfulLoginHistogram,
                                  delta);
    ukm::builders::TouchToFill_TimeToSuccessfulLogin(GetUkmSourceId())
        .SetTimeToSuccessfulLogin(
            ukm::GetExponentialBucketMinForUserTiming(delta.InMilliseconds()))
        .Record(ukm::UkmRecorder::Get());

    base::UmaHistogramBoolean(
        kTouchToFillSuccessfulSubmissionWasObservedHistogram, true);
    touch_to_fill_state_.reset();
  } else {
    ResetSubmissionTrackingAfterTouchToFill();
  }
}

void IOSChromePasswordManagerClient::StartSubmissionTrackingAfterTouchToFill(
    const std::u16string& filled_username) {
  touch_to_fill_state_ = {
      .username = filled_username,
      .fill_time = base::TimeTicks::Now(),
  };
}

void IOSChromePasswordManagerClient::ResetSubmissionTrackingAfterTouchToFill() {
  if (touch_to_fill_state_) {
    base::UmaHistogramBoolean(
        kTouchToFillSuccessfulSubmissionWasObservedHistogram, false);
    touch_to_fill_state_.reset();
  }
}

bool IOSChromePasswordManagerClient::IsSavingAndFillingEnabled(
    const url::Origin& origin,
    base::optional_ref<const GURL> url) const {
  return *saving_passwords_enabled_ && !IsOffTheRecord() &&
         !net::IsCertStatusError(GetMainFrameCertStatus()) &&
         IsFillingEnabled(origin, url);
}

bool IOSChromePasswordManagerClient::IsFillingEnabled(
    const url::Origin& origin,
    base::optional_ref<const GURL> url) const {
  if (origin.opaque() &&
      base::FeatureList::IsEnabled(
          password_manager::features::kPasswordBlockOpaqueOrigins)) {
    return false;
  }

  if (url && !base::FeatureList::IsEnabled(
                 password_manager::features::kPasswordBlockOpaqueOrigins)) {
    return url->DeprecatedGetOriginAsURL() !=
           GURL(password_manager::kPasswordManagerAccountDashboardURL);
  }

  return origin != url::Origin::Create(GURL(
                       password_manager::kPasswordManagerAccountDashboardURL));
}

bool IOSChromePasswordManagerClient::IsFieldFilledWithOtp(
    autofill::FormGlobalId form_id,
    autofill::FieldGlobalId field_id) {
  auto* autofill_client =
      autofill::AutofillClientIOS::FromWebState(bridge_.webState);
  if (!autofill_client) {
    return false;
  }
  auto* helper = autofill_client->GetPasswordManagerAutofillHelper();
  if (!helper) {
    return false;
  }
  return helper->IsFieldFilledWithOtp(form_id, field_id);
}

bool IOSChromePasswordManagerClient::IsCommittedMainFrameSecure() const {
  return password_manager::WebStateContentIsSecureHtml(bridge_.webState);
}

const GURL& IOSChromePasswordManagerClient::GetLastCommittedURL() const {
  return bridge_.lastCommittedURL;
}

url::Origin IOSChromePasswordManagerClient::GetLastCommittedOrigin() const {
  return url::Origin::Create(bridge_.lastCommittedURL);
}

autofill::LanguageCode IOSChromePasswordManagerClient::GetPageLanguage() const {
  web::WebState* web_state = bridge_.webState;
  if (!web_state) {
    return autofill::LanguageCode();
  }
  ChromeIOSTranslateClient* translate_client =
      ChromeIOSTranslateClient::FromWebState(web_state);
  if (!translate_client) {
    return autofill::LanguageCode();
  }
  translate::TranslateManager* translate_manager =
      translate_client->GetTranslateManager();
  if (!translate_manager) {
    return autofill::LanguageCode();
  }
  return autofill::LanguageCode(
      translate_manager->GetLanguageState()->source_language());
}

const password_manager::CredentialsFilter*
IOSChromePasswordManagerClient::GetStoreResultFilter() const {
  return &credentials_filter_;
}

autofill::LogManager* IOSChromePasswordManagerClient::GetCurrentLogManager() {
  if (!log_manager_ && log_router_ && log_router_->HasReceivers()) {
    log_manager_ =
        autofill::LogManager::Create(log_router_, base::RepeatingClosure());
  }
  return log_manager_.get();
}

ukm::SourceId IOSChromePasswordManagerClient::GetUkmSourceId() {
  return bridge_.webState
             ? ukm::GetSourceIdForWebStateDocument(bridge_.webState)
             : ukm::kInvalidSourceId;
}

PasswordManagerMetricsRecorder*
IOSChromePasswordManagerClient::GetMetricsRecorder() {
  if (!metrics_recorder_) {
    metrics_recorder_.emplace(GetUkmSourceId());
  }
  return base::OptionalToPtr(metrics_recorder_);
}

signin::IdentityManager* IOSChromePasswordManagerClient::GetIdentityManager() {
  return IdentityManagerFactory::GetForProfile(bridge_.profile);
}

const signin::IdentityManager*
IOSChromePasswordManagerClient::GetIdentityManager() const {
  return IdentityManagerFactory::GetForProfile(bridge_.profile);
}

scoped_refptr<network::SharedURLLoaderFactory>
IOSChromePasswordManagerClient::GetURLLoaderFactory() {
  return (bridge_.profile)->GetSharedURLLoaderFactory();
}

password_manager::PasswordRequirementsService*
IOSChromePasswordManagerClient::GetPasswordRequirementsService() {
  return IOSPasswordRequirementsServiceFactory::GetForProfile(bridge_.profile);
}

void IOSChromePasswordManagerClient::UpdateFormManagers() {
  bridge_.passwordManager->UpdateFormManagers();
}

bool IOSChromePasswordManagerClient::IsIsolationForPasswordSitesEnabled()
    const {
  return false;
}

bool IOSChromePasswordManagerClient::IsNewTabPage() const {
  return false;
}

password_manager::WebAuthnCredentialsDelegate*
IOSChromePasswordManagerClient::GetWebAuthnCredentialsDelegateForDriver(
    password_manager::PasswordManagerDriver* driver) {
  if (!base::FeatureList::IsEnabled(kIOSPasskeyModalLoginWithShim) &&
      !base::FeatureList::IsEnabled(kIOSPasskeyConditionalLoginWithShim)) {
    return nullptr;
  }

  return webauthn::IOSWebAuthnCredentialsDelegateFactory::GetFactory(
             bridge_.webState)
      ->GetDelegateForFrameId(
          static_cast<IOSPasswordManagerDriver*>(driver)->web_frame_id());
}

safe_browsing::PasswordProtectionService*
IOSChromePasswordManagerClient::GetPasswordProtectionService() const {
  return ChromePasswordProtectionServiceFactory::GetForProfile(bridge_.profile);
}

autofill::AutofillCrowdsourcingManager*
IOSChromePasswordManagerClient::GetAutofillCrowdsourcingManager() {
  if (!base::FeatureList::IsEnabled(
          kPasswordManagerEnableCrowdsourcingUploads)) {
    return nullptr;
  }
  web::WebState* web_state = bridge_.webState;
  CHECK(web_state);

  auto* autofill_client = autofill::AutofillClientIOS::FromWebState(web_state);
  CHECK(autofill_client);

  return &autofill_client->GetCrowdsourcingManager();
}

webauthn::PasskeyTabHelper*
IOSChromePasswordManagerClient::GetPasskeyTabHelper() const {
  web::WebState* web_state = bridge_.webState;
  if (!web_state) {
    return nullptr;
  }
  return webauthn::PasskeyTabHelper::FromWebState(web_state);
}

void IOSChromePasswordManagerClient::RecordPasswordLogin(
    const password_manager::PasswordFormManagerForUI* form_manager) {
  if (!form_manager) {
    return;
  }
  const auto& credentials = form_manager->GetPendingCredentials();
  url::Origin origin = url::Origin::Create(credentials.url);
  if (origin.opaque()) {
    return;
  }
  auto* passkey_tab_helper = GetPasskeyTabHelper();
  if (!passkey_tab_helper) {
    return;
  }
  passkey_tab_helper->RecordPasswordLogin(
      base::UTF16ToUTF8(credentials.username_value), origin);
}
