// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/payments/credit_card_fido_authenticator.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/notreached.h"
#include "base/strings/string_util.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/autofill/core/browser/data_manager/payments/payments_data_manager.h"
#include "components/autofill/core/browser/data_model/payments/credit_card.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/metrics/payments/better_auth_metrics.h"
#include "components/autofill/core/browser/payments/full_card_request.h"
#include "components/autofill/core/browser/payments/payments_autofill_client.h"
#include "components/autofill/core/browser/payments/payments_network_interface.h"
#include "components/autofill/core/browser/payments/payments_request_details.h"
#include "components/autofill/core/browser/payments/payments_service_url.h"
#include "components/autofill/core/browser/payments/payments_util.h"
#include "components/autofill/core/browser/strike_databases/payments/fido_authentication_strike_database.h"
#include "components/autofill/core/browser/studies/autofill_experiments.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/strike_database/strike_database.h"
#include "device/fido/public/authenticator_selection_criteria.h"
#include "device/fido/public/fido_transport_protocol.h"
#include "device/fido/public/fido_types.h"
#include "device/fido/public/public_key_credential_descriptor.h"
#include "google_apis/gaia/gaia_id.h"
#include "third_party/blink/public/mojom/webauthn/authenticator.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/android_info.h"
#endif

namespace autofill {

namespace {
// Default timeout for user to respond to WebAuthn prompt.
constexpr int kWebAuthnTimeoutMs = 3 * 60 * 1000;  // 3 minutes
constexpr char kGooglePaymentsRpid[] = "google.com";
constexpr char kGooglePaymentsRpName[] = "Google Payments";

std::vector<uint8_t> Base64ToBytes(std::string_view base64) {
  return base::Base64Decode(base64).value_or(std::vector<uint8_t>());
}

base::Value BytesToBase64(base::span<const uint8_t> bytes) {
  return base::Value(base::Base64Encode(bytes));
}

// Returns the failure to report to the requester of an authentication whose
// WebAuthn prompt ended with the error `status`.
CreditCardFidoAuthenticator::FidoAuthenticationResponse::FailureType
GetFailureTypeForWebauthnError(blink::mojom::AuthenticatorStatus status) {
  using FailureType =
      CreditCardFidoAuthenticator::FidoAuthenticationResponse::FailureType;
  switch (status) {
    // Most often, the user cancelled the prompt or did not pass the user
    // verification, so this is treated as a cancellation. WebAuthn reports an
    // authenticator that no longer has the credential the same way, which then
    // makes the authentication fail like a cancellation.
    case blink::mojom::AuthenticatorStatus::NOT_ALLOWED_ERROR:
    // The browser cancelled the request, the request competed with another
    // one, or the page was not focused. None of these say anything about the
    // authenticator.
    case blink::mojom::AuthenticatorStatus::ABORT_ERROR:
    case blink::mojom::AuthenticatorStatus::PENDING_REQUEST:
    case blink::mojom::AuthenticatorStatus::NOT_FOCUSED:
      return FailureType::kUnknown;
    default:
      // The other failure cases (more than 25) generally indicate that the
      // authenticator is not able to handle the request, and are treated as
      // unrecoverable.
      return FailureType::kUnrecoverableAuthenticatorError;
  }
}

}  // namespace

CreditCardFidoAuthenticator::CreditCardFidoAuthenticator(AutofillDriver* driver,
                                                         AutofillClient* client)
    : autofill_driver_(driver),
      autofill_client_(client),
      payments_network_interface_(
          client->GetPaymentsAutofillClient()->GetPaymentsNetworkInterface()),
      user_is_opted_in_(IsUserOptedIn()) {}

CreditCardFidoAuthenticator::~CreditCardFidoAuthenticator() {
  UpdateUserPref();
}

void CreditCardFidoAuthenticator::Authenticate(
    CreditCard card,
    base::WeakPtr<Requester> requester,
    base::DictValue request_options,
    std::optional<std::string> context_token) {
  card_ = std::move(card);
  requester_ = requester;
  context_token_ = context_token;

  // Cancel any previous pending WebAuthn requests.
  authenticator()->Cancel();

  if (IsValidRequestOptions(request_options)) {
    current_flow_ = Flow::kAuthenticationFlow;
    GetAssertion(ParseRequestOptions(std::move(request_options)));
  } else if (requester_) {
    requester_->OnFIDOAuthenticationComplete(
        FidoAuthenticationResponse{.did_succeed = false});
  }
}

void CreditCardFidoAuthenticator::EnrollAndAuthenticateWithCreationOptions(
    CreditCard card,
    base::WeakPtr<Requester> requester,
    base::DictValue creation_options) {
  card_ = std::move(card);
  requester_ = requester;

  // Cancel any previous pending WebAuthn requests.
  authenticator()->Cancel();

  if (IsValidCreationOptions(creation_options)) {
    current_flow_ = Flow::kEnrollmentDuringUnmaskFlow;
    MakeCredential(ParseCreationOptions(std::move(creation_options)));
  } else if (requester_) {
    requester_->OnFIDOAuthenticationComplete(
        FidoAuthenticationResponse{.did_succeed = false});
  }
}

void CreditCardFidoAuthenticator::EnrollAndAuthenticateWithRequestOptions(
    CreditCard card,
    base::WeakPtr<Requester> requester,
    base::DictValue request_options) {
  card_ = std::move(card);
  requester_ = requester;

  // Cancel any previous pending WebAuthn requests.
  authenticator()->Cancel();

  if (IsValidRequestOptions(request_options)) {
    current_flow_ = Flow::kEnrollmentDuringUnmaskFlow;
    GetAssertion(ParseRequestOptions(std::move(request_options)));
  } else if (requester_) {
    requester_->OnFIDOAuthenticationComplete(
        FidoAuthenticationResponse{.did_succeed = false});
  }
}

void CreditCardFidoAuthenticator::Register(std::string card_authorization_token,
                                           base::DictValue creation_options) {
  // Cancel any previous pending WebAuthn requests.
  authenticator()->Cancel();

  // If |creation_options| is set, then must enroll a new credential. Otherwise
  // directly send request to payments for opting in.
  card_authorization_token_ = card_authorization_token;
  if (!creation_options.empty()) {
    if (IsValidCreationOptions(creation_options)) {
      current_flow_ = Flow::kOptInWithChallengeFlow;
      MakeCredential(ParseCreationOptions(std::move(creation_options)));
    }
  } else {
    current_flow_ = Flow::kOptInFetchChallengeFlow;
    OptChange();
  }
}

void CreditCardFidoAuthenticator::Authorize(
    base::WeakPtr<Requester> requester,
    std::string card_authorization_token,
    base::DictValue request_options) {
  requester_ = requester;
  card_authorization_token_ = card_authorization_token;

  // Cancel any previous pending WebAuthn requests.
  authenticator()->Cancel();

  if (IsValidRequestOptions(request_options)) {
    // If user is already opted-in, then a new card is trying to be
    // authorized. Otherwise, a user with a credential on file is trying to
    // opt-in.
    current_flow_ = user_is_opted_in_ ? Flow::kFollowupAfterCvcAuthFlow
                                      : Flow::kOptInWithChallengeFlow;
    autofill_metrics::LogWebauthnEnrollmentPromptOffered(/*offered=*/true);
    GetAssertion(ParseRequestOptions(std::move(request_options)));
  } else {
    autofill_metrics::LogWebauthnEnrollmentPromptOffered(/*offered=*/false);
  }
}

void CreditCardFidoAuthenticator::OptOut() {
  // Cancel any previous pending WebAuthn requests.
  authenticator()->Cancel();

  current_flow_ = Flow::kOptOutFlow;
  card_authorization_token_ = std::string();
  OptChange();
}

void CreditCardFidoAuthenticator::ForceDisableMandatoryReauth() {
  // This is neither one of the flows that `current_flow_` tracks nor does it
  // depend on them: it is requested while the requester of a failed
  // authentication is being notified, and its response may arrive after
  // another flow has started.
  payments::OptChangeRequestDetails request_details;
  request_details.app_locale = payments_data_manager().app_locale();
  request_details.reason =
      payments::OptChangeRequestDetails::Reason::kForceDisableMandatoryReauth;
  payments_network_interface_->OptChange(
      request_details,
      base::BindOnce(
          &CreditCardFidoAuthenticator::OnDidForceDisableMandatoryReauth,
          weak_ptr_factory_.GetWeakPtr()));
}

void CreditCardFidoAuthenticator::IsUserVerifiable(
    base::OnceCallback<void(bool)> callback) {
  if (!IsCreditCardFidoAuthenticationEnabled() || !authenticator()) {
    std::move(callback).Run(false);
    return;
  }
#if BUILDFLAG(IS_ANDROID)
  // Due to Android N devices having a low market share, only Android P or
  // higher version devices are allowed to go through FIDO authentication.
  // Because Android N key is better than P key and can provide additional PIN
  // device unlock, payments servers accept WebAuthn credentials for Android N
  // key so that Android P+ devices can use N key to do the FIDO authentication.
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_P) {
    std::move(callback).Run(false);
    return;
  }
#endif  // BUILDFLAG(IS_ANDROID)
  authenticator()->IsUserVerifyingPlatformAuthenticatorAvailable(
      std::move(callback));
}

