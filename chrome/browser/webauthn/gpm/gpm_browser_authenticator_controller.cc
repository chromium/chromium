// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/webauthn/gpm/gpm_browser_authenticator_controller.h"

#include <algorithm>
#include <iterator>
#include <tuple>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/notimplemented.h"
#include "base/notreached.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/trusted_vault/trusted_vault_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/passwords/passwords_client_ui_delegate.h"
#include "chrome/browser/ui/webauthn/user_actions.h"
#include "chrome/browser/webauthn/enclave_manager_factory.h"
#include "chrome/browser/webauthn/gpm/gpm_pin.h"
#include "chrome/browser/webauthn/gpm/local_gpm_passkeys_util.h"
#include "chrome/browser/webauthn/gpm/local_user_verification.h"
#include "chrome/browser/webauthn/gpm_enclave_controller.h"
#include "chrome/browser/webauthn/gpm_pin_availability.h"
#include "chrome/browser/webauthn/gpm_pin_service_factory.h"
#include "chrome/browser/webauthn/passkey_model_factory.h"
#include "chrome/browser/webauthn/webauthn_metrics_util.h"
#include "chrome/browser/webauthn/webauthn_pref_names.h"
#include "components/device_event_log/device_event_log.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/sync/protocol/webauthn_credential_specifics.pb.h"
#include "components/tabs/public/tab_interface.h"
#include "components/trusted_vault/trusted_vault_key_and_version.h"
#include "components/trusted_vault/trusted_vault_server_constants.h"
#include "components/trusted_vault/trusted_vault_service.h"
#include "components/webauthn/core/browser/gpm_user_verification_policy.h"
#include "components/webauthn/core/browser/passkey_model.h"
#include "components/webauthn/core/browser/passkey_model_utils.h"
#include "components/webauthn/core/browser/webauthn_metrics_util.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "crypto/process_bound_string.h"
#include "device/fido/public/fido_constants.h"
#include "device/fido/public/fido_types.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"

namespace {

using Step = AuthenticatorRequestDialogModel::Step;

// Maximum time to wait for security domain state before falling back to the
// mechanism selection sheet when GPM is selected while still loading.
constexpr base::TimeDelta kLoadingTimeout = base::Milliseconds(500);

void ResetDeclinedBootstrappingCount(Profile* profile) {
  profile->GetPrefs()->SetInteger(
      webauthn::pref_names::kEnclaveDeclinedGPMBootstrappingCount, 0);
  profile->GetPrefs()->SetInteger(
      webauthn::pref_names::kEnclaveDeclinedGPMCredentialCreationCount, 0);
}

}  // namespace

GpmBrowserAuthenticatorController::GpmBrowserAuthenticatorController(
    content::RenderFrameHost& render_frame_host,
    AuthenticatorRequestDialogModel& model,
    const std::string& rp_id,
    device::FidoRequestType request_type,
    device::UserVerificationRequirement user_verification_requirement,
    RequestCallback request_callback)
    : render_frame_host_id_(render_frame_host.GetGlobalId()),
      rp_id_(rp_id),
      request_type_(request_type),
      user_verification_requirement_(user_verification_requirement),
      model_(model),
      request_callback_(std::move(request_callback)),
      loading_timeout_(
          GpmTickAndTaskRunnerProvider::GetTickClock(&render_frame_host)) {
  CHECK(webauthn::IsLocalGpmPasskeysEnabled());
  if (scoped_refptr<base::SequencedTaskRunner> task_runner =
          GpmTickAndTaskRunnerProvider::GetTaskRunner(&render_frame_host)) {
    loading_timeout_.SetTaskRunner(std::move(task_runner));
  }
  model_observer_.Observe(&*model_);

  Profile* const profile = GetProfile();
  // `TrustedVaultServiceFactory` returns null by default in `TestingProfile`
  // (`ServiceIsNULLWhileTesting()`).
  if (trusted_vault::TrustedVaultService* trusted_vault_service =
          TrustedVaultServiceFactory::GetForProfile(profile)) {
    trusted_vault_client_ = trusted_vault_service->GetTrustedVaultClient(
        trusted_vault::SecurityDomainId::kPasskeys);
    CHECK(trusted_vault_client_);
    trusted_vault_client_observer_.Observe(trusted_vault_client_);
  }

  webauthn::PasskeyModel* passkey_model =
      PasskeyModelFactory::GetForProfile(profile);
  CHECK(passkey_model);
  creds_ = passkey_model->GetPasskeys(
      rp_id_, webauthn::PasskeyModel::ShadowedCredentials::kExclude);
  std::erase_if(creds_, [](const auto& cred) { return cred.hidden(); });

  if (!trusted_vault_client_ ||
      (creds_.empty() &&
       request_type == device::FidoRequestType::kGetAssertion)) {
    FIDO_LOG(EVENT) << "GPM passkeys disabled";
    SetAccountState(AccountState::kNone);
    SetActive(EnclaveEnabledStatus::kDisabled);
    return;
  }

  auto* const identity_manager = IdentityManagerFactory::GetForProfile(profile);
  account_ =
      identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  CHECK(!account_.IsEmpty());
  GoogleServiceAuthError signin_error =
      identity_manager->GetErrorStateOfRefreshTokenForAccount(
          account_.account_id);
  if (signin_error.IsPersistentError()) {
    FIDO_LOG(EVENT) << "Recoverable sign-in error: " << signin_error.ToString();
    // TODO(crbug.com/570170982): Record a browser-authenticator event metric.
    SetAccountState(AccountState::kNone);
    SetActive(EnclaveEnabledStatus::kEnabledAndReauthNeeded);
    return;
  }

  gpm_pin_service_ = webauthn::GpmPinServiceFactory::GetForProfile(profile);
  CHECK(gpm_pin_service_);

  SetActive(EnclaveEnabledStatus::kEnabled);

  webauthn::IsLocalUserVerificationSupported(
      base::BindOnce(
          &GpmBrowserAuthenticatorController::OnLocalUvCapabilityKnown,
          weak_ptr_factory_.GetWeakPtr())
          .Then(base::BindOnce(&GpmBrowserAuthenticatorController::FetchKeys,
                               weak_ptr_factory_.GetWeakPtr())));
}

