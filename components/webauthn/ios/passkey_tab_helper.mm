// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "components/webauthn/ios/passkey_tab_helper.h"

#include <algorithm>
#include <tuple>

#import "base/check_deref.h"
#import "base/containers/span.h"
#import "base/debug/dump_without_crashing.h"
#import "base/feature_list.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/logging.h"
#import "base/metrics/histogram_functions.h"
#import "base/notreached.h"
#import "base/strings/utf_string_conversions.h"
#import "base/types/optional_ref.h"
#import "base/uuid.h"
#import "components/cbor/writer.h"
#import "components/password_manager/core/browser/passkey_credential.h"
#import "components/password_manager/core/browser/password_manager_metrics_util.h"
#import "components/password_manager/core/browser/password_store/password_store_interface.h"
#import "components/security_state/core/security_state.h"
#import "components/security_state/ios/security_state_utils.h"
#import "components/trusted_vault/trusted_vault_key_and_version.h"
#import "components/webauthn/core/browser/client_data_json.h"
#import "components/webauthn/core/browser/device_authorization/device_authorization_features.h"
#import "components/webauthn/core/browser/device_authorization/device_authorization_types.h"
#import "components/webauthn/core/browser/passkey_change_quota_tracker.h"
#import "components/webauthn/core/browser/passkey_model.h"
#import "components/webauthn/core/browser/passkey_model_utils.h"
#import "components/webauthn/core/browser/remote_validation.h"
#import "components/webauthn/core/browser/signal_api_utils.h"
#import "components/webauthn/core/browser/webauthn_security_utils.h"
#import "components/webauthn/ios/ios_webauthn_credentials_delegate.h"
#import "components/webauthn/ios/ios_webauthn_credentials_delegate_factory.h"
#import "components/webauthn/ios/passkey_java_script_feature.h"
#import "crypto/hash.h"
#import "ios/web/public/browser_state.h"
#import "ios/web/public/js_messaging/script_message.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "ios/web/public/web_state.h"
#import "net/base/registry_controlled_domains/registry_controlled_domain.h"
#import "net/base/url_util.h"
#import "services/network/public/cpp/shared_url_loader_factory.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace webauthn {

namespace {

constexpr char kWebAuthenticationIOSContentAreaEventHistogram[] =
    "WebAuthentication.IOS.ContentAreaEvent";
constexpr char kWebAuthenticationIOSContentAreaEventModalHistogram[] =
    "WebAuthentication.IOS.ContentAreaEvent.Modal";
constexpr char kWebAuthenticationIOSContentAreaEventConditionalHistogram[] =
    "WebAuthentication.IOS.ContentAreaEvent.Conditional";

std::optional<PasskeyRequestMediation> MediationFromRequestType(
    PasskeyRequestParams::RequestType type) {
  switch (type) {
    case PasskeyRequestParams::RequestType::kModal:
      return PasskeyRequestMediation::kModal;
    case PasskeyRequestParams::RequestType::kConditionalGet:
    case PasskeyRequestParams::RequestType::kConditionalCreate:
      return PasskeyRequestMediation::kConditional;
    case PasskeyRequestParams::RequestType::kUnknown:
      return std::nullopt;
  }
}

// Time threshold within which a password must have been used to be eligible for
// automatic passkey upgrade.
constexpr base::TimeDelta kPasskeyUpgradeRecencyThreshold = base::Minutes(5);

// Returns the domain and registry for a given host, or the host itself if it's
// an IP or has no registry.
std::string GetDomainAndRegistryOrHost(std::string_view host) {
  std::string domain = net::registry_controlled_domains::GetDomainAndRegistry(
      host, net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES);
  return domain.empty() ? std::string(host) : domain;
}

// Converts an std::string to a byte vector.
std::vector<uint8_t> ToByteVector(const std::string& str) {
  return std::vector<uint8_t>(str.begin(), str.end());
}

// Utility function to create a passkey and an attestation object from the
// provided parameters.
// TODO(crbug.com/460485333): Merge this code with PerformPasskeyCreation.
std::pair<sync_pb::WebauthnCredentialSpecifics,
          PasskeyJavaScriptFeature::AttestationData>
CreatePasskeyAndAttestationObject(
    const trusted_vault::TrustedVaultKeyAndVersion& trusted_vault_key,
    base::optional_ref<const DeviceAuthorizationKey> device_authorization_key,
    std::string client_data_json,
    std::string_view rp_id,
    const PasskeyModel::UserEntity& user_entity,
    const passkey_model_utils::ExtensionInputData& extension_input_data,
    bool did_complete_uv) {
  passkey_model_utils::ExtensionOutputData extension_output_data;
  auto [passkey, public_key_spki_der] =
      passkey_model_utils::GeneratePasskeyAndEncryptSecrets(
          rp_id, user_entity, trusted_vault_key, device_authorization_key,
          extension_input_data, &extension_output_data);

  device::AttestationObject attestation_object =
      passkey_model_utils::MakeAttestationObjectForCreation(
          rp_id, did_complete_uv, base::as_byte_span(passkey.credential_id()),
          public_key_spki_der);

  return {std::move(passkey),
          PasskeyJavaScriptFeature::AttestationData(
              *cbor::Writer::Write(attestation_object.AsCBOR()),
              attestation_object.authenticator_data().SerializeToByteArray(),
              std::move(public_key_spki_der), std::move(client_data_json),
              std::move(extension_output_data))};
}

// Utility function to create an assertion object from the provided parameters.
// TODO(crbug.com/460485333): Merge this code with PerformPasskeyAssertion.
std::optional<PasskeyJavaScriptFeature::AssertionData> CreateAssertionObject(
    const trusted_vault::TrustedVaultKeyAndVersion& trusted_vault_key,
    base::span<const uint8_t> device_authorization_key,
    const sync_pb::WebauthnCredentialSpecifics& passkey,
    std::string client_data_json,
    std::string_view rp_id,
    const passkey_model_utils::ExtensionInputData& extension_input_data,
    bool did_complete_uv) {
  // Fetch secrets from passkey if possible.
  sync_pb::WebauthnCredentialSpecifics_Encrypted credential_secrets;
  if (!passkey_model_utils::DecryptWebauthnCredentialSpecificsData(
          trusted_vault_key.key, device_authorization_key, passkey,
          &credential_secrets)) {
    return std::nullopt;
  }

  // Generate authenticator data.
  std::vector<uint8_t> authenticator_data =
      passkey_model_utils::MakeAuthenticatorDataForAssertion(rp_id,
                                                             did_complete_uv)
          .SerializeToByteArray();

  // Generate client data hash.
  std::array<uint8_t, crypto::hash::kSha256Size> client_data_hash =
      crypto::hash::Sha256(client_data_json);

  // Prepare the signed data.
  std::vector<uint8_t> signed_over_data = authenticator_data;
  signed_over_data.insert(signed_over_data.end(), client_data_hash.begin(),
                          client_data_hash.end());

  // Compute signature.
  std::optional<std::vector<uint8_t>> signature =
      passkey_model_utils::GenerateEcSignature(
          base::as_byte_span(credential_secrets.private_key()),
          signed_over_data);

  if (!signature.has_value()) {
    return std::nullopt;
  }

  return PasskeyJavaScriptFeature::AssertionData(
      std::move(*signature), std::move(authenticator_data),
      ToByteVector(passkey.user_id()), std::move(client_data_json),
      extension_input_data.ToOutputData(credential_secrets));
}

// Attempts to find a passkey matching the provided credential ID in a list of
// passkeys. Returns the passkey on success and std::nullopt on failure.
std::optional<sync_pb::WebauthnCredentialSpecifics> FindPasskey(
    std::vector<sync_pb::WebauthnCredentialSpecifics> passkeys,
    std::string credential_id) {
  if (passkeys.empty()) {
    return std::nullopt;
  }

  auto it = std::find_if(
      passkeys.begin(), passkeys.end(),
      [&credential_id](const sync_pb::WebauthnCredentialSpecifics& passkey) {
        return passkey.credential_id() == credential_id;
      });
  if (it == passkeys.end()) {
    return std::nullopt;
  }
  return *it;
}

// Returns all unhidden, unshadowed passkeys for `rp_id`.
std::vector<sync_pb::WebauthnCredentialSpecifics> GetVisiblePasskeys(
    const PasskeyModel& passkey_model,
    std::string_view rp_id) {
  std::vector<sync_pb::WebauthnCredentialSpecifics> passkeys =
      passkey_model.GetPasskeys(rp_id,
                                PasskeyModel::ShadowedCredentials::kExclude);
  std::erase_if(passkeys,
                [](const sync_pb::WebauthnCredentialSpecifics& passkey) {
                  return passkey.hidden();
                });
  return passkeys;
}

}  // namespace