bool CreditCardFidoAuthenticator::IsUserOptedIn() {
  return IsCreditCardFidoAuthenticationEnabled() &&
         prefs::IsCreditCardFIDOAuthEnabled(autofill_client_->GetPrefs());
}

UserOptInIntention CreditCardFidoAuthenticator::GetUserOptInIntention(
    payments::UnmaskDetails& unmask_details) {
  // This local pref can be affected by the user toggling on the settings page.
  // And payments might not update in time. We derive user opt in/out intention
  // when we see the mismatch.
  user_is_opted_in_ = IsUserOptedIn();
  bool user_local_opt_in_status = IsUserOptedIn();

  // If payments is offering FIDO opt-in, then that means the user is not opted
  // in payments, but is eligible for opt-in. Only take action if the local pref
  // mismatches.
  if (unmask_details.server_denotes_fido_eligible_but_not_opted_in &&
      user_local_opt_in_status) {
#if BUILDFLAG(IS_ANDROID)
    // For Android, if local pref says user is opted in while payments not, it
    // denotes that user intended to opt in from settings page. We will opt user
    // in and hide the checkbox in the next checkout flow.
    // For intent to opt in, we also update |user_is_opted_in_| here so that
    // |current_flow_| can be correctly set to kOptInWithChallengeFlow when
    // calling Authorize() later.
    user_is_opted_in_ = false;
    return UserOptInIntention::kIntentToOptIn;
#else
    // For desktop, just update the local pref, since the desktop settings page
    // attempts opt-in at time of toggling the switch, unlike mobile.
    user_is_opted_in_ = false;
    UpdateUserPref();
#endif
  }

  // If payments is requesting a FIDO auth, then that means user is opted in
  // from payments. And if local pref says user is opted out, it denotes that
  // user intended to opt out.
  if (unmask_details.unmask_auth_method ==
          payments::PaymentsAutofillClient::UnmaskAuthMethod::kFido &&
      !user_local_opt_in_status) {
    return UserOptInIntention::kIntentToOptOut;
  }
  return UserOptInIntention::kUnspecified;
}