GpmBrowserAuthenticatorController::~GpmBrowserAuthenticatorController() =
    default;

std::optional<EnclaveUserVerificationMethod>
GpmBrowserAuthenticatorController::GetUserVerificationMethod() const {
  if (account_state_ != AccountState::kReady) {
    return std::nullopt;
  }
  return PickUserVerificationMethod();
}

bool GpmBrowserAuthenticatorController::is_active() const {
  return *is_active_;
}

bool GpmBrowserAuthenticatorController::ready_for_ui() const {
  return ready_for_ui_;
}

const std::vector<sync_pb::WebauthnCredentialSpecifics>&
GpmBrowserAuthenticatorController::creds() const {
  return creds_;
}

GpmBrowserAuthenticatorController::AccountReadyState
GpmBrowserAuthenticatorController::account_ready_state() const {
  switch (account_state_) {
    case AccountState::kLoading:
      return AccountReadyState::kLoading;
    case AccountState::kReady:
      return AccountReadyState::kReady;
    case AccountState::kNone:
    case AccountState::kRecoverable:
    case AccountState::kIrrecoverable:
    case AccountState::kEmpty:
      return AccountReadyState::kNotReady;
  }
}

void GpmBrowserAuthenticatorController::RunWhenAccountReady(
    base::OnceClosure callback) {
  if (account_state_ != AccountState::kLoading) {
    std::move(callback).Run();
    return;
  }

  CHECK(!waiting_for_account_state_);
  waiting_for_account_state_ = std::move(callback);
}

bool GpmBrowserAuthenticatorController::OnAuthenticatorError() {
  model_->SetStep(Step::kGPMError);
  return true;
}

void GpmBrowserAuthenticatorController::OnStepTransition() {
  const Step step = model_->step();
  // Cancel a pending GPM selection if the dialog moves to another step while
  // account state is still loading.
  if (waiting_for_account_state_ && step != Step::kNotStarted &&
      step != Step::kGPMConnecting) {
    loading_timeout_.Stop();
    waiting_for_account_state_.Reset();
  }
  if ((pin_operation_in_flight_ == PinOperation::kVerify &&
       step != Step::kGPMEnterPin && step != Step::kGPMEnterArbitraryPin) ||
      (pin_operation_in_flight_ == PinOperation::kSet &&
       step != Step::kGPMCreatePin && step != Step::kGPMCreateArbitraryPin &&
       step != Step::kGPMChangePin && step != Step::kGPMChangeArbitraryPin)) {
    CancelPendingOperations();
  }
}

void GpmBrowserAuthenticatorController::CancelAuthenticatorRequest() {
  CancelPendingOperations();
}