PasskeyTabHelper::~PasskeyTabHelper() = default;

void PasskeyTabHelper::LogEvent(
    WebAuthenticationIOSContentAreaEvent event_type,
    std::optional<PasskeyRequestMediation> mediation) {
  base::UmaHistogramEnumeration(kWebAuthenticationIOSContentAreaEventHistogram,
                                event_type);
  if (!mediation.has_value()) {
    return;
  }
  switch (*mediation) {
    case PasskeyRequestMediation::kModal:
      base::UmaHistogramEnumeration(
          kWebAuthenticationIOSContentAreaEventModalHistogram, event_type);
      break;
    case PasskeyRequestMediation::kConditional:
      base::UmaHistogramEnumeration(
          kWebAuthenticationIOSContentAreaEventConditionalHistogram,
          event_type);
      break;
  }
}

void PasskeyTabHelper::HandleCancelRequestEvent(
    webauthn::IOSPasskeyClient::RequestInfo request_info) {
  if (request_info.request_id.empty()) {
    return;
  }

  const std::string request_id = request_info.request_id;

  loaders_.erase(request_id);
  // `PendingRequest` is not assignable due to const members in
  // `PasskeyRequestParams`, so `std::erase_if` cannot be used here.
  auto remove_matching_requests =
      [&request_id](std::vector<PendingRequest>& requests) {
        std::vector<PendingRequest> remaining;
        remaining.reserve(requests.size());
        for (PendingRequest& request : requests) {
          bool matches = std::visit(
              [&request_id](const auto& params) {
                return params.RequestId() == request_id;
              },
              request);
          if (!matches) {
            remaining.push_back(std::move(request));
          }
        }
        requests.swap(remaining);
      };
  remove_matching_requests(requests_waiting_for_passkey_model_);
  for (auto it = requests_waiting_for_web_frame_.begin();
       it != requests_waiting_for_web_frame_.end();) {
    remove_matching_requests(it->second);
    if (it->second.empty()) {
      requests_waiting_for_web_frame_.erase(it++);
    } else {
      ++it;
    }
  }

  ClearAssertionDelegateCredentials(request_id);
  assertion_requests_.erase(request_id);
  registration_requests_.erase(request_id);

  // Notify the client only after removing internal request state so that
  // synchronous dismissal (which may call `RejectPendingRequest()`) sees the
  // request as already cancelled.
  client_->CancelPasskeyRequest(std::move(request_info));
}

void PasskeyTabHelper::HandleGetRequestedEvent(AssertionRequestParams params) {
  // If the request is invalid, the request can't be processed.
  const IOSPasskeyClient::RequestInfo& request_info = params.RequestInfo();
  if (request_info.request_id.empty()) {
    return;
  }

  if (!passkey_model_->IsReady()) {
    requests_waiting_for_passkey_model_.emplace_back(std::move(params));
    return;
  }

  web::WebFrame* web_frame = GetWebFrame(request_info.frame_id);
  if (!web_frame) {
    // Buffer this request until the frame becomes available.
    requests_waiting_for_web_frame_[request_info.frame_id].emplace_back(
        std::move(params));
    return;
  }

  HandleGetRequestedEvent(web_frame, std::move(params));
}

void PasskeyTabHelper::HandleGetRequestedEvent(web::WebFrame* web_frame,
                                               AssertionRequestParams params) {
  const std::string& passkey_request_id = params.RequestId();
  const PasskeyRequestParams::RequestType request_type = params.Type();
  CHECK(!passkey_request_id.empty());
  CHECK(web_frame);
  const url::Origin& origin = web_frame->GetSecurityOrigin();
  if (!IsSecurityStateAllowedForWebAuthn(origin)) {
    DeferToRendererForFrame(web_frame, passkey_request_id, request_type);
    return;
  }

  CHECK(request_type == PasskeyRequestParams::RequestType::kConditionalGet ||
        request_type == PasskeyRequestParams::RequestType::kModal);

  const std::string& rp_id = params.RpId();
  if (!OriginIsAllowedToClaimRelyingPartyId(rp_id, origin)) {
    base::OnceClosure failure_cb =
        base::BindOnce(&PasskeyTabHelper::DeferToRenderer, AsWeakPtr(),
                       params.RequestInfo(), request_type);
    base::OnceClosure success_cb = base::BindOnce(
        &PasskeyTabHelper::HandleAssertion, AsWeakPtr(), std::move(params));
    if (!PerformRemoteRpIdValidation(
            origin, rp_id, passkey_request_id,
            base::BindOnce(&PasskeyTabHelper::OnRemoteRpIdValidationCompleted,
                           AsWeakPtr(), passkey_request_id,
                           std::move(success_cb), std::move(failure_cb)))) {
      DeferToRendererForFrame(web_frame, passkey_request_id, request_type);
    }
    return;
  }

  HandleAssertion(std::move(params));
}

void PasskeyTabHelper::HandleAssertion(AssertionRequestParams params) {
  std::optional<autofill::RemoteFrameToken> remote_frame_token =
      params.RemoteFrameToken();
  web::WebFrame* web_frame = GetWebFrame(params.FrameId());

  if (!remote_frame_token.has_value() || !web_frame) {
    DeferToRenderer(params.RequestInfo(), params.Type());
    return;
  }

  url::Origin expected_origin = web_frame->GetSecurityOrigin();
  auto get_delegate_callback =
      base::BindOnce(&PasskeyTabHelper::OnWebAuthnCredentialsDelegateResolved,
                     weak_factory_.GetWeakPtr(), std::move(params));

  IOSWebAuthnCredentialsDelegateFactory::GetFactory(web_state_.get())
      ->GetDelegateForRemoteFrameToken(*remote_frame_token, expected_origin,
                                       std::move(get_delegate_callback));
}