void CreditCardFidoAuthenticator::SetUserOptInStatusFromServer(
    bool user_is_opted_in) {
  user_is_opted_in_ = user_is_opted_in;
  UpdateUserPref();
}

void CreditCardFidoAuthenticator::CancelVerification() {
  authenticator()->Cancel();

  current_flow_ = Flow::kNoneFlow;
  // Full card request may not exist when this function is called. The full card
  // request is created in OnDidGetAssertion() but the flow can be cancelled
  // before than.
  if (full_card_request_)
    full_card_request_->OnFIDOVerificationCancelled();
}

#if !BUILDFLAG(IS_ANDROID)
void CreditCardFidoAuthenticator::OnWebauthnOfferDialogRequested(
    std::string card_authorization_token) {
  card_authorization_token_ = card_authorization_token;

  // Cancel any previous pending WebAuthn requests.
  authenticator()->Cancel();

  autofill_metrics::LogWebauthnOptInPromoShown();

  // At this point, it must be the case that the user is opted-out, otherwise
  // there would be no need to register the user. However, if the user is
  // opting-in through the settings page, the user preference is set to opted-in
  // directly from the toggle switch being turned on. Storing the actual opt-in
  // state in |user_is_opted_in_| for now, and will update the pref store once
  // the UI flow is complete to avoid abrupt UI changes.
  user_is_opted_in_ = false;
}

void CreditCardFidoAuthenticator::OnWebauthnOfferDialogUserResponse(
    bool did_accept) {
  if (did_accept) {
    // Wait until GetAssertion()/MakeCredential() to log user acceptance, since
    // user still has the option to cancel the dialog while the challenge is
    // being fetched.
    Register(card_authorization_token_);
  } else {
    // If user declined, log user decision. User may have initially accepted the
    // dialog, but then chose to cancel while the challenge was being fetched.
    autofill_metrics::LogWebauthnOptInPromoUserDecision(
        current_flow_ == Flow::kOptInFetchChallengeFlow
            ? autofill_metrics::WebauthnOptInPromoUserDecisionMetric::
                  kDeclinedAfterAccepting
            : autofill_metrics::WebauthnOptInPromoUserDecisionMetric::
                  kDeclinedImmediately);
    payments_network_interface_->CancelRequest();
    card_authorization_token_ = std::string();
    current_flow_ = Flow::kNoneFlow;
    if (auto* strike_database = GetOrCreateFidoAuthenticationStrikeDatabase()) {
      strike_database->AddStrikes(FidoAuthenticationStrikeDatabase::
                                      kStrikesToAddWhenOptInOfferDeclined);
    }
    user_is_opted_in_ = false;
    UpdateUserPref();
  }
}
#endif

FidoAuthenticationStrikeDatabase*
CreditCardFidoAuthenticator::GetOrCreateFidoAuthenticationStrikeDatabase() {
  if (!fido_authentication_strike_database_) {
    if (auto* strike_database = autofill_client_->GetStrikeDatabase()) {
      fido_authentication_strike_database_ =
          std::make_unique<FidoAuthenticationStrikeDatabase>(strike_database);
    }
  }
  return fido_authentication_strike_database_.get();
}

bool CreditCardFidoAuthenticator::IsValidRequestOptions(
    const base::DictValue& request_options) {
  if (request_options.empty() || !request_options.contains("challenge") ||
      !request_options.contains("key_info")) {
    return false;
  }

  const auto* key_info_list = request_options.FindList("key_info");

  if (key_info_list->empty()) {
    return false;
  }

  for (const base::Value& key_info : *key_info_list) {
    auto* dict = key_info.GetIfDict();
    if (!dict || !dict->FindString("credential_id")) {
      return false;
    }
  }

  return true;
}

bool CreditCardFidoAuthenticator::IsValidCreationOptions(
    const base::DictValue& creation_options) {
  return creation_options.contains("challenge");
}