void GpmBrowserAuthenticatorController::OnGPMCreationSelected() {
  if (transaction_started_ || pin_operation_in_flight_) {
    return;
  }
  // Reset after each GPM selection to ensure correct metric emission.
  model_->in_onboarding_flow = false;

  if (account_state_ != AccountState::kLoading) {
    webauthn::metrics::RecordGPMMakeCredentialEvent(
        webauthn::metrics::GPMMakeCredentialEvents::kStarted);
  }

  switch (account_state_) {
    case AccountState::kReady:
      uv_method_ = PickUserVerificationMethod();
      switch (*uv_method_) {
        case EnclaveUserVerificationMethod::kUVKeyWithSystemUI:
        case EnclaveUserVerificationMethod::kUserPresenceOnly:
        case EnclaveUserVerificationMethod::kImplicit:
        case EnclaveUserVerificationMethod::kPIN:
          model_->SetStep(Step::kGPMCreatePasskey);
          break;
        case EnclaveUserVerificationMethod::kUVKeyWithChromeUI:
          model_->SetStep(Step::kGPMTouchID);
          break;
        case EnclaveUserVerificationMethod::kUnsatisfiable:
          HandleUnsatisfiableUv(Step::kGPMTrustThisComputerCreation);
          break;
        case EnclaveUserVerificationMethod::kDeferredUVKeyWithSystemUI:
        case EnclaveUserVerificationMethod::
            kNoUserVerificationAndNoUserPresence:
          NOTREACHED();
      }
      break;

    case AccountState::kRecoverable:
    case AccountState::kIrrecoverable:
      // TODO(crbug.com/570170982): Record a browser-authenticator event metric.
      model_->SetStep(Step::kGPMTrustThisComputerCreation);
      break;

    case AccountState::kLoading:
      waiting_for_account_state_ = base::BindOnce(
          &GpmBrowserAuthenticatorController::OnGPMCreationSelected,
          weak_ptr_factory_.GetWeakPtr());
      OnGpmSelectedWhileLoading();
      break;

    case AccountState::kEmpty:
      // TODO(crbug.com/570170982): Enter the GPM onboarding flow
      // (`Step::kGPMCreatePasskey` -> `Step::kGPMCreatePin`) once empty-domain
      // `kPasskeys` enrollment (crbug.com/597707729) is wired up.
      NOTIMPLEMENTED();
      break;
    case AccountState::kNone:
      model_->SetStep(Step::kGPMError);
      break;
  }
}

void GpmBrowserAuthenticatorController::OnGPMPasskeySelected(
    std::vector<uint8_t> credential_id) {
  if (transaction_started_ || pin_operation_in_flight_) {
    return;
  }
  selected_cred_id_ = std::move(credential_id);

  if (account_state_ != AccountState::kLoading) {
    webauthn::metrics::RecordGPMGetAssertionEvent(
        webauthn::metrics::GPMGetAssertionEvents::kStarted);
  }

  switch (account_state_) {
    case AccountState::kReady:
      uv_method_ = PickUserVerificationMethod();
      switch (*uv_method_) {
        case EnclaveUserVerificationMethod::kUserPresenceOnly:
        case EnclaveUserVerificationMethod::kImplicit:
          model_->DisableUiOrShowLoadingDialog();
          StartTransaction();
          break;
        case EnclaveUserVerificationMethod::kUVKeyWithSystemUI:
          model_->DisableUiOrShowLoadingDialog();
          PerformSystemUvAndStartTransaction();
          break;
        case EnclaveUserVerificationMethod::kUVKeyWithChromeUI:
          model_->SetStep(Step::kGPMTouchID);
          break;
        case EnclaveUserVerificationMethod::kPIN:
          PromptForPin();
          break;
        case EnclaveUserVerificationMethod::kUnsatisfiable:
          HandleUnsatisfiableUv(Step::kGPMTrustThisComputerAssertion);
          break;
        case EnclaveUserVerificationMethod::kDeferredUVKeyWithSystemUI:
        case EnclaveUserVerificationMethod::
            kNoUserVerificationAndNoUserPresence:
          NOTREACHED();
      }
      break;

    case AccountState::kRecoverable:
    case AccountState::kIrrecoverable:
      // TODO(crbug.com/570170982): Record a browser-authenticator event metric.
      model_->SetStep(Step::kGPMTrustThisComputerAssertion);
      break;

    case AccountState::kLoading:
      waiting_for_account_state_ = base::BindOnce(
          &GpmBrowserAuthenticatorController::OnGPMPasskeySelected,
          weak_ptr_factory_.GetWeakPtr(), *selected_cred_id_);
      OnGpmSelectedWhileLoading();
      break;

    case AccountState::kEmpty:
    case AccountState::kNone:
      model_->SetStep(Step::kGPMError);
      break;
  }
}

void GpmBrowserAuthenticatorController::OnGPMTrustThisComputer() {
  CHECK(!transaction_started_);
  CHECK(model_->step() == Step::kGPMTrustThisComputerAssertion ||
        model_->step() == Step::kGPMTrustThisComputerCreation);
  // TODO(crbug.com/570170982): Record a browser-authenticator event metric.
  ResetDeclinedBootstrappingCount(GetProfile());
  if (account_state_ == AccountState::kReady) {
    CHECK(uv_method_ == EnclaveUserVerificationMethod::kUnsatisfiable);
    model_->SetStep(Step::kGPMReauthForPinReset);
    return;
  }
  CHECK(account_state_ == AccountState::kRecoverable ||
        account_state_ == AccountState::kIrrecoverable);
  model_->SetStep(Step::kGPMRecoverSecurityDomain);
}