void PasskeyTabHelper::OnWebAuthnCredentialsDelegateResolved(
    AssertionRequestParams params,
    IOSWebAuthnCredentialsDelegate* delegate) {
  if (!delegate) {
    // On a malformed, empty, or cross-origin remote frame ID, defer to
    // renderer.
    DeferToRenderer(params.RequestInfo(), params.Type());
    return;
  }

  // Get available passkeys for the request.
  std::vector<password_manager::PasskeyCredential> filtered_passkeys =
      password_manager::PasskeyCredential::FromCredentialSpecifics(
          GetFilteredPasskeys(params));

  const std::string& passkey_request_id = params.RequestId();
  PasskeyRequestParams::RequestType request_type = params.Type();
  CHECK(request_type == PasskeyRequestParams::RequestType::kConditionalGet ||
        request_type == PasskeyRequestParams::RequestType::kModal);

  // Send available passkeys to the WebAuthnCredentialsDelegate.
  delegate->OnCredentialsReceived(
      std::move(filtered_passkeys), passkey_request_id,
      /*is_conditional=*/request_type ==
          PasskeyRequestParams::RequestType::kConditionalGet);

  // Open the suggestion bottom sheet. The delegate's suggestions will be
  // presented in it and will be selectable by the user.
  IOSPasskeyClient::RequestInfo request_info = params.RequestInfo();

  assertion_requests_.emplace(passkey_request_id, std::move(params));
  assertion_request_delegates_.emplace(passkey_request_id,
                                       delegate->GetWeakPtr());
  if (request_type == PasskeyRequestParams::RequestType::kModal) {
    // On modal requests, show the passkey suggestion bottom sheet. On
    // conditional requests, the credential bottom sheet will be opened by the
    // listener on the 'webauthn' text field in AutofillBottomSheetTabHelper.
    // TODO(crbug.com/460486390): Verify if conditional assertion requests can
    // come from other sources than a 'webauthn' text field.
    client_->ShowSuggestionBottomSheet(std::move(request_info));
  }
}

bool PasskeyTabHelper::PerformRemoteRpIdValidation(
    const url::Origin& origin,
    const std::string& rp_id,
    const std::string& passkey_request_id,
    base::OnceCallback<void(ValidationStatus)> callback) {
  std::unique_ptr<RemoteValidation> loader = RemoteValidation::Create(
      origin, rp_id, web_state_->GetBrowserState()->GetSharedURLLoaderFactory(),
      /*content_security_policies=*/{},
      /*log_use_counter_callback=*/base::OnceClosure(), std::move(callback));
  if (loader) {
    loaders_[passkey_request_id] = std::move(loader);
    return true;
  }
  return false;
}

void PasskeyTabHelper::PerformRemoteSignalRpIdValidation(
    const url::Origin& origin,
    const std::string& rp_id,
    base::OnceClosure success_callback) {
  std::string request_id = base::Uuid::GenerateRandomV4().AsLowercaseString();
  // No further action is required on failure, ignore the return value.
  PerformRemoteRpIdValidation(
      origin, rp_id, request_id,
      base::BindOnce(&PasskeyTabHelper::OnRemoteRpIdValidationCompleted,
                     AsWeakPtr(), request_id, std::move(success_callback),
                     /*failure_callback=*/base::OnceClosure()));
}

void PasskeyTabHelper::OnRemoteRpIdValidationCompleted(
    std::string request_id,
    base::OnceClosure success_callback,
    base::OnceClosure failure_callback,
    ValidationStatus result) {
  CHECK(success_callback);
  loaders_.erase(request_id);
  if (result == ValidationStatus::kSuccess) {
    std::move(success_callback).Run();
  } else if (failure_callback) {
    std::move(failure_callback).Run();
  }
}

void PasskeyTabHelper::HandleCreateRequestedEvent(
    RegistrationRequestParams params) {
  // If the request ID is invalid, the request can't be processed.
  const IOSPasskeyClient::RequestInfo& request_info = params.RequestInfo();
  if (request_info.request_id.empty()) {
    return;
  }

  if (!passkey_model_->IsReady()) {
    requests_waiting_for_passkey_model_.emplace_back(std::move(params));
    return;
  }

  web::WebFrame* web_frame = GetWebFrame(request_info.frame_id);
  if (!web_frame) {
    // Buffer this request until the frame becomes available.
    requests_waiting_for_web_frame_[request_info.frame_id].emplace_back(
        std::move(params));
    return;
  }

  HandleCreateRequestedEvent(web_frame, std::move(params));
}

void PasskeyTabHelper::HandleSignalUnknownCredentialEvent(
    const url::Origin& origin,
    SignalUnknownCredentialParams params) {
  if (!IsSecurityStateAllowedForWebAuthn(origin)) {
    return;
  }

  const std::string rp_id = params.rp_id;
  if (!OriginIsAllowedToClaimRelyingPartyId(rp_id, origin)) {
    base::OnceClosure success_cb =
        base::BindOnce(&PasskeyTabHelper::HandleSignalUnknownCredential,
                       AsWeakPtr(), origin, std::move(params));
    PerformRemoteSignalRpIdValidation(origin, rp_id, std::move(success_cb));
    return;
  }

  HandleSignalUnknownCredential(origin, std::move(params));
}

void PasskeyTabHelper::HandleSignalUnknownCredential(
    const url::Origin& origin,
    SignalUnknownCredentialParams params) {
  // TODO(crbug.com/540328660): Use the result to display appropriate UI.
  std::ignore = webauthn::UpdatePasskeyModelForSignalUnknownCredential(
      origin, params.rp_id, params.credential_id, *passkey_model_);
}

void PasskeyTabHelper::HandleSignalCurrentUserDetailsEvent(
    const url::Origin& origin,
    SignalCurrentUserDetailsParams params) {
  if (!IsSecurityStateAllowedForWebAuthn(origin)) {
    return;
  }

  const std::string rp_id = params.rp_id;
  if (!OriginIsAllowedToClaimRelyingPartyId(rp_id, origin)) {
    base::OnceClosure success_cb =
        base::BindOnce(&PasskeyTabHelper::HandleSignalCurrentUserDetails,
                       AsWeakPtr(), origin, std::move(params));
    PerformRemoteSignalRpIdValidation(origin, rp_id, std::move(success_cb));
    return;
  }

  HandleSignalCurrentUserDetails(origin, std::move(params));
}

void PasskeyTabHelper::HandleSignalCurrentUserDetails(
    const url::Origin& origin,
    SignalCurrentUserDetailsParams params) {
  // TODO(crbug.com/540328660): Use the result to display appropriate UI.
  std::ignore = webauthn::UpdatePasskeyModelForSignalCurrentUserDetails(
      origin, params.rp_id, params.user_id, params.name, params.display_name,
      *passkey_model_);
}