void CreditCardFidoAuthenticator::GetAssertion(
    blink::mojom::PublicKeyCredentialRequestOptionsPtr request_options) {
#if !BUILDFLAG(IS_ANDROID)
  // On desktop, during an opt-in flow, close the WebAuthn offer dialog and get
  // ready to show the OS level authentication dialog. If dialog is already
  // closed, then the offer was declined during the fetching challenge process,
  // and thus returned early.
  if (current_flow_ == Flow::kOptInWithChallengeFlow) {
    if (autofill_client_->GetPaymentsAutofillClient()->CloseWebauthnDialog()) {
      // Now that the dialog has closed and will proceed to a WebAuthn prompt,
      // the user must have accepted the dialog without cancelling.
      autofill_metrics::LogWebauthnOptInPromoUserDecision(
          autofill_metrics::WebauthnOptInPromoUserDecisionMetric::kAccepted);
    } else {
      current_flow_ = Flow::kNoneFlow;
      return;
    }
  }
#endif
  authenticator()->GetAssertion(
      std::move(request_options),
      base::BindOnce(&CreditCardFidoAuthenticator::OnDidGetAssertion,
                     weak_ptr_factory_.GetWeakPtr()));
}

void CreditCardFidoAuthenticator::MakeCredential(
    blink::mojom::PublicKeyCredentialCreationOptionsPtr creation_options) {
#if !BUILDFLAG(IS_ANDROID)
  // On desktop, during an opt-in flow, close the WebAuthn offer dialog and get
  // ready to show the OS level authentication dialog. If dialog is already
  // closed, then the offer was declined during the fetching challenge process,
  // and thus returned early.
  if (current_flow_ == Flow::kOptInWithChallengeFlow) {
    if (autofill_client_->GetPaymentsAutofillClient()->CloseWebauthnDialog()) {
      // Now that the dialog has closed and will proceed to a WebAuthn prompt,
      // the user must have accepted the dialog without cancelling.
      autofill_metrics::LogWebauthnOptInPromoUserDecision(
          autofill_metrics::WebauthnOptInPromoUserDecisionMetric::kAccepted);
    } else {
      current_flow_ = Flow::kNoneFlow;
      return;
    }
  }
#endif
  authenticator()->MakeCredential(
      std::move(creation_options),
      base::BindOnce(&CreditCardFidoAuthenticator::OnDidMakeCredential,
                     weak_ptr_factory_.GetWeakPtr()));
}

void CreditCardFidoAuthenticator::OptChange(
    base::DictValue authenticator_response) {
  payments::OptChangeRequestDetails request_details;
  request_details.app_locale = payments_data_manager().app_locale();

  switch (current_flow_) {
    case Flow::kOptInWithChallengeFlow:
    case Flow::kOptInFetchChallengeFlow:
      request_details.reason =
          payments::OptChangeRequestDetails::Reason::kEnableFidoAuth;
      break;
    case Flow::kOptOutFlow:
      request_details.reason =
          payments::OptChangeRequestDetails::Reason::kDisableFidoAuth;
      break;
    case Flow::kFollowupAfterCvcAuthFlow:
      request_details.reason =
          payments::OptChangeRequestDetails::Reason::kAddCardForFidoAuth;
      break;
    default:
      NOTREACHED();
  }

  // If |authenticator_response| is set, that means the user just signed a
  // challenge. In which case, if |card_authorization_token_| is not empty, then
  // that will be required to bind a previous CVC check with this signature.
  // This will opt the user in and authorize the card corresponding to
  // |card_authorization_token_|.
  // If |authenticator_response| is not set, that means the user was fetching a
  // challenge, in which case |card_authorization_token_| will be required for
  // the subsequent OptChange call.
  autofill_metrics::WebauthnOptInParameters opt_change_metric;
  if (!authenticator_response.empty()) {
    request_details.fido_authenticator_response =
        std::move(authenticator_response);
    opt_change_metric =
        request_details.fido_authenticator_response->contains(
            "fido_assertion_info")
            ? autofill_metrics::WebauthnOptInParameters::kWithRequestChallenge
            : autofill_metrics::WebauthnOptInParameters::kWithCreationChallenge;
    if (!card_authorization_token_.empty()) {
      request_details.card_authorization_token = card_authorization_token_;
      card_authorization_token_ = std::string();
    }
  } else {
    opt_change_metric =
        autofill_metrics::WebauthnOptInParameters::kFetchingChallenge;
  }
  payments_network_interface_->OptChange(
      request_details,
      base::BindOnce(&CreditCardFidoAuthenticator::OnDidGetOptChangeResult,
                     weak_ptr_factory_.GetWeakPtr()));

  // Logging call if user was attempting to change their opt-in state.
  if (current_flow_ != Flow::kFollowupAfterCvcAuthFlow) {
    autofill_metrics::LogWebauthnOptChangeCalled(opt_change_metric);
  }
}

void CreditCardFidoAuthenticator::OnDidGetAssertion(
    blink::mojom::AuthenticatorStatus status,
    blink::mojom::GetAssertionAuthenticatorResponsePtr assertion_response,
    blink::mojom::WebAuthnDOMExceptionDetailsPtr dom_exception_details) {
  LogWebauthnResult(status);

  if (status == blink::mojom::AuthenticatorStatus::SUCCESS) {
    HandleGetAssertionSuccess(std::move(assertion_response));
  } else {
    HandleGetAssertionFailure(status);
  }
}