void GpmBrowserAuthenticatorController::OnGPMCreationConfirmed() {
  if (transaction_started_) {
    return;
  }
  CHECK_EQ(model_->step(), Step::kGPMCreatePasskey);
  CHECK_EQ(account_state_, AccountState::kReady);

  switch (*uv_method_) {
    case EnclaveUserVerificationMethod::kUserPresenceOnly:
    case EnclaveUserVerificationMethod::kImplicit:
      model_->DisableUiOrShowLoadingDialog();
      StartTransaction();
      break;
    case EnclaveUserVerificationMethod::kUVKeyWithSystemUI:
      model_->DisableUiOrShowLoadingDialog();
      PerformSystemUvAndStartTransaction();
      break;
    case EnclaveUserVerificationMethod::kUVKeyWithChromeUI:
      model_->SetStep(Step::kGPMTouchID);
      break;
    case EnclaveUserVerificationMethod::kPIN:
      PromptForPin();
      break;
    case EnclaveUserVerificationMethod::kUnsatisfiable:
    case EnclaveUserVerificationMethod::kDeferredUVKeyWithSystemUI:
    case EnclaveUserVerificationMethod::kNoUserVerificationAndNoUserPresence:
      NOTREACHED();
  }
}

void GpmBrowserAuthenticatorController::OnGPMTouchIDComplete(bool success) {
  if (transaction_started_) {
    return;
  }
  CHECK_EQ(model_->step(), Step::kGPMTouchID);
  model_->DisableUiOrShowLoadingDialog();
  if (success) {
    model_->local_auth_token.reset();
    StartTransaction();
    return;
  }
  // Fall back to the macOS system password prompt when Touch ID is locked or
  // unavailable and the user chooses to enter their password.
  PerformSystemUvAndStartTransaction();
}

void GpmBrowserAuthenticatorController::OnGPMPinEntered(
    const std::u16string& pin) {
  if (transaction_started_ || pin_operation_in_flight_) {
    return;
  }
  const Step step = model_->step();
  CHECK(step == Step::kGPMEnterPin || step == Step::kGPMEnterArbitraryPin ||
        step == Step::kGPMCreatePin || step == Step::kGPMCreateArbitraryPin ||
        step == Step::kGPMChangePin || step == Step::kGPMChangeArbitraryPin);

  model_->DisableUiOrShowLoadingDialog();
  webauthn::GpmPin gpm_pin(crypto::ProcessBoundString(base::UTF16ToUTF8(pin)));

  if (step == Step::kGPMEnterPin || step == Step::kGPMEnterArbitraryPin) {
    pin_operation_in_flight_ = PinOperation::kVerify;
    gpm_pin_service_->VerifyPin(
        account_, std::move(gpm_pin),
        base::BindOnce(&GpmBrowserAuthenticatorController::OnPinVerified,
                       weak_ptr_factory_.GetWeakPtr()));
    return;
  }

  pin_operation_in_flight_ = PinOperation::kSet;
  gpm_pin_service_->SetPin(
      account_, std::move(gpm_pin),
      base::BindOnce(&GpmBrowserAuthenticatorController::OnPinSet,
                     weak_ptr_factory_.GetWeakPtr()));
}

void GpmBrowserAuthenticatorController::OnGPMPinOptionChanged(
    bool is_arbitrary) {
  if (transaction_started_ || pin_operation_in_flight_) {
    return;
  }
  if (model_->step() == Step::kGPMChangePin ||
      model_->step() == Step::kGPMChangeArbitraryPin) {
    model_->SetStep(is_arbitrary ? Step::kGPMChangeArbitraryPin
                                 : Step::kGPMChangePin);
    return;
  }
  CHECK(model_->step() == Step::kGPMCreatePin ||
        model_->step() == Step::kGPMCreateArbitraryPin);
  model_->SetStep(is_arbitrary ? Step::kGPMCreateArbitraryPin
                               : Step::kGPMCreatePin);
}

void GpmBrowserAuthenticatorController::OnGPMForgotPinPressed() {
  if (transaction_started_ || pin_operation_in_flight_) {
    return;
  }
  CHECK(model_->step() == Step::kGPMEnterPin ||
        model_->step() == Step::kGPMEnterArbitraryPin ||
        model_->step() == Step::kGPMLockedPin);
  model_->gpm_pin_remaining_attempts_.reset();
  model_->SetStep(Step::kGPMReauthForPinReset);
}

void GpmBrowserAuthenticatorController::OnGPMReauthComplete(
    std::string /*rapt*/) {
  CHECK(!transaction_started_);
  CHECK_EQ(model_->step(), Step::kGPMReauthForPinReset);
  // Ignore `rapt`: GAIA reauth only gates the local PIN change client-side.
  model_->SetStep(pin_state_->availability ==
                          webauthn::GpmPinAvailability::kGpmPinUnset
                      ? Step::kGPMCreatePin
                      : Step::kGPMChangePin);
}