void PasskeyTabHelper::HandleSignalAllAcceptedCredentialsEvent(
    const url::Origin& origin,
    SignalAllAcceptedCredentialsParams params) {
  if (!IsSecurityStateAllowedForWebAuthn(origin)) {
    return;
  }

  const std::string rp_id = params.rp_id;
  if (!OriginIsAllowedToClaimRelyingPartyId(rp_id, origin)) {
    base::OnceClosure success_cb =
        base::BindOnce(&PasskeyTabHelper::HandleSignalAllAcceptedCredentials,
                       AsWeakPtr(), origin, std::move(params));
    PerformRemoteSignalRpIdValidation(origin, rp_id, std::move(success_cb));
    return;
  }

  HandleSignalAllAcceptedCredentials(origin, std::move(params));
}

void PasskeyTabHelper::HandleSignalAllAcceptedCredentials(
    const url::Origin& origin,
    SignalAllAcceptedCredentialsParams params) {
  // TODO(crbug.com/540328660): Use the result to display appropriate UI.
  std::ignore = webauthn::UpdatePasskeyModelForSignalAllAcceptedCredentials(
      origin, params.rp_id, params.user_id, params.all_accepted_credential_ids,
      *passkey_model_);
}

void PasskeyTabHelper::HandleCreateRequestedEvent(
    web::WebFrame* web_frame,
    RegistrationRequestParams params) {
  const std::string& passkey_request_id = params.RequestId();
  const PasskeyRequestParams::RequestType request_type = params.Type();
  CHECK(!passkey_request_id.empty());
  CHECK(web_frame);
  const url::Origin& origin = web_frame->GetSecurityOrigin();
  if (!IsSecurityStateAllowedForWebAuthn(origin)) {
    DeferToRendererForFrame(web_frame, passkey_request_id, request_type);
    return;
  }

  CHECK(request_type == PasskeyRequestParams::RequestType::kConditionalCreate ||
        request_type == PasskeyRequestParams::RequestType::kModal);

  if (request_type == PasskeyRequestParams::RequestType::kConditionalCreate &&
      web_state_->GetBrowserState()->IsOffTheRecord()) {
    DeferToRendererForFrame(web_frame, passkey_request_id, request_type);
    return;
  }

  const std::string& rp_id = params.RpId();
  if (!OriginIsAllowedToClaimRelyingPartyId(rp_id, origin)) {
    base::OnceClosure failure_cb =
        base::BindOnce(&PasskeyTabHelper::DeferToRenderer, AsWeakPtr(),
                       params.RequestInfo(), request_type);
    base::OnceClosure success_cb =
        base::BindOnce(&PasskeyTabHelper::MaybeShowInterstitialAndRegister,
                       AsWeakPtr(), std::move(params));
    if (!PerformRemoteRpIdValidation(
            origin, rp_id, passkey_request_id,
            base::BindOnce(&PasskeyTabHelper::OnRemoteRpIdValidationCompleted,
                           AsWeakPtr(), passkey_request_id,
                           std::move(success_cb), std::move(failure_cb)))) {
      DeferToRendererForFrame(web_frame, passkey_request_id, request_type);
    }
    return;
  }

  MaybeShowInterstitialAndRegister(std::move(params));
}

void PasskeyTabHelper::RecordPasswordLogin(std::string_view username,
                                           const url::Origin& origin) {
  if (origin.opaque()) {
    return;
  }
  automatic_upgrade_eligibility_ = AutomaticUpgradeEligibility{
      .username = std::string(username),
      .domain_rp_id = GetDomainAndRegistryOrHost(origin.host()),
      .timestamp = base::TimeTicks::Now(),
      .consumed = false,
  };
}

bool PasskeyTabHelper::HasAutomaticPasskeyUpgradeEligibility(
    const RegistrationRequestParams& params) const {
  if (web_state_->GetBrowserState()->IsOffTheRecord()) {
    return false;
  }
  if (!client_->IsAutomaticPasskeyUpgradeEnabled()) {
    return false;
  }
  if (!automatic_upgrade_eligibility_.has_value()) {
    return false;
  }
  if (automatic_upgrade_eligibility_->consumed) {
    return false;
  }
  base::TimeDelta elapsed =
      base::TimeTicks::Now() - automatic_upgrade_eligibility_->timestamp;
  if (elapsed.is_negative() || elapsed > kPasskeyUpgradeRecencyThreshold) {
    return false;
  }
  std::string username = params.UserEntity().name;
  std::string domain_rp_id = GetDomainAndRegistryOrHost(params.RpId());
  return automatic_upgrade_eligibility_->username == username &&
         automatic_upgrade_eligibility_->domain_rp_id == domain_rp_id;
}

// NOTE: If you change the domain matching logic in this method, please also
// update the corresponding logic in
// ios/chrome/credential_provider_extension/passkey_request_details.mm
// (hasMatchingPassword:).
bool PasskeyTabHelper::CanPerformAutomaticPasskeyUpgrade(
    const RegistrationRequestParams& params,
    const std::vector<password_manager::StoredCredential>& logins) {
  if (!HasAutomaticPasskeyUpgradeEligibility(params)) {
    return false;
  }

  std::string username = params.UserEntity().name;
  std::string domain_rp_id = GetDomainAndRegistryOrHost(params.RpId());

  for (const password_manager::StoredCredential& form : logins) {
    if (!form.blocked_by_user &&
        base::UTF16ToUTF8(form.username_value) == username &&
        GetDomainAndRegistryOrHost(form.url.host()) == domain_rp_id) {
      base::Time most_recent_time = std::max(
          {form.date_created, form.date_last_filled, form.date_last_used});
      base::TimeDelta time_since_last_use =
          base::Time::Now() - most_recent_time;
      if (!time_since_last_use.is_negative() &&
          time_since_last_use <= kPasskeyUpgradeRecencyThreshold) {
        automatic_upgrade_eligibility_->consumed = true;
        return true;
      }
    }
  }
  return false;
}

void PasskeyTabHelper::HandleRegistration(RegistrationRequestParams params) {
  IOSPasskeyClient::RequestInfo request_info = params.RequestInfo();
  PasskeyRequestParams::RequestType request_type = params.Type();

  // This check is performed after the Incognito interstitial (if applicable)
  // has been shown and the user has chosen to proceed. This is intentional
  // as we only want to enforce these policies when we are ready to proceed
  // with GPM saving.
  if (!client_->IsGpmPasskeySavingEnabled()) {
    DeferToRenderer(std::move(request_info), request_type);
    return;
  }
  CHECK(request_type == PasskeyRequestParams::RequestType::kConditionalCreate ||
        request_type == PasskeyRequestParams::RequestType::kModal);
  bool is_conditional =
      request_type == PasskeyRequestParams::RequestType::kConditionalCreate;

  if (is_conditional) {
    CHECK(!web_state_->GetBrowserState()->IsOffTheRecord());
    if (!password_store_ || !client_->IsAutomaticPasskeyUpgradeEnabled()) {
      // Automatic passkey upgrade is not allowed, defer to renderer.
      DeferToRenderer(std::move(request_info), request_type);
      return;
    }
  }

  const std::string& passkey_request_id = params.RequestId();
  registration_requests_.emplace(passkey_request_id, std::move(params));

  if (is_conditional) {
    // Automatic passkey upgrade is allowed, create a passkey.
    if (!is_querying_password_store_) {
      is_querying_password_store_ = true;
      password_store_->GetAutofillableLogins(weak_factory_.GetWeakPtr());
    }
  } else {
    // Open the creation confirmation bottom sheet. A passkey will end up being
    // created by StartPasskeyCreation() below upon confirmation by the user.
    client_->ShowCreationBottomSheet(std::move(request_info));
  }
}