void CreditCardFidoAuthenticator::OnDidMakeCredential(
    blink::mojom::AuthenticatorStatus status,
    blink::mojom::MakeCredentialAuthenticatorResponsePtr attestation_response,
    blink::mojom::WebAuthnDOMExceptionDetailsPtr dom_exception_details) {
  LogWebauthnResult(status);

  // End the flow if there was an authentication error.
  if (status != blink::mojom::AuthenticatorStatus::SUCCESS) {
    // Treat failure to perform user verification as a strong signal not to
    // offer opt-in in the future.
    if (current_flow_ == Flow::kOptInWithChallengeFlow) {
      if (auto* strike_database =
              GetOrCreateFidoAuthenticationStrikeDatabase()) {
        strike_database->AddStrikes(
            FidoAuthenticationStrikeDatabase::
                kStrikesToAddWhenUserVerificationFailsOnOptInAttempt);
      }
      user_is_opted_in_ = false;
      UpdateUserPref();
    }

    // The enrollment during unmask flow is the only credential creation that a
    // requester is waiting for.
    const bool should_notify_requester =
        current_flow_ == Flow::kEnrollmentDuringUnmaskFlow;
    current_flow_ = Flow::kNoneFlow;
    if (should_notify_requester && requester_) {
      requester_->OnFIDOAuthenticationComplete(FidoAuthenticationResponse{
          .did_succeed = false,
          .failure_type = GetFailureTypeForWebauthnError(status)});
    }
    return;
  }

  base::DictValue response =
      ParseAttestationResponse(std::move(attestation_response));
  if (current_flow_ == Flow::kEnrollmentDuringUnmaskFlow) {
    GetFullCardViaFidoEnrollment(std::move(response));
    return;
  }
  OptChange(std::move(response));
}

void CreditCardFidoAuthenticator::OnDidGetOptChangeResult(
    payments::PaymentsAutofillClient::PaymentsRpcResult result,
    payments::OptChangeResponseDetails& response) {
  DCHECK(current_flow_ == Flow::kOptInFetchChallengeFlow ||
         current_flow_ == Flow::kOptOutFlow ||
         current_flow_ == Flow::kOptInWithChallengeFlow ||
         current_flow_ == Flow::kFollowupAfterCvcAuthFlow);

  // Update user preference to keep in sync with server.
  user_is_opted_in_ = response.user_is_opted_in.value_or(user_is_opted_in_);

  // When fetching the challenge on the settings page, don't update the user
  // preference yet. Otherwise the toggle will be visibly turned off, which may
  // seem confusing.
  bool is_settings_page = card_authorization_token_.empty();
  if (!is_settings_page || current_flow_ != Flow::kOptInFetchChallengeFlow) {
    UpdateUserPref();
  }

  // End the flow if the server responded with an error.
  if (result != payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess) {
#if !BUILDFLAG(IS_ANDROID)
    if (current_flow_ == Flow::kOptInFetchChallengeFlow) {
      autofill_client_->GetPaymentsAutofillClient()
          ->UpdateWebauthnOfferDialogWithError();
    }
#endif
    current_flow_ = Flow::kNoneFlow;
    return;
  }

  // If response contains |creation_options| or |request_options| and the last
  // opt-in attempt did not include a challenge, then invoke WebAuthn
  // registration/verification prompt. Otherwise end the flow.
  if (current_flow_ == Flow::kOptInFetchChallengeFlow) {
    if (response.fido_creation_options.has_value()) {
      Register(card_authorization_token_,
               std::move(response.fido_creation_options.value()));
    } else if (response.fido_request_options.has_value()) {
      Authorize(/*requester=*/nullptr, card_authorization_token_,
                std::move(response.fido_request_options.value()));
    }
  } else {
    current_flow_ = Flow::kNoneFlow;
  }
}

void CreditCardFidoAuthenticator::OnDidForceDisableMandatoryReauth(
    payments::PaymentsAutofillClient::PaymentsRpcResult result,
    payments::OptChangeResponseDetails& response) {
  // A failed request did not change anything on the server.
  user_is_opted_in_ = response.user_is_opted_in.value_or(user_is_opted_in_);
  UpdateUserPref();
}

void CreditCardFidoAuthenticator::OnFullCardRequestSucceeded(
    const payments::FullCardRequest& full_card_request,
    const CreditCard& card,
    const std::u16string& cvc) {
  DCHECK(current_flow_ == Flow::kAuthenticationFlow ||
         current_flow_ == Flow::kEnrollmentDuringUnmaskFlow);
  if (current_flow_ == Flow::kEnrollmentDuringUnmaskFlow) {
    // The server enrolled this device into FIDO authentication when it
    // unmasked the card. Keep the user preference in sync with the server,
    // because the opt-in and opt-out flows act on a mismatch between the two.
    user_is_opted_in_ = true;
    UpdateUserPref();
  }
  current_flow_ = Flow::kNoneFlow;

  if (!requester_)
    return;

  requester_->OnFIDOAuthenticationComplete(FidoAuthenticationResponse{
      .did_succeed = true, .card = &card, .cvc = cvc});
}