void GpmBrowserAuthenticatorController::OnGPMPasskeysReset(bool success) {
  CHECK_EQ(model_->step(), Step::kGPMRecoverSecurityDomain);
  if (!success ||
      model_->request_type != device::FidoRequestType::kMakeCredential) {
    model_->CancelAuthenticatorRequest();
    return;
  }
  // TODO(crbug.com/570170982): When `success` is true on a MakeCredential
  // request, set `AccountState::kEmpty` and transition to `Step::kGPMCreatePin`
  // once empty-domain `kPasskeys` enrollment (crbug.com/597707729) is wired up.
  NOTIMPLEMENTED();
}

void GpmBrowserAuthenticatorController::OnTrustedVaultKeysChanged(
    std::optional<trusted_vault::TrustedVaultUserActionTriggerForUMA> trigger) {
  if (model_->step() != Step::kGPMRecoverSecurityDomain ||
      !trusted_vault_client_) {
    return;
  }

  trusted_vault_client_observer_.Reset();
  model_->DisableUiOrShowLoadingDialog();
  webauthn::user_actions::RecordRecoverySucceeded();
  // TODO(crbug.com/570170982): Record a browser-authenticator event metric.
  webauthn::metrics::RecordGPMRecoveryEvent(
      webauthn::metrics::WebAuthenticationGPMRecoveryEvent::
          kStoreKeysFromExplicitFlowSucceeded);

  trusted_vault_client_->FetchKeys(
      account_,
      base::BindOnce(
          &GpmBrowserAuthenticatorController::OnKeysFetchedAfterRecovery,
          weak_ptr_factory_.GetWeakPtr()));
}

void GpmBrowserAuthenticatorController::OnTrustedVaultRecoverabilityChanged() {}

Profile* GpmBrowserAuthenticatorController::GetProfile() const {
  return Profile::FromBrowserContext(
             content::RenderFrameHost::FromID(render_frame_host_id_)
                 ->GetBrowserContext())
      ->GetOriginalProfile();
}

content::WebContents* GpmBrowserAuthenticatorController::web_contents() const {
  return content::WebContents::FromRenderFrameHost(
      content::RenderFrameHost::FromID(render_frame_host_id_));
}

bool GpmBrowserAuthenticatorController::BrowserIsApp() const {
  content::WebContents* contents = web_contents();
  if (!contents) {
    return false;
  }
  const tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(contents);
  const BrowserWindowInterface* browser =
      tab ? tab->GetBrowserWindowInterface() : nullptr;
  return browser &&
         browser->GetType() == BrowserWindowInterface::Type::TYPE_APP;
}

bool GpmBrowserAuthenticatorController::IsPrimaryAccountUnchanged() const {
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(GetProfile());
  CoreAccountInfo primary_account =
      identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  return primary_account.account_id == account_.account_id &&
         primary_account.gaia == account_.gaia;
}

void GpmBrowserAuthenticatorController::CancelPendingOperations() {
  loading_timeout_.Stop();
  waiting_for_account_state_.Reset();
  download_account_state_request_.reset();
  trusted_vault_client_observer_.Reset();
  local_uv_request_.reset();
  pin_operation_in_flight_.reset();
  weak_ptr_factory_.InvalidateWeakPtrs();
}

EnclaveUserVerificationMethod
GpmBrowserAuthenticatorController::PickUserVerificationMethod() const {
  if (recovered_in_current_request_ || gpm_pin_created_) {
    // Skip prompting again because security domain recovery or PIN creation
    // already verified the user during this request.
    return EnclaveUserVerificationMethod::kImplicit;
  }
  const bool platform_has_biometrics =
      can_do_system_uv_ && model_->platform_has_biometrics.value_or(false);
  if (!webauthn::GpmWillDoUserVerification(user_verification_requirement_,
                                           platform_has_biometrics)) {
    return EnclaveUserVerificationMethod::kUserPresenceOnly;
  }
  if (!can_do_system_uv_) {
    if (pin_state_.has_value() &&
        pin_state_->availability !=
            webauthn::GpmPinAvailability::kGpmPinUnset) {
      return EnclaveUserVerificationMethod::kPIN;
    }
    return EnclaveUserVerificationMethod::kUnsatisfiable;
  }
#if BUILDFLAG(IS_MAC)
  // Use Chrome's embedded `LAAuthenticationView` only outside app (PWA)
  // windows: PWA windows run out of process on macOS, so the view cannot be
  // composited onto them and must fall back to the system Touch ID dialog.
  if (platform_has_biometrics && !BrowserIsApp()) {
    return EnclaveUserVerificationMethod::kUVKeyWithChromeUI;
  }
#endif
  return EnclaveUserVerificationMethod::kUVKeyWithSystemUI;
}

void GpmBrowserAuthenticatorController::OnLocalUvCapabilityKnown(
    bool can_do_system_uv) {
  can_do_system_uv_ = can_do_system_uv;
}