bool PasskeyTabHelper::HasPendingValidationForTesting() const {
  return !loaders_.empty();
}

bool PasskeyTabHelper::HasCredential(const std::string& rp_id,
                                     const std::string& credential_id) const {
  if (!passkey_model_->IsReady()) {
    return false;
  }
  std::optional<sync_pb::WebauthnCredentialSpecifics> passkey =
      passkey_model_->GetPasskey(
          rp_id, credential_id,
          webauthn::PasskeyModel::ShadowedCredentials::kExclude);
  return passkey.has_value() && !passkey->hidden();
}

PasskeyTabHelper::PasskeyTabHelper(
    web::WebState* web_state,
    PasskeyModel* passkey_model,
    scoped_refptr<password_manager::PasswordStoreInterface> password_store,
    std::unique_ptr<IOSPasskeyClient> client)
    : passkey_model_(CHECK_DEREF(passkey_model)),
      password_store_(std::move(password_store)),
      web_state_(web_state->GetWeakPtr()),
      client_(std::move(client)) {
  CHECK(client_);
  web_state->AddObserver(this);

  // Observe WebFramesManager to be notified when frames become available.
  if (web::WebFramesManager* web_frames_manager =
          PasskeyJavaScriptFeature::GetInstance()->GetWebFramesManager(
              web_state)) {
    web_frames_manager->AddObserver(this);
  }

  passkey_model_observation_.Observe(&passkey_model_.get());
}

bool PasskeyTabHelper::IsSecurityStateAllowedForWebAuthn(
    const url::Origin& origin) const {
  if (OriginAllowedToMakeWebAuthnRequests(origin) !=
      ValidationStatus::kSuccess) {
    return false;
  }
  web::WebFrame* main_frame = GetMainWebFrame();
  if (!main_frame) {
    return false;
  }
  const url::Origin top_origin = main_frame->GetSecurityOrigin();
  if (OriginAllowedToMakeWebAuthnRequests(top_origin) !=
      ValidationStatus::kSuccess) {
    return false;
  }
  // Localhost is exempt from SSL certificate validation, but only when both the
  // caller and top-level origins are localhost.
  if (net::IsLocalhost(origin.GetURL()) &&
      net::IsLocalhost(top_origin.GetURL())) {
    return true;
  }
  return security_state::IsSslCertificateValid(
      security_state::GetSecurityLevelForWebState(web_state_.get()));
}

void PasskeyTabHelper::SetIOSPasskeyClientCommandsHandler(
    id<IOSPasskeyClientCommands> handler) {
  client_->SetIOSPasskeyClientCommandsHandler(handler);
}

PasskeyTabHelper::FrameHierarchy PasskeyTabHelper::GetFrameHierarchy(
    web::WebFrame* web_frame) const {
  web::WebFrame* main_frame = GetMainWebFrame();
  url::Origin top_origin =
      main_frame ? main_frame->GetSecurityOrigin() : url::Origin();
  bool is_cross_origin_iframe =
      !web_frame ||
      !web_frame->GetSecurityOrigin().IsSameOriginWith(top_origin);
  return FrameHierarchy{top_origin, is_cross_origin_iframe};
}

web::WebFrame* PasskeyTabHelper::GetMainWebFrame() const {
  if (!web_state_) {
    return nullptr;
  }

  web::WebFramesManager* web_frames_manager =
      PasskeyJavaScriptFeature::GetInstance()->GetWebFramesManager(
          web_state_.get());
  return web_frames_manager ? web_frames_manager->GetMainWebFrame() : nullptr;
}

web::WebFrame* PasskeyTabHelper::GetWebFrame(
    const std::string& frame_id) const {
  web::WebState* web_state = web_state_.get();
  if (!web_state) {
    return nullptr;
  }

  web::WebFramesManager* web_frames_manager =
      PasskeyJavaScriptFeature::GetInstance()->GetWebFramesManager(web_state);

  return web_frames_manager ? web_frames_manager->GetFrameWithId(frame_id)
                            : nullptr;
}

bool PasskeyTabHelper::HasExcludedPasskey(
    const RegistrationRequestParams& params) const {
  std::set<std::vector<uint8_t>> exclude_credentials =
      params.GetExcludeCredentialIds();
  if (exclude_credentials.empty()) {
    return false;
  }

  for (const sync_pb::WebauthnCredentialSpecifics& passkey :
       GetVisiblePasskeys(*passkey_model_, params.RpId())) {
    if (exclude_credentials.contains(ToByteVector(passkey.credential_id()))) {
      return true;
    }
  }
  return false;
}

std::vector<sync_pb::WebauthnCredentialSpecifics>
PasskeyTabHelper::GetFilteredPasskeys(
    const AssertionRequestParams& params) const {
  std::vector<sync_pb::WebauthnCredentialSpecifics> passkeys =
      GetVisiblePasskeys(*passkey_model_, params.RpId());
  if (passkeys.empty()) {
    return passkeys;
  }

  // If the allowed credentials array is empty, then the relying party accepts
  // any unhidden passkey credential.
  std::set<std::vector<uint8_t>> allow_credentials =
      params.GetAllowCredentialIds();
  if (allow_credentials.empty()) {
    return passkeys;
  }

  std::erase_if(
      passkeys, [&](const sync_pb::WebauthnCredentialSpecifics& cred) {
        return !allow_credentials.contains(ToByteVector(cred.credential_id()));
      });

  return passkeys;
}

void PasskeyTabHelper::AddNewPasskey(
    sync_pb::WebauthnCredentialSpecifics& passkey) {
  CHECK(passkey_model_utils::IsGpmPasskeyValid(passkey));
  passkey_model_->CreatePasskey(passkey);
  client_->ShowPasskeyCreationInfobar(passkey);
}

std::optional<AssertionRequestParams>
PasskeyTabHelper::ExtractParamsFromAssertionRequestsMap(
    std::string request_id) {
  assertion_request_delegates_.erase(request_id);

  // Get parameters and remove the entry from the map.
  auto params_handle = assertion_requests_.extract(request_id);
  if (params_handle) {
    return std::move(params_handle.mapped());
  }

  // Passkey request not found. The UI should never be requesting passkey
  // assertion for the same passkey request ID twice.
  base::debug::DumpWithoutCrashing();
  return std::nullopt;
}

std::optional<RegistrationRequestParams>
PasskeyTabHelper::ExtractParamsFromRegistrationRequestsMap(
    std::string request_id) {
  // Get parameters and remove the entry from the map.
  auto params_handle = registration_requests_.extract(request_id);
  if (params_handle) {
    return std::move(params_handle.mapped());
  }

  // Passkey request not found. The UI should never be requesting passkey
  // creation for the same passkey request ID twice.
  base::debug::DumpWithoutCrashing();
  return std::nullopt;
}