void CreditCardFidoAuthenticator::OnFullCardRequestFailed(
    CreditCard::RecordType card_type,
    payments::FullCardRequest::FailureType failure_type) {
  DCHECK(current_flow_ == Flow::kAuthenticationFlow ||
         current_flow_ == Flow::kEnrollmentDuringUnmaskFlow);
  current_flow_ = Flow::kNoneFlow;

  if (!requester_)
    return;

  const FidoAuthenticationResponse::FailureType response_failure_type =
      [failure_type] {
        switch (failure_type) {
          case payments::FullCardRequest::VERIFICATION_DECLINED:
            return FidoAuthenticationResponse::FailureType::
                kVerificationDeclined;
          case payments::FullCardRequest::
              VIRTUAL_CARD_RETRIEVAL_TRANSIENT_FAILURE:
            return FidoAuthenticationResponse::FailureType::
                kVirtualCardRetrievalTransientFailure;
          case payments::FullCardRequest::
              VIRTUAL_CARD_RETRIEVAL_PERMANENT_FAILURE:
            return FidoAuthenticationResponse::FailureType::
                kVirtualCardRetrievalPermanentFailure;
          case payments::FullCardRequest::GENERIC_FAILURE:
            return FidoAuthenticationResponse::FailureType::kGenericFailure;
          case payments::FullCardRequest::PROMPT_CLOSED:
          case payments::FullCardRequest::UNKNOWN:
            NOTREACHED();
        }
      }();
  requester_->OnFIDOAuthenticationComplete(FidoAuthenticationResponse{
      .did_succeed = false, .failure_type = response_failure_type});
}

blink::mojom::PublicKeyCredentialRequestOptionsPtr
CreditCardFidoAuthenticator::ParseRequestOptions(
    base::DictValue request_options) {
  auto options = blink::mojom::PublicKeyCredentialRequestOptions::New();
  options->extensions =
      blink::mojom::AuthenticationExtensionsClientInputs::New();

  std::string* const rpid = request_options.FindString("relying_party_id");
  options->relying_party_id = rpid ? std::move(*rpid) : kGooglePaymentsRpid;

  options->challenge =
      Base64ToBytes(CHECK_DEREF(request_options.FindString("challenge")));

  const std::optional<int> timeout = request_options.FindInt("timeout_millis");
  options->timeout = base::Milliseconds(timeout.value_or(kWebAuthnTimeoutMs));

  options->user_verification = device::UserVerificationRequirement::kRequired;

  options->allow_credentials =
      base::ToVector(CHECK_DEREF(request_options.FindList("key_info")),
                     [&](const base::Value& key_info) {
                       return ParseCredentialDescriptor(key_info);
                     });

  return options;
}

blink::mojom::PublicKeyCredentialCreationOptionsPtr
CreditCardFidoAuthenticator::ParseCreationOptions(
    base::DictValue creation_options) {
  auto options = blink::mojom::PublicKeyCredentialCreationOptions::New();

  std::string* const rpid = creation_options.FindString("relying_party_id");
  options->relying_party.id = rpid ? std::move(*rpid) : kGooglePaymentsRpid;

  std::string* const relying_party_name =
      creation_options.FindString("relying_party_name");
  options->relying_party.name = relying_party_name
                                    ? std::move(*relying_party_name)
                                    : kGooglePaymentsRpName;

  CoreAccountInfo account_info =
      payments_data_manager().GetAccountInfoForPaymentsServer();
  const std::string& gaia_id_str = account_info.gaia.ToString();
  options->user.id =
      std::vector<uint8_t>(gaia_id_str.begin(), gaia_id_str.end());
  options->user.display_name =
      std::string(autofill_client_->GetIdentityManager()
                      ->FindExtendedAccountInfo(account_info)
                      .GetGivenName()
                      .value_or(""));
  options->user.name = std::move(account_info.email);
  options->challenge =
      Base64ToBytes(CHECK_DEREF(creation_options.FindString("challenge")));

  if (const base::ListValue* identifier_list =
          creation_options.FindList("algorithm_identifier")) {
    for (const base::Value& algorithm_identifier : *identifier_list) {
      options->public_key_parameters.emplace_back(
          device::CredentialType::kPublicKey, algorithm_identifier.GetInt());
    }
  }

  const std::optional<int> timeout = creation_options.FindInt("timeout_millis");
  options->timeout = base::Milliseconds(timeout.value_or(kWebAuthnTimeoutMs));

  const std::string* attestation =
      creation_options.FindString("attestation_conveyance_preference");
  if (!attestation || base::EqualsCaseInsensitiveASCII(*attestation, "NONE")) {
    options->attestation = device::AttestationConveyancePreference::kNone;
  } else if (base::EqualsCaseInsensitiveASCII(*attestation, "INDIRECT")) {
    options->attestation = device::AttestationConveyancePreference::kIndirect;
  } else if (base::EqualsCaseInsensitiveASCII(*attestation, "DIRECT")) {
    options->attestation = device::AttestationConveyancePreference::kDirect;
  } else {
    NOTREACHED();
  }

  // Only allow user-verifying platform authenticators.
  options->authenticator_selection = device::AuthenticatorSelectionCriteria(
      device::AuthenticatorAttachment::kPlatform,
      device::ResidentKeyRequirement::kDiscouraged,
      device::UserVerificationRequirement::kRequired);

  // List of keys that Payments already knows about, and so should not make a
  // new credential.
  if (const base::ListValue* excluded_keys_list =
          creation_options.FindList("key_info")) {
    for (const base::Value& key_info : *excluded_keys_list) {
      options->exclude_credentials.push_back(
          ParseCredentialDescriptor(key_info));
    }
  }

  return options;
}