void GpmBrowserAuthenticatorController::FetchKeys() {
  trusted_vault_client_->FetchKeys(
      account_,
      base::BindOnce(&GpmBrowserAuthenticatorController::OnKeysFetched,
                     weak_ptr_factory_.GetWeakPtr()));
}

void GpmBrowserAuthenticatorController::OnKeysFetched(
    const std::vector<trusted_vault::TrustedVaultKeyAndVersion>& keys) {
  // TODO(crbug.com/570170982): Poll the security domain service for freshness
  // of the cached keys.
  trusted_vault_keys_ = keys;
  if (request_type_ == device::FidoRequestType::kGetAssertion &&
      !trusted_vault_keys_.empty()) {
    OnKeysReady();
    return;
  }

  DownloadAccountState();
}

void GpmBrowserAuthenticatorController::DownloadAccountState() {
  auto* rfh = content::RenderFrameHost::FromID(render_frame_host_id_);
  if (!rfh) {
    SetAccountState(AccountState::kNone);
    return;
  }
  Profile* const profile = GetProfile();
  auto* const identity_manager = IdentityManagerFactory::GetForProfile(profile);
  scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory =
      EnclaveManagerFactory::url_loader_override();
  if (!url_loader_factory) {
    url_loader_factory = profile->GetDefaultStoragePartition()
                             ->GetURLLoaderFactoryForBrowserProcess();
  }
  std::unique_ptr<trusted_vault::TrustedVaultConnection> trusted_vault_conn =
      GpmTrustedVaultConnectionProvider::GetConnection(rfh, identity_manager,
                                                       url_loader_factory);

  auto* conn = trusted_vault_conn.get();
  download_account_state_request_ =
      conn->DownloadAuthenticationFactorsRegistrationState(
          account_, trusted_vault::SecurityDomainId::kPasskeys,
          base::BindOnce(
              &GpmBrowserAuthenticatorController::OnAccountStateDownloaded,
              weak_ptr_factory_.GetWeakPtr(), std::move(trusted_vault_conn)),
          base::DoNothing());
}

void GpmBrowserAuthenticatorController::OnAccountStateDownloaded(
    std::unique_ptr<trusted_vault::TrustedVaultConnection> connection,
    trusted_vault::DownloadAuthenticationFactorsRegistrationStateResult
        result) {
  using Result =
      trusted_vault::DownloadAuthenticationFactorsRegistrationStateResult;
  download_account_state_request_.reset();

  if (!trusted_vault_keys_.empty() && result.state != Result::State::kEmpty &&
      result.state != Result::State::kError) {
    OnKeysReady();
    return;
  }

  switch (result.state) {
    case Result::State::kError:
      SetAccountState(AccountState::kNone);
      break;
    case Result::State::kEmpty:
      SetAccountState(AccountState::kEmpty);
      break;
    case Result::State::kRecoverable:
      SetAccountState(AccountState::kRecoverable);
      break;
    case Result::State::kIrrecoverable:
      SetAccountState(AccountState::kIrrecoverable);
      break;
  }
}

void GpmBrowserAuthenticatorController::OnKeysReady() {
  if (!can_do_system_uv_ &&
      webauthn::GpmWillDoUserVerification(user_verification_requirement_,
                                          /*platform_has_biometrics=*/false)) {
    gpm_pin_service_->FetchPinState(
        account_,
        base::BindOnce(&GpmBrowserAuthenticatorController::OnPinStateFetched,
                       weak_ptr_factory_.GetWeakPtr()));
    return;
  }
  SetAccountState(AccountState::kReady);
}

void GpmBrowserAuthenticatorController::OnPinStateFetched(
    std::optional<webauthn::GpmPinService::PinState> pin_state) {
  pin_state_ = pin_state;
  if (!pin_state_.has_value()) {
    FIDO_LOG(ERROR) << "Failed to fetch GPM PIN state";
    SetAccountState(AccountState::kNone);
    return;
  }
  SetAccountState(AccountState::kReady);
}

void GpmBrowserAuthenticatorController::OnKeysFetchedAfterRecovery(
    const std::vector<trusted_vault::TrustedVaultKeyAndVersion>& keys) {
  if (model_->step() != Step::kGPMConnecting) {
    return;
  }
  if (keys.empty()) {
    FIDO_LOG(ERROR) << "No trusted vault keys available after recovery";
    model_->SetStep(Step::kGPMError);
    return;
  }

  trusted_vault_keys_ = keys;
  recovered_in_current_request_ = true;
  if (!can_do_system_uv_) {
    gpm_pin_service_->FetchPinState(
        account_,
        base::BindOnce(
            &GpmBrowserAuthenticatorController::OnPinStateFetchedAfterRecovery,
            weak_ptr_factory_.GetWeakPtr()));
    return;
  }
  uv_method_ = PickUserVerificationMethod();
  SetAccountState(AccountState::kReady);
  StartTransaction();
}