void PasskeyTabHelper::StartPasskeyCreation(std::string request_id,
                                            bool did_complete_uv) {
  std::optional<RegistrationRequestParams> optional_params =
      ExtractParamsFromRegistrationRequestsMap(request_id);
  if (!optional_params.has_value()) {
    // Passkey request not found.
    return;
  }

  RegistrationRequestParams params = std::move(*optional_params);
  web::WebFrame* web_frame = GetWebFrame(params.FrameId());
  if (!web_frame) {
    return;
  }

  if (HasExcludedPasskey(params)) {
    RejectPasskeyRequest(web_frame, request_id,
                         WebAuthnError::kInvalidStateError);
    return;
  }

  PasskeyTabHelper::FrameHierarchy frame_hierarchy =
      GetFrameHierarchy(web_frame);

  std::string client_data_json = BuildClientDataJson(
      {ClientDataRequestType::kWebAuthnCreate, web_frame->GetSecurityOrigin(),
       frame_hierarchy.top_origin, params.Challenge(),
       frame_hierarchy.is_cross_origin_iframe},
      /*payment_json=*/std::nullopt);

  if (base::FeatureList::IsEnabled(
          features::kDeviceAuthorizationPasskeyEncryption)) {
    CHECK(base::FeatureList::IsEnabled(
        features::kDeviceAuthorizationPasskeyDecryption));
    // TODO(crbug.com/434939433): Allow embedded ReAuth for modal creation once
    // the creation bottom sheet is dismissed before fetching keys.
    client_->FetchDeviceAuthorizationKeys(
        /*allow_reauth=*/false,
        base::BindOnce(
            &PasskeyTabHelper::OnDeviceAuthorizationKeysFetchedForCreation,
            this->AsWeakPtr(), std::move(params), std::move(client_data_json),
            did_complete_uv));
    return;
  }

  FetchTrustedVaultKeysForCreation(
      std::move(params), std::move(client_data_json),
      /*device_authorization_keys=*/{}, did_complete_uv);
}

std::optional<std::pair<std::string, PasskeyRequestParams::RequestType>>
PasskeyTabHelper::ExtractRequestInfo(const std::string& request_id) {
  if (registration_requests_.contains(request_id)) {
    std::optional<RegistrationRequestParams> optional_params =
        ExtractParamsFromRegistrationRequestsMap(request_id);
    if (optional_params.has_value()) {
      return std::make_pair(optional_params->FrameId(),
                            optional_params->Type());
    }
  } else if (assertion_requests_.contains(request_id)) {
    ClearAssertionDelegateCredentials(request_id);
    std::optional<AssertionRequestParams> optional_params =
        ExtractParamsFromAssertionRequestsMap(request_id);
    if (optional_params.has_value()) {
      return std::make_pair(optional_params->FrameId(),
                            optional_params->Type());
    }
  }

  return std::nullopt;
}

void PasskeyTabHelper::ClearAssertionDelegateCredentials(
    const std::string& request_id) {
  auto it = assertion_request_delegates_.find(request_id);
  if (it == assertion_request_delegates_.end()) {
    return;
  }
  base::WeakPtr<IOSWebAuthnCredentialsDelegate> delegate =
      std::move(it->second);
  assertion_request_delegates_.erase(it);
  if (delegate) {
    delegate->ClearCredentialsForRequest(request_id);
  }
}

void PasskeyTabHelper::RejectPendingRequest(const std::string& request_id) {
  auto request_info = ExtractRequestInfo(request_id);

  if (!request_info.has_value()) {
    // Passkey request not found.
    return;
  }

  const std::string& frame_id = request_info->first;

  if (frame_id.empty()) {
    return;
  }

  web::WebFrame* web_frame = GetWebFrame(frame_id);
  if (!web_frame) {
    return;
  }

  RejectPasskeyRequest(web_frame, request_id, WebAuthnError::kNotAllowedError);
}

void PasskeyTabHelper::RejectPasskeyRequest(web::WebFrame* web_frame,
                                            const std::string& request_id,
                                            WebAuthnError error) {
  PasskeyJavaScriptFeature::GetInstance()->RejectPasskeyRequest(
      web_frame, request_id, error);
}

void PasskeyTabHelper::DeferToRenderer(
    IOSPasskeyClient::RequestInfo request_info,
    PasskeyRequestParams::RequestType request_type) const {
  web::WebFrame* web_frame = GetWebFrame(request_info.frame_id);
  if (!web_frame) {
    return;
  }

  DeferToRendererForFrame(web_frame, request_info.request_id, request_type);
}

void PasskeyTabHelper::DeferToRendererForFrame(
    web::WebFrame* web_frame,
    const std::string& request_id,
    PasskeyRequestParams::RequestType request_type) const {
  PasskeyJavaScriptFeature::GetInstance()->DeferToRenderer(
      web_frame, request_id, request_type);
}

void PasskeyTabHelper::DeferPendingRequestToRenderer(
    const std::string& request_id) {
  auto request_info = ExtractRequestInfo(request_id);

  if (!request_info.has_value()) {
    // Passkey request not found.
    return;
  }

  const auto& [frame_id, request_type] = *request_info;

  if (frame_id.empty()) {
    return;
  }

  web::WebFrame* web_frame = GetWebFrame(frame_id);
  if (!web_frame) {
    return;
  }

  DeferToRendererForFrame(web_frame, request_id, request_type);
}

std::string PasskeyTabHelper::UsernameForRequest(
    const std::string& request_id) {
  // Check registration requests
  auto registration_it = registration_requests_.find(request_id);
  if (registration_it != registration_requests_.end()) {
    return registration_it->second.UserEntity().name;
  }

  return "";
}

std::string PasskeyTabHelper::RelyingPartyIdForRequest(
    const std::string& request_id) {
  // Check registration requests first.
  auto registration_it = registration_requests_.find(request_id);
  if (registration_it != registration_requests_.end()) {
    return registration_it->second.RpId();
  }

  // Check assertion requests next.
  auto assertion_it = assertion_requests_.find(request_id);
  if (assertion_it != assertion_requests_.end()) {
    return assertion_it->second.RpId();
  }

  return "";
}

std::optional<bool> PasskeyTabHelper::ShouldPerformUserVerification(
    const std::string& request_id) const {
  bool is_biometric_authentication_enabled = client_->IsBiometricsEnabled();

  auto assertion_it = assertion_requests_.find(request_id);
  if (assertion_it != assertion_requests_.end()) {
    return assertion_it->second.ShouldPerformUserVerification(
        is_biometric_authentication_enabled);
  }

  auto registration_it = registration_requests_.find(request_id);
  if (registration_it != registration_requests_.end()) {
    return registration_it->second.ShouldPerformUserVerification(
        is_biometric_authentication_enabled);
  }

  return std::nullopt;
}

PasskeyUserVerificationStatus PasskeyTabHelper::DetermineUserVerificationStatus(
    const PasskeyRequestParams& params,
    bool did_complete_uv) const {
  if (did_complete_uv) {
    return PasskeyUserVerificationStatus::kCompleted;
  }
  if (params.ShouldPerformUserVerification(client_->IsBiometricsEnabled())) {
    return PasskeyUserVerificationStatus::kRequired;
  }
  return PasskeyUserVerificationStatus::kNotRequired;
}