device::PublicKeyCredentialDescriptor
CreditCardFidoAuthenticator::ParseCredentialDescriptor(
    const base::Value& key_info) {
  std::vector<uint8_t> credential_id = Base64ToBytes(
      CHECK_DEREF(key_info.GetDict().FindString("credential_id")));

  device::FidoTransportProtocolSet authenticator_transports;
  const auto* transports =
      key_info.GetDict().FindList("authenticator_transport_support");
  if (transports && !transports->empty()) {
    for (const base::Value& transport_type : *transports) {
      std::optional<device::FidoTransportProtocol> protocol =
          device::ConvertToFidoTransportProtocol(
              base::ToLowerASCII(transport_type.GetString()));
      if (protocol.has_value())
        authenticator_transports.Put(*protocol);
    }
  }

  return device::PublicKeyCredentialDescriptor(
      device::CredentialType::kPublicKey, std::move(credential_id),
      authenticator_transports);
}

base::DictValue CreditCardFidoAuthenticator::ParseAssertionResponse(
    blink::mojom::GetAssertionAuthenticatorResponsePtr assertion_response) {
  base::DictValue response;
  response.Set("credential_id",
               BytesToBase64(assertion_response->info->raw_id));
  response.Set("authenticator_data",
               BytesToBase64(assertion_response->info->authenticator_data));
  response.Set("client_data",
               BytesToBase64(assertion_response->info->client_data_json));
  response.Set("signature", BytesToBase64(assertion_response->signature));
  return response;
}

base::DictValue CreditCardFidoAuthenticator::ParseAttestationResponse(
    blink::mojom::MakeCredentialAuthenticatorResponsePtr attestation_response) {
  base::DictValue response;

  base::DictValue fido_attestation_info;
  fido_attestation_info.Set(
      "client_data",
      BytesToBase64(attestation_response->info->client_data_json));
  fido_attestation_info.Set(
      "attestation_object",
      BytesToBase64(attestation_response->attestation_object));

  base::ListValue authenticator_transport_list;
  for (device::FidoTransportProtocol protocol :
       attestation_response->transports) {
    authenticator_transport_list.Append(
        base::ToUpperASCII(device::ToString(protocol)));
  }

  response.Set("fido_attestation_info", std::move(fido_attestation_info));
  response.Set("authenticator_transport",
               std::move(authenticator_transport_list));

  return response;
}

void CreditCardFidoAuthenticator::LogWebauthnResult(
    blink::mojom::AuthenticatorStatus status) {
  autofill_metrics::WebauthnFlowEvent event;
  switch (current_flow_) {
    case Flow::kAuthenticationFlow:
      event = autofill_metrics::WebauthnFlowEvent::kImmediateAuthentication;
      break;
    case Flow::kEnrollmentDuringUnmaskFlow:
      event = autofill_metrics::WebauthnFlowEvent::kEnrollmentDuringUnmask;
      break;
    case Flow::kFollowupAfterCvcAuthFlow:
      event = autofill_metrics::WebauthnFlowEvent::kAuthenticationAfterCvc;
      break;
    case Flow::kOptInWithChallengeFlow:
      event = card_authorization_token_.empty()
                  ? autofill_metrics::WebauthnFlowEvent::kSettingsPageOptIn
                  : autofill_metrics::WebauthnFlowEvent::kCheckoutOptIn;
      break;
    default:
      NOTREACHED();
  }

  // TODO(crbug.com/40621544): Add metrics for revoked pending WebAuthn
  // requests.
  autofill_metrics::WebauthnResultMetric metric;
  switch (status) {
    case blink::mojom::AuthenticatorStatus::SUCCESS:
      metric = autofill_metrics::WebauthnResultMetric::kSuccess;
      break;
    case blink::mojom::AuthenticatorStatus::NOT_ALLOWED_ERROR:
      metric = autofill_metrics::WebauthnResultMetric::kNotAllowedError;
      break;
    default:
      metric = autofill_metrics::WebauthnResultMetric::kOtherError;
      break;
  }
  autofill_metrics::LogWebauthnResult(event, metric);
}

void CreditCardFidoAuthenticator::UpdateUserPref() {
  prefs::SetCreditCardFIDOAuthEnabled(autofill_client_->GetPrefs(),
                                      user_is_opted_in_);
}