void GpmBrowserAuthenticatorController::OnPinStateFetchedAfterRecovery(
    std::optional<webauthn::GpmPinService::PinState> pin_state) {
  if (model_->step() != Step::kGPMConnecting) {
    return;
  }
  if (!pin_state.has_value()) {
    FIDO_LOG(ERROR) << "Failed to fetch GPM PIN state after recovery";
    model_->SetStep(Step::kGPMError);
    return;
  }

  pin_state_ = pin_state;
  if (pin_state_->availability ==
      webauthn::GpmPinAvailability::kGpmPinSetAndUsable) {
    uv_method_ = PickUserVerificationMethod();
    SetAccountState(AccountState::kReady);
    StartTransaction();
    return;
  }

  // Prompt the user to set a GPM PIN when local OS UV is unavailable and no
  // usable PIN exists yet so future requests on this device can verify UV.
  model_->SetStep(Step::kGPMCreatePin);
}

void GpmBrowserAuthenticatorController::SetActive(EnclaveEnabledStatus status) {
  is_active_ = status == EnclaveEnabledStatus::kEnabled;
  if (ready_for_ui_) {
    return;
  }
  ready_for_ui_ = true;
  model_->OnGPMEnclaveEnabledStatusChanged(status);
  model_->OnGPMReadyForUI();
}

void GpmBrowserAuthenticatorController::SetAccountState(
    AccountState account_state) {
  account_state_ = account_state;
  loading_timeout_.Stop();
  if (waiting_for_account_state_) {
    std::move(waiting_for_account_state_).Run();
  }
}

void GpmBrowserAuthenticatorController::OnGpmSelectedWhileLoading() {
  CHECK(waiting_for_account_state_);
  if (model_->step() != Step::kNotStarted) {
    model_->DisableUiOrShowLoadingDialog();
    return;
  }
  loading_timeout_.Start(
      FROM_HERE, kLoadingTimeout,
      base::BindOnce(&GpmBrowserAuthenticatorController::OnLoadingTimeout,
                     weak_ptr_factory_.GetWeakPtr()));
}

void GpmBrowserAuthenticatorController::OnLoadingTimeout() {
  if (!waiting_for_account_state_) {
    return;
  }
  // TODO(crbug.com/570170982): Record a browser-authenticator event metric.
  waiting_for_account_state_.Reset();
  model_->SetStep(Step::kMechanismSelection);
}

void GpmBrowserAuthenticatorController::HandleUnsatisfiableUv(
    Step trust_computer_step) {
  CHECK(trust_computer_step == Step::kGPMTrustThisComputerCreation ||
        trust_computer_step == Step::kGPMTrustThisComputerAssertion);
  CHECK(!can_do_system_uv_);
  CHECK_EQ(pin_state_->availability,
           webauthn::GpmPinAvailability::kGpmPinUnset);
  model_->SetStep(trust_computer_step);
}

void GpmBrowserAuthenticatorController::PromptForPin() {
  if (pin_state_->availability ==
      webauthn::GpmPinAvailability::kGpmPinSetButNotUsable) {
    model_->SetStep(Step::kGPMLockedPin);
    return;
  }
  CHECK_EQ(pin_state_->availability,
           webauthn::GpmPinAvailability::kGpmPinSetAndUsable);
  model_->SetStep(pin_state_->is_arbitrary ? Step::kGPMEnterArbitraryPin
                                           : Step::kGPMEnterPin);
}

void GpmBrowserAuthenticatorController::OnPinVerified(
    webauthn::GpmPinService::VerifyPinResult result,
    int remaining_attempts) {
  CHECK(pin_operation_in_flight_ == PinOperation::kVerify);
  CHECK(model_->step() == Step::kGPMEnterPin ||
        model_->step() == Step::kGPMEnterArbitraryPin);
  pin_operation_in_flight_.reset();
  model_->gpm_pin_remaining_attempts_.reset();

  switch (result) {
    case webauthn::GpmPinService::VerifyPinResult::kSuccess:
      StartTransaction();
      return;
    case webauthn::GpmPinService::VerifyPinResult::kIncorrectPin:
      if (remaining_attempts <= 0) {
        model_->SetStep(Step::kGPMLockedPin);
        return;
      }
      model_->gpm_pin_remaining_attempts_ = remaining_attempts;
      PromptForPin();
      return;
    case webauthn::GpmPinService::VerifyPinResult::kLocked:
      model_->SetStep(Step::kGPMLockedPin);
      return;
    case webauthn::GpmPinService::VerifyPinResult::kError:
      FIDO_LOG(ERROR) << "GPM PIN verification failed";
      model_->SetStep(Step::kGPMError);
      return;
  }
}