void PasskeyTabHelper::OnDeviceAuthorizationKeysFetchedForCreation(
    RegistrationRequestParams params,
    std::string client_data_json,
    bool did_complete_uv,
    DeviceAuthFetchResult result) {
  web::WebFrame* web_frame = GetWebFrame(params.FrameId());
  if (!web_frame) {
    return;
  }

  const DeviceAuthorizationKeys* keys = result.keys();
  if (!keys || keys->keys().empty()) {
    DeferToRendererForFrame(web_frame, params.RequestId(), params.Type());
    return;
  }

  FetchTrustedVaultKeysForCreation(
      std::move(params), std::move(client_data_json), *keys, did_complete_uv);
}

void PasskeyTabHelper::FetchTrustedVaultKeysForCreation(
    RegistrationRequestParams params,
    std::string client_data_json,
    DeviceAuthorizationKeys device_authorization_keys,
    bool did_complete_uv) {
  PasskeyUserVerificationStatus status =
      DetermineUserVerificationStatus(params, did_complete_uv);
  const bool allow_ui =
      params.Type() != PasskeyRequestParams::RequestType::kConditionalCreate;

  client_->FetchTrustedVaultKeys(
      ReauthenticatePurpose::kEncrypt, status, allow_ui,
      base::BindOnce(&PasskeyTabHelper::CompletePasskeyCreation,
                     this->AsWeakPtr(), std::move(params),
                     std::move(client_data_json),
                     std::move(device_authorization_keys)));
}

void PasskeyTabHelper::CompletePasskeyCreation(
    RegistrationRequestParams params,
    std::string client_data_json,
    DeviceAuthorizationKeys device_authorization_keys,
    std::vector<trusted_vault::TrustedVaultKeyAndVersion> trusted_vault_keys,
    bool did_complete_uv) {
  web::WebFrame* web_frame = GetWebFrame(params.FrameId());
  if (!web_frame) {
    return;
  }

  // `hw_protected` security domain currently supports a single secret.
  // TODO(crbug.com/588274186): Support multiple keys and pick the one with the
  // highest version instead of checking `size() != 1` and taking index `0`.
  const std::string& passkey_request_id = params.RequestId();
  if (trusted_vault_keys.size() != 1) {
    DeferToRendererForFrame(web_frame, passkey_request_id, params.Type());
    return;
  }

  // Create passkey and attestation object.
  passkey_model_utils::ExtensionInputData extension_input_data =
      params.ExtensionInputForCreation();
  auto [passkey, attestation_data] = CreatePasskeyAndAttestationObject(
      trusted_vault_keys[0],
      passkey_model_utils::FindLatestDeviceAuthorizationKey(
          device_authorization_keys),
      std::move(client_data_json), params.RpId(), params.UserEntity(),
      extension_input_data, did_complete_uv);

  if (!webauthn::passkey_model_utils::IsPasskeyValid(passkey)) {
    DeferToRendererForFrame(web_frame, passkey_request_id, params.Type());
    return;
  }

  // Add passkey to the passkey model and present the confirmation infobar.
  AddNewPasskey(passkey);

  // Resolve the PublicKeyCredential promise.
  const std::string& credential_id = passkey.credential_id();
  PasskeyJavaScriptFeature::GetInstance()->ResolveAttestationRequest(
      web_frame, passkey_request_id, credential_id,
      std::move(attestation_data));
  LogEvent(WebAuthenticationIOSContentAreaEvent::kCreateResolvedGpm,
           MediationFromRequestType(params.Type()));

  // Notify the client that the passkey creation process has completed.
  if (params.Type() == PasskeyRequestParams::RequestType::kModal) {
    client_->OnPasskeyCreated();
  }
}

void PasskeyTabHelper::StartPasskeyAssertion(std::string request_id,
                                             std::string credential_id,
                                             bool did_complete_uv) {
  std::optional<AssertionRequestParams> optional_params =
      ExtractParamsFromAssertionRequestsMap(request_id);
  if (!optional_params.has_value()) {
    // Passkey request not found.
    return;
  }

  AssertionRequestParams params = std::move(*optional_params);
  web::WebFrame* web_frame = GetWebFrame(params.FrameId());
  if (!web_frame) {
    return;
  }

  std::optional<sync_pb::WebauthnCredentialSpecifics> passkey =
      FindPasskey(GetFilteredPasskeys(params), std::move(credential_id));
  if (!passkey.has_value()) {
    DeferToRendererForFrame(web_frame, params.RequestId(), params.Type());
    return;
  }

  PasskeyTabHelper::FrameHierarchy frame_hierarchy =
      GetFrameHierarchy(web_frame);

  std::string client_data_json = BuildClientDataJson(
      {ClientDataRequestType::kWebAuthnGet, web_frame->GetSecurityOrigin(),
       frame_hierarchy.top_origin, params.Challenge(),
       frame_hierarchy.is_cross_origin_iframe},
      /*payment_json=*/std::nullopt);

  if (passkey->has_security_domain_encrypted() &&
      base::FeatureList::IsEnabled(
          features::kDeviceAuthorizationPasskeyDecryption)) {
    client_->FetchDeviceAuthorizationKeys(
        /*allow_reauth=*/true,
        base::BindOnce(
            &PasskeyTabHelper::OnDeviceAuthorizationKeysFetchedForAssertion,
            this->AsWeakPtr(), std::move(params), std::move(*passkey),
            std::move(client_data_json), did_complete_uv));
    return;
  }

  FetchTrustedVaultKeysForAssertion(
      std::move(params), std::move(*passkey), std::move(client_data_json),
      /*device_authorization_keys=*/{}, did_complete_uv);
}

void PasskeyTabHelper::OnDeviceAuthorizationKeysFetchedForAssertion(
    AssertionRequestParams params,
    sync_pb::WebauthnCredentialSpecifics passkey,
    std::string client_data_json,
    bool did_complete_uv,
    DeviceAuthFetchResult result) {
  web::WebFrame* web_frame = GetWebFrame(params.FrameId());
  if (!web_frame) {
    return;
  }

  const DeviceAuthorizationKeys* keys = result.keys();
  if (!keys || keys->keys().empty()) {
    DeferToRendererForFrame(web_frame, params.RequestId(), params.Type());
    return;
  }

  FetchTrustedVaultKeysForAssertion(std::move(params), std::move(passkey),
                                    std::move(client_data_json), *keys,
                                    did_complete_uv);
}

void PasskeyTabHelper::FetchTrustedVaultKeysForAssertion(
    AssertionRequestParams params,
    sync_pb::WebauthnCredentialSpecifics passkey,
    std::string client_data_json,
    DeviceAuthorizationKeys device_authorization_keys,
    bool did_complete_uv) {
  PasskeyUserVerificationStatus status =
      DetermineUserVerificationStatus(params, did_complete_uv);

  client_->FetchTrustedVaultKeys(
      ReauthenticatePurpose::kDecrypt, status, /*allow_ui=*/true,
      base::BindOnce(&PasskeyTabHelper::CompletePasskeyAssertion,
                     this->AsWeakPtr(), std::move(params), std::move(passkey),
                     std::move(client_data_json),
                     std::move(device_authorization_keys)));
}