void CreditCardFidoAuthenticator::HandleGetAssertionSuccess(
    blink::mojom::GetAssertionAuthenticatorResponsePtr assertion_response) {
  switch (current_flow_) {
    case Flow::kAuthenticationFlow: {
      std::optional<url::Origin> last_committed_primary_main_frame_origin;
      if (card_->record_type() == CreditCard::RecordType::kVirtualCard) {
        last_committed_primary_main_frame_origin =
            payments::GetPrimaryMainFrameOriginForUnmask(*autofill_client_);
        if (!last_committed_primary_main_frame_origin) {
          OnFullCardRequestFailed(card_->record_type(),
                                  payments::FullCardRequest::FailureType::
                                      VIRTUAL_CARD_RETRIEVAL_TRANSIENT_FAILURE);
          return;
        }
      }
      base::DictValue response =
          ParseAssertionResponse(std::move(assertion_response));
      full_card_request_ =
          std::make_unique<payments::FullCardRequest>(autofill_client_);
      full_card_request_->GetFullCardViaFidoVerification(
          *card_, payments::PaymentsAutofillClient::UnmaskCardReason::kAutofill,
          weak_ptr_factory_.GetWeakPtr(), std::move(response),
          std::move(last_committed_primary_main_frame_origin), context_token_);
      // Return here to skip the OptChange call.
      return;
    }
    case Flow::kEnrollmentDuringUnmaskFlow: {
      base::DictValue response;
      response.Set("fido_assertion_info",
                   ParseAssertionResponse(std::move(assertion_response)));
      GetFullCardViaFidoEnrollment(std::move(response));
      // Return here to skip the OptChange call.
      return;
    }
    case Flow::kFollowupAfterCvcAuthFlow: {
      // The user-facing portion of the authorization is complete, which should
      // be reported so that the form can be filled.
      if (requester_)
        requester_->OnFidoAuthorizationComplete(/*did_succeed=*/true);
      break;
    }
    case Flow::kOptInWithChallengeFlow: {
#if BUILDFLAG(IS_ANDROID)
      // For Android, opt-in flow (kOptInWithChallengeFlow) also delays form
      // filling.
      if (requester_)
        requester_->OnFidoAuthorizationComplete(/*did_succeed=*/true);
#endif
      break;
    }
    case Flow::kNoneFlow:
    case Flow::kOptInFetchChallengeFlow:
    case Flow::kOptOutFlow: {
      NOTREACHED();
    }
  }

  base::DictValue response;
  response.Set("fido_assertion_info",
               ParseAssertionResponse(std::move(assertion_response)));
  OptChange(std::move(response));
}

void CreditCardFidoAuthenticator::HandleGetAssertionFailure(
    blink::mojom::AuthenticatorStatus status) {
  switch (current_flow_) {
    case Flow::kAuthenticationFlow:
    case Flow::kEnrollmentDuringUnmaskFlow: {
      // End the flow if there was an authentication error.
      if (requester_) {
        requester_->OnFIDOAuthenticationComplete(FidoAuthenticationResponse{
            .did_succeed = false,
            .failure_type = GetFailureTypeForWebauthnError(status)});
      }
      break;
    }
    case Flow::kFollowupAfterCvcAuthFlow: {
      if (requester_)
        requester_->OnFidoAuthorizationComplete(/*did_succeed=*/false);
      break;
    }
    case Flow::kOptInWithChallengeFlow: {
      // Treat failure to perform user verification as a strong signal not to
      // offer opt-in in the future.
#if BUILDFLAG(IS_ANDROID)
      // For Android, even if GetAssertion fails for opting-in, we still report
      // success to |requester_| to fill the form with the fetched card info.
      if (requester_) {
        requester_->OnFidoAuthorizationComplete(/*did_succeed=*/true);
      }
#endif  // BUILDFLAG(IS_ANDROID)
      if (auto* strike_database =
              GetOrCreateFidoAuthenticationStrikeDatabase()) {
        strike_database->AddStrikes(
            FidoAuthenticationStrikeDatabase::
                kStrikesToAddWhenUserVerificationFailsOnOptInAttempt);
      }
      user_is_opted_in_ = false;
      UpdateUserPref();
      break;
    }

    case Flow::kNoneFlow:
    case Flow::kOptInFetchChallengeFlow:
    case Flow::kOptOutFlow: {
      NOTREACHED();
    }
  }
  current_flow_ = Flow::kNoneFlow;
}

void CreditCardFidoAuthenticator::GetFullCardViaFidoEnrollment(
    base::DictValue fido_authenticator_response) {
  full_card_request_ =
      std::make_unique<payments::FullCardRequest>(autofill_client_);
  full_card_request_->GetFullCardViaFidoEnrollment(
      *card_, payments::PaymentsAutofillClient::UnmaskCardReason::kAutofill,
      weak_ptr_factory_.GetWeakPtr(), std::move(fido_authenticator_response));
}

webauthn::InternalAuthenticator* CreditCardFidoAuthenticator::authenticator() {
  if (!authenticator_) {
    authenticator_ =
        autofill_client_->GetPaymentsAutofillClient()
            ->CreateCreditCardInternalAuthenticator(autofill_driver_.get());
    // `authenticator_` may be null for unsupported platforms.
    if (authenticator_) {
      authenticator_->SetEffectiveOrigin(
          url::Origin::Create(payments::GetBaseSecureUrl()));
    }
  }
  return authenticator_.get();
}

}  // namespace autofill