void GpmBrowserAuthenticatorController::OnPinSet(bool success) {
  CHECK(pin_operation_in_flight_ == PinOperation::kSet);
  const Step step = model_->step();
  CHECK(step == Step::kGPMCreatePin || step == Step::kGPMCreateArbitraryPin ||
        step == Step::kGPMChangePin || step == Step::kGPMChangeArbitraryPin);
  pin_operation_in_flight_.reset();

  if (!success) {
    FIDO_LOG(ERROR) << "Failed to set GPM PIN";
    model_->SetStep(Step::kGPMError);
    return;
  }

  gpm_pin_created_ = true;
  model_->gpm_pin_remaining_attempts_.reset();
  uv_method_ = PickUserVerificationMethod();
  SetAccountState(AccountState::kReady);
  StartTransaction();
}

void GpmBrowserAuthenticatorController::PerformSystemUvAndStartTransaction() {
  if (transaction_started_) {
    return;
  }
  transaction_started_ = true;
#if BUILDFLAG(IS_WIN)
  webauthn::user_actions::RecordGpmWinUvShown(request_type_);
#endif
  local_uv_request_ = webauthn::PerformLocalUserVerification(
      render_frame_host_id_, rp_id_,
      base::BindOnce(&GpmBrowserAuthenticatorController::OnSystemUvComplete,
                     weak_ptr_factory_.GetWeakPtr()));
  CHECK(local_uv_request_);
}

void GpmBrowserAuthenticatorController::OnSystemUvComplete(bool success) {
  local_uv_request_.reset();
  if (!success) {
    model_->CancelAuthenticatorRequest();
    return;
  }
  DispatchTransaction();
}

void GpmBrowserAuthenticatorController::StartTransaction() {
  if (transaction_started_) {
    return;
  }
  transaction_started_ = true;
  DispatchTransaction();
}

void GpmBrowserAuthenticatorController::DispatchTransaction() {
  CHECK(transaction_started_);
  CHECK(request_callback_);
  CHECK(!trusted_vault_keys_.empty());
  if (!IsPrimaryAccountUnchanged()) {
    FIDO_LOG(ERROR) << "Primary account changed before GPM dispatch";
    model_->SetStep(Step::kGPMError);
    return;
  }
  ResetDeclinedBootstrappingCount(GetProfile());
  webauthn::PasskeyModel* passkey_model =
      PasskeyModelFactory::GetForProfile(GetProfile());

  std::optional<GpmBrowserAuthenticatorRequest> request;
  switch (request_type_) {
    case device::FidoRequestType::kMakeCredential: {
      GpmBrowserAuthenticatorRequest::MakeCredential make_data(
          trusted_vault_keys_.back());
      std::ranges::transform(
          passkey_model->GetPasskeys(
              rp_id_, webauthn::PasskeyModel::ShadowedCredentials::kExclude),
          std::back_inserter(make_data.existing_cred_ids),
          [](const sync_pb::WebauthnCredentialSpecifics& cred) {
            const std::string& cred_id = cred.credential_id();
            return std::vector<uint8_t>(cred_id.begin(), cred_id.end());
          });
      request.emplace(std::move(make_data));
      request->save_passkey_callback = base::BindRepeating(
          &GpmBrowserAuthenticatorController::OnPasskeyCreated,
          weak_ptr_factory_.GetWeakPtr());
      break;
    }

    case device::FidoRequestType::kGetAssertion: {
      CHECK(selected_cred_id_);
      std::vector<sync_pb::WebauthnCredentialSpecifics> credentials =
          passkey_model->GetPasskeys(
              rp_id_, webauthn::PasskeyModel::ShadowedCredentials::kExclude);
      std::optional<sync_pb::WebauthnCredentialSpecifics> selected_cred;
      for (auto& cred : credentials) {
        if (std::ranges::equal(base::as_byte_span(cred.credential_id()),
                               base::span(*selected_cred_id_))) {
          selected_cred = std::move(cred);
          break;
        }
      }
      if (!selected_cred) {
        FIDO_LOG(ERROR) << "Could not find credential";
        model_->SetStep(Step::kGPMError);
        return;
      }
      passkey_model->UpdatePasskeyTimestamp(selected_cred->credential_id(),
                                            base::Time::Now());
      request.emplace(GpmBrowserAuthenticatorRequest::GetAssertion(
          trusted_vault_keys_, std::move(*selected_cred)));
      break;
    }
  }
  request->user_verified =
      *uv_method_ != EnclaveUserVerificationMethod::kUserPresenceOnly;

  std::move(request_callback_).Run(std::move(*request));
}

void GpmBrowserAuthenticatorController::OnPasskeyCreated(
    sync_pb::WebauthnCredentialSpecifics passkey) {
  CHECK(webauthn::passkey_model_utils::IsGpmPasskeyValid(passkey));
  PasskeyModelFactory::GetForProfile(GetProfile())->CreatePasskey(passkey);

  if (PasswordsClientUIDelegate* manage_passwords_ui_controller =
          PasswordsClientUIDelegateFromWebContents(web_contents())) {
    manage_passwords_ui_controller->OnPasskeySaved(gpm_pin_created_, rp_id_);
  }
}