void PasskeyTabHelper::CompletePasskeyAssertion(
    AssertionRequestParams params,
    sync_pb::WebauthnCredentialSpecifics passkey,
    std::string client_data_json,
    DeviceAuthorizationKeys device_authorization_keys,
    std::vector<trusted_vault::TrustedVaultKeyAndVersion> trusted_vault_keys,
    bool did_complete_uv) {
  web::WebFrame* web_frame = GetWebFrame(params.FrameId());
  if (!web_frame) {
    return;
  }

  // `hw_protected` security domain currently supports a single secret.
  // TODO(crbug.com/588274186): Support multiple keys (matching
  // `passkey.key_version()` or trying keys until decryption succeeds) instead
  // of checking `size() != 1` and taking index `0`.
  const std::string& passkey_request_id = params.RequestId();
  if (trusted_vault_keys.size() != 1) {
    DeferToRendererForFrame(web_frame, passkey_request_id, params.Type());
    return;
  }

  base::span<const uint8_t> device_authorization_key;
  if (passkey.has_security_domain_encrypted()) {
    const std::optional<base::span<const uint8_t>> key =
        passkey_model_utils::FindDeviceAuthorizationKeyWithVersion(
            device_authorization_keys,
            passkey.device_authorization_key_version());
    if (!key.has_value()) {
      DeferToRendererForFrame(web_frame, passkey_request_id, params.Type());
      return;
    }
    device_authorization_key = *key;
  }

  // Attempt to create an assertion object.
  const std::string& credential_id = passkey.credential_id();
  passkey_model_utils::ExtensionInputData extension_input_data =
      params.ExtensionInputForCredential(ToByteVector(credential_id));
  std::optional<PasskeyJavaScriptFeature::AssertionData> assertion_data =
      CreateAssertionObject(trusted_vault_keys[0], device_authorization_key,
                            passkey, std::move(client_data_json), params.RpId(),
                            extension_input_data, did_complete_uv);

  if (assertion_data.has_value()) {
    passkey_model_->UpdatePasskeyTimestamp(credential_id, base::Time::Now());

    // Resolve the PublicKeyCredential promise.
    PasskeyJavaScriptFeature::GetInstance()->ResolveAssertionRequest(
        web_frame, passkey_request_id, credential_id,
        std::move(*assertion_data));
    LogEvent(WebAuthenticationIOSContentAreaEvent::kGetResolvedGpm,
             MediationFromRequestType(params.Type()));
    password_manager::metrics_util::RecordBrowserAssistedLogin(
        password_manager::metrics_util::BrowserAssistedLoginType::
            kPasskeyStoredInGPM);
  } else {
    DeferToRendererForFrame(web_frame, passkey_request_id, params.Type());
  }
}

// WebStateObserver

void PasskeyTabHelper::WebStateDestroyed(web::WebState* web_state) {
  web_state->RemoveObserver(this);
  if (web::WebFramesManager* web_frames_manager =
          PasskeyJavaScriptFeature::GetInstance()->GetWebFramesManager(
              web_state)) {
    web_frames_manager->RemoveObserver(this);
  }
}

// WebFramesManager::Observer

void PasskeyTabHelper::WebFrameBecameAvailable(
    web::WebFramesManager* web_frames_manager,
    web::WebFrame* web_frame) {
  if (!web_frame) {
    return;
  }
  const std::string frame_id = web_frame->GetFrameId();

  auto it = requests_waiting_for_web_frame_.find(frame_id);
  if (it == requests_waiting_for_web_frame_.end()) {
    return;
  }

  // Move out the pending vector to process without reentrancy issues.
  std::vector<PendingRequest> pending = std::move(it->second);
  requests_waiting_for_web_frame_.erase(it);

  for (auto& request : pending) {
    if (std::holds_alternative<AssertionRequestParams>(request)) {
      HandleGetRequestedEvent(
          web_frame, std::move(std::get<AssertionRequestParams>(request)));
    } else {
      HandleCreateRequestedEvent(
          web_frame, std::move(std::get<RegistrationRequestParams>(request)));
    }
  }
}

base::WeakPtr<PasskeyTabHelper> PasskeyTabHelper::AsWeakPtr() {
  return weak_factory_.GetWeakPtr();
}

void PasskeyTabHelper::MaybeShowInterstitialAndRegister(
    RegistrationRequestParams params) {
  if (web_state_->GetBrowserState()->IsOffTheRecord()) {
    CHECK_EQ(params.Type(), PasskeyRequestParams::RequestType::kModal);
    LogEvent(WebAuthenticationIOSContentAreaEvent::kIncognitoInterstitialShown,
             PasskeyRequestMediation::kModal);
    client_->ShowInterstitial(
        base::BindOnce(&PasskeyTabHelper::OnInterstitialDecision,
                       weak_factory_.GetWeakPtr(), std::move(params)));
    return;
  }
  HandleRegistration(std::move(params));
}

void PasskeyTabHelper::OnInterstitialDecision(RegistrationRequestParams params,
                                              bool proceed) {
  if (!proceed) {
    web::WebFrame* web_frame = GetWebFrame(params.FrameId());
    if (web_frame) {
      RejectPasskeyRequest(web_frame, params.RequestId(),
                           WebAuthnError::kNotAllowedError);
    }
    return;
  }
  HandleRegistration(std::move(params));
}

void PasskeyTabHelper::OnGetPasswordStoreResultsOrErrorFrom(
    password_manager::PasswordStoreInterface* store,
    base::expected<std::vector<password_manager::StoredCredential>,
                   password_manager::PasswordStoreBackendError>
        results_or_error) {
  is_querying_password_store_ = false;

  if (!web_state_) {
    return;
  }

  std::vector<std::string> request_ids_to_process;
  for (const auto& [request_id, params] : registration_requests_) {
    if (params.Type() ==
        PasskeyRequestParams::RequestType::kConditionalCreate) {
      request_ids_to_process.push_back(request_id);
    }
  }

  const std::vector<password_manager::StoredCredential>* results = nullptr;
  if (results_or_error) {
    results = &*results_or_error;
  }

  for (const std::string& request_id : request_ids_to_process) {
    auto it = registration_requests_.find(request_id);
    if (it == registration_requests_.end()) {
      continue;
    }

    const RegistrationRequestParams& params = it->second;

    if (results && CanPerformAutomaticPasskeyUpgrade(params, *results)) {
      StartPasskeyCreation(request_id, /*did_complete_uv=*/false);
    } else {
      DeferToRenderer(params.RequestInfo(), params.Type());
      registration_requests_.erase(it);
    }
  }
}

void PasskeyTabHelper::OnPasskeysChanged(
    const std::vector<PasskeyModelChange>& changes) {}

void PasskeyTabHelper::OnPasskeyModelShuttingDown() {
  passkey_model_observation_.Reset();
}

void PasskeyTabHelper::OnPasskeyModelIsReady(bool is_ready) {
  if (!is_ready) {
    return;
  }

  std::vector<PendingRequest> pending =
      std::move(requests_waiting_for_passkey_model_);
  requests_waiting_for_passkey_model_.clear();

  for (auto& request : pending) {
    if (std::holds_alternative<AssertionRequestParams>(request)) {
      HandleGetRequestedEvent(
          std::move(std::get<AssertionRequestParams>(request)));
    } else {
      HandleCreateRequestedEvent(
          std::move(std::get<RegistrationRequestParams>(request)));
    }
  }
}

}  // namespace webauthn
