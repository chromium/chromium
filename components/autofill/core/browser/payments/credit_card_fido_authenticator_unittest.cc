// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/payments/credit_card_fido_authenticator.h"

#include <stddef.h>

#include <algorithm>
#include <memory>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/memory/ref_counted.h"
#include "base/metrics/field_trial.h"
#include "base/metrics/metrics_hashes.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/autofill/core/browser/data_manager/payments/test_payments_data_manager.h"
#include "components/autofill/core/browser/data_manager/personal_data_manager.h"
#include "components/autofill/core/browser/data_manager/test_personal_data_manager.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_profile.h"
#include "components/autofill/core/browser/data_model/payments/credit_card.h"
#include "components/autofill/core/browser/data_quality/validation.h"
#include "components/autofill/core/browser/foundations/test_autofill_client.h"
#include "components/autofill/core/browser/foundations/test_autofill_driver.h"
#include "components/autofill/core/browser/foundations/with_test_autofill_client_driver_manager.h"
#include "components/autofill/core/browser/metrics/form_events/form_events.h"
#include "components/autofill/core/browser/metrics/payments/better_auth_metrics.h"
#include "components/autofill/core/browser/payments/full_card_request.h"
#include "components/autofill/core/browser/payments/payments_autofill_client.h"
#include "components/autofill/core/browser/payments/payments_request_details.h"
#include "components/autofill/core/browser/payments/payments_service_url.h"
#include "components/autofill/core/browser/payments/test_authentication_requester.h"
#include "components/autofill/core/browser/payments/test_credit_card_fido_authenticator.h"
#include "components/autofill/core/browser/payments/test_internal_authenticator.h"
#include "components/autofill/core/browser/payments/test_payments_network_interface.h"
#include "components/autofill/core/browser/single_field_fillers/autocomplete/autocomplete_history_manager.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/browser/test_utils/test_autofill_clock.h"
#include "components/autofill/core/browser/webdata/autofill_webdata_service.h"
#include "components/autofill/core/common/autofill_clock.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "components/autofill/core/common/autofill_switches.h"
#include "components/autofill/core/common/autofill_util.h"
#include "components/prefs/pref_service.h"
#include "components/security_state/core/security_state.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync/test/test_sync_service.h"
#include "components/variations/scoped_variations_ids_provider.h"
#include "components/version_info/channel.h"
#include "net/base/url_util.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/gfx/geometry/rect.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace autofill {
namespace {

constexpr char kTestGUID[] = "00000000-0000-0000-0000-000000000001";
constexpr char kTestNumber[] = "4234567890123456";  // Visa
constexpr char16_t kTestNumber16[] = u"4234567890123456";
constexpr char kTestRelyingPartyId[] = "google.com";
// Base64 encoding of "This is a test challenge".
constexpr char kTestChallenge[] = "VGhpcyBpcyBhIHRlc3QgY2hhbGxlbmdl";
// Base64 encoding of "This is a test Credential ID".
constexpr char kTestCredentialId[] = "VGhpcyBpcyBhIHRlc3QgQ3JlZGVudGlhbCBJRC4=";
// Base64 encoding of "This is a test signature".
constexpr char kTestSignature[] = "VGhpcyBpcyBhIHRlc3Qgc2lnbmF0dXJl";
constexpr char kTestAuthToken[] = "dummy_card_authorization_token";
constexpr std::string_view kEnrollmentOfferedHistogramName =
    "Autofill.BetterAuth.EnrollmentPromptOffered";

std::vector<uint8_t> Base64ToBytes(std::string base64) {
  return base::Base64Decode(base64).value_or(std::vector<uint8_t>());
}

std::string BytesToBase64(const std::vector<uint8_t> bytes) {
  return base::Base64Encode(bytes);
}

}  // namespace
// The anonymous namespace needs to end here because of `friend`ships between
// the tests and the production code.

class CreditCardFidoAuthenticatorTest
    : public testing::Test,
      public WithTestAutofillClientDriverManager<> {
 public:
  void SetUp() override {
    InitAutofillClient();

    CreateAndActivateAutofillDriver();

    payments_autofill_client().set_payments_network_interface(
        std::make_unique<payments::TestPaymentsNetworkInterface>(
            autofill_client().GetURLLoaderFactory(),
            autofill_client().GetIdentityManager(), &personal_data_manager()));
    autofill_client().set_test_strike_database(
        std::make_unique<TestStrikeDatabase>());
    fido_authenticator_ = std::make_unique<CreditCardFidoAuthenticator>(
        &autofill_driver(), &autofill_client());
  }

  CreditCard CreateServerCard(std::string guid, std::string number) {
    CreditCard masked_server_card = CreditCard();
    test::SetCreditCardInfo(&masked_server_card, "Elvis Presley",
                            number.c_str(), test::NextMonth().c_str(),
                            test::NextYear().c_str(), "1");
    masked_server_card.set_guid(guid);
    masked_server_card.set_record_type(
        CreditCard::RecordType::kMaskedServerCard);

    personal_data_manager().test_payments_data_manager().ClearCreditCards();
    personal_data_manager().test_payments_data_manager().AddServerCreditCard(
        masked_server_card);

    return masked_server_card;
  }

  base::DictValue GetTestRequestOptions(std::string challenge,
                                        std::string relying_party_id,
                                        std::string credential_id) {
    base::DictValue request_options;

    // Building the following JSON structure--
    // request_options = {
    //   "challenge": challenge,
    //   "timeout_millis": kTestTimeoutSeconds,
    //   "relying_party_id": relying_party_id,
    //   "key_info": [{
    //       "credential_id": credential_id,
    //       "authenticator_transport_support": ["INTERNAL"]
    // }]}
    request_options.Set("challenge", base::Value(challenge));
    request_options.Set("relying_party_id", base::Value(relying_party_id));

    base::DictValue key_info;
    key_info.Set("credential_id", base::Value(credential_id));
    key_info.Set("authenticator_transport_support",
                 base::Value(base::Value::Type::LIST));
    key_info.FindList("authenticator_transport_support")->Append("INTERNAL");

    request_options.Set("key_info", base::Value(base::Value::Type::LIST));
    request_options.FindList("key_info")->Append(std::move(key_info));
    return request_options;
  }

  base::DictValue GetTestCreationOptions(std::string challenge,
                                         std::string relying_party_id) {
    base::DictValue creation_options;
    if (!challenge.empty())
      creation_options.Set("challenge", base::Value(challenge));
    creation_options.Set("relying_party_id", base::Value(relying_party_id));
    return creation_options;
  }

  // Invokes GetRealPan callback.
  void GetRealPan(payments::PaymentsAutofillClient::PaymentsRpcResult result,
                  const std::string& real_pan,
                  bool is_virtual_card = false) {
    DCHECK(fido_authenticator().full_card_request_);
    payments::UnmaskResponseDetails response;
    response.card_type = is_virtual_card ? payments::PaymentsAutofillClient::
                                               PaymentsRpcCardType::kVirtualCard
                                         : payments::PaymentsAutofillClient::
                                               PaymentsRpcCardType::kServerCard;
    fido_authenticator().full_card_request_->OnDidGetRealPan(
        result, response.with_real_pan(real_pan));
  }

  // Returns the details of the pending request that unmasks the card.
  const payments::UnmaskRequestDetails* GetUnmaskRequestDetails() {
    CHECK(fido_authenticator().full_card_request_);
    return fido_authenticator()
        .full_card_request_->GetUnmaskRequestDetailsForTesting();
  }

  // Returns whether the creation of a credential was requested from the
  // platform authenticator.
  bool MakeCredentialCalled() {
    return static_cast<TestInternalAuthenticator*>(
               fido_authenticator().authenticator())
        ->make_credential_called();
  }

  // Mocks an OptChange response from the PaymentsNetworkInterface.
  void OptChange(payments::PaymentsAutofillClient::PaymentsRpcResult result,
                 bool user_is_opted_in,
                 bool include_creation_options = false,
                 bool include_request_options = false) {
    payments::OptChangeResponseDetails response;
    response.user_is_opted_in = user_is_opted_in;
    if (include_creation_options) {
      response.fido_creation_options =
          GetTestCreationOptions(kTestChallenge, kTestRelyingPartyId);
    }
    if (include_request_options) {
      response.fido_request_options = GetTestRequestOptions(
          kTestChallenge, kTestRelyingPartyId, kTestCredentialId);
    }
    fido_authenticator().OnDidGetOptChangeResult(result, response);
  }

  // Mock WebAuthn prompts that end with the error `status`.
  void FailGetAssertion(blink::mojom::AuthenticatorStatus status) {
    fido_authenticator().OnDidGetAssertion(status, nullptr,
                                           /*dom_exception_details=*/nullptr);
  }
  void FailMakeCredential(blink::mojom::AuthenticatorStatus status) {
    fido_authenticator().OnDidMakeCredential(status, nullptr,
                                             /*dom_exception_details=*/nullptr);
  }

  void SetUserOptInPreference(bool user_is_opted_in) {
    prefs::SetCreditCardFIDOAuthEnabled(autofill_client().GetPrefs(),
                                        user_is_opted_in);
    fido_authenticator().user_is_opted_in_ =
        fido_authenticator().IsUserOptedIn();
  }

 protected:
  CreditCardFidoAuthenticator& fido_authenticator() {
    return *fido_authenticator_;
  }
  TestPersonalDataManager& personal_data_manager() {
    return autofill_client().GetPersonalDataManager();
  }
  payments::TestPaymentsNetworkInterface& payments_network_interface() {
    return static_cast<payments::TestPaymentsNetworkInterface&>(
        *payments_autofill_client().GetPaymentsNetworkInterface());
  }
  TestAuthenticationRequester& requester() { return requester_; }

 private:
  base::test::TaskEnvironment task_environment_;
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};
  TestAuthenticationRequester requester_;
  std::unique_ptr<CreditCardFidoAuthenticator> fido_authenticator_;
};

TEST_F(CreditCardFidoAuthenticatorTest, IsUserOptedIn_False) {
  SetUserOptInPreference(false);
  EXPECT_FALSE(fido_authenticator().IsUserOptedIn());
}

TEST_F(CreditCardFidoAuthenticatorTest, IsUserOptedIn_True) {
  SetUserOptInPreference(true);
  EXPECT_TRUE(fido_authenticator().IsUserOptedIn());
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(CreditCardFidoAuthenticatorTest,
       GetUserOptInIntention_IntentToOptIn_Android) {
  // If payments is offering to opt-in, then that means user is not opted in
  // from payments.
  payments::UnmaskDetails unmask_details;
  unmask_details.server_denotes_fido_eligible_but_not_opted_in = true;
  // Set the local preference to be enabled, which denotes user manually opted
  // in from settings page, and Payments did not update the status in time.
  SetUserOptInPreference(true);
  EXPECT_TRUE(fido_authenticator().IsUserOptedIn());

  EXPECT_EQ(fido_authenticator().GetUserOptInIntention(unmask_details),
            UserOptInIntention::kIntentToOptIn);
  // On Android, the local pref is not consistent with payments until opt-in
  // succeeds, so it is unnecessary to check that IsUserOptedIn() is true here,
  // since it will not have updated yet.
}
#else
TEST_F(CreditCardFidoAuthenticatorTest,
       GetUserOptInIntention_IntentToOptIn_Desktop) {
  // If payments is offering to opt-in, then that means user is not opted in
  // from payments.
  payments::UnmaskDetails unmask_details;
  unmask_details.server_denotes_fido_eligible_but_not_opted_in = true;
  // Set the local preference to be enabled, which denotes user manually opted
  // in from settings page and Payments did not update the status in time, or
  // something updated on the server side which caused Chrome to be out of sync.
  SetUserOptInPreference(true);
  EXPECT_TRUE(fido_authenticator().IsUserOptedIn());

  // We won't return user intent to opt in for Desktop.
  EXPECT_EQ(fido_authenticator().GetUserOptInIntention(unmask_details),
            UserOptInIntention::kUnspecified);
  // We update mismatched local pref for Desktop in order to be consistent with
  // payments.
  EXPECT_FALSE(fido_authenticator().IsUserOptedIn());
}
#endif

TEST_F(CreditCardFidoAuthenticatorTest, GetUserOptInIntention_IntentToOptOut) {
  // If payments is requesting a FIDO auth, then that means user is opted in
  // from payments.
  payments::UnmaskDetails unmask_details;
  unmask_details.unmask_auth_method =
      payments::PaymentsAutofillClient::UnmaskAuthMethod::kFido;
  // Set the local preference to be disabled, which denotes user manually opted
  // out from settings page, and Payments did not update the status in time.
  SetUserOptInPreference(false);
  EXPECT_FALSE(fido_authenticator().IsUserOptedIn());

  EXPECT_EQ(fido_authenticator().GetUserOptInIntention(unmask_details),
            UserOptInIntention::kIntentToOptOut);
  // The local pref is not consistent with payments until opt-out succeeds, so
  // it is unnecessary to check that IsUserOptedIn() is false here, since it
  // will not have updated yet.
}

TEST_F(CreditCardFidoAuthenticatorTest, IsUserVerifiable_False) {
  fido_authenticator().IsUserVerifiable(
      base::BindOnce(&TestAuthenticationRequester::IsUserVerifiableCallback,
                     requester().GetWeakPtr()));
  EXPECT_FALSE(requester().is_user_verifiable().value());
}

TEST_F(CreditCardFidoAuthenticatorTest, ParseRequestOptions) {
  base::DictValue request_options_json = GetTestRequestOptions(
      kTestChallenge, kTestRelyingPartyId, kTestCredentialId);

  blink::mojom::PublicKeyCredentialRequestOptionsPtr request_options_ptr =
      fido_authenticator().ParseRequestOptions(std::move(request_options_json));
  EXPECT_EQ(BytesToBase64(request_options_ptr->challenge), kTestChallenge);
  EXPECT_EQ(request_options_ptr->relying_party_id, kTestRelyingPartyId);
  EXPECT_EQ(BytesToBase64(request_options_ptr->allow_credentials.front().id),
            kTestCredentialId);
  EXPECT_FALSE(request_options_ptr->extensions.is_null());
}

TEST_F(CreditCardFidoAuthenticatorTest, ParseAssertionResponse) {
  blink::mojom::GetAssertionAuthenticatorResponsePtr assertion_response_ptr =
      blink::mojom::GetAssertionAuthenticatorResponse::New();
  assertion_response_ptr->info = blink::mojom::CommonCredentialInfo::New();
  assertion_response_ptr->info->raw_id = Base64ToBytes(kTestCredentialId);
  assertion_response_ptr->signature = Base64ToBytes(kTestSignature);

  base::DictValue assertion_response_json =
      fido_authenticator().ParseAssertionResponse(
          std::move(assertion_response_ptr));
  EXPECT_EQ(assertion_response_json.FindStr("credential_id"),
            kTestCredentialId);
  EXPECT_EQ(assertion_response_json.FindStr("signature"), kTestSignature);
}

TEST_F(CreditCardFidoAuthenticatorTest, ParseCreationOptions) {
  base::DictValue creation_options_json =
      GetTestCreationOptions(kTestChallenge, kTestRelyingPartyId);

  blink::mojom::PublicKeyCredentialCreationOptionsPtr creation_options_ptr =
      fido_authenticator().ParseCreationOptions(
          std::move(creation_options_json));
  EXPECT_EQ(BytesToBase64(creation_options_ptr->challenge), kTestChallenge);
  EXPECT_EQ(creation_options_ptr->relying_party.id, kTestRelyingPartyId);

  // Ensure only platform authenticators are allowed.
  EXPECT_EQ(
      creation_options_ptr->authenticator_selection->authenticator_attachment,
      device::AuthenticatorAttachment::kPlatform);
  EXPECT_EQ(creation_options_ptr->authenticator_selection
                ->user_verification_requirement,
            device::UserVerificationRequirement::kRequired);
}

TEST_F(CreditCardFidoAuthenticatorTest, ParseAttestationResponse) {
  blink::mojom::MakeCredentialAuthenticatorResponsePtr
      attestation_response_ptr =
          blink::mojom::MakeCredentialAuthenticatorResponse::New();
  attestation_response_ptr->info = blink::mojom::CommonCredentialInfo::New();
  attestation_response_ptr->attestation_object = Base64ToBytes(kTestSignature);

  base::DictValue attestation_response_json =
      fido_authenticator().ParseAttestationResponse(
          std::move(attestation_response_ptr));
  EXPECT_EQ(attestation_response_json.FindStrByDottedPath(
                "fido_attestation_info.attestation_object"),
            kTestSignature);
}

TEST_F(CreditCardFidoAuthenticatorTest, AuthenticateCard_BadRequestOptions) {
  CreditCard card = CreateServerCard(kTestGUID, kTestNumber);

  fido_authenticator().Authenticate(card, requester().GetWeakPtr(),
                                    base::DictValue());
  EXPECT_FALSE((*requester().did_succeed()));
}

TEST_F(CreditCardFidoAuthenticatorTest,
       AuthenticateCard_UserVerificationFailed) {
  CreditCard card = CreateServerCard(kTestGUID, kTestNumber);

  fido_authenticator().Authenticate(
      card, requester().GetWeakPtr(),
      GetTestRequestOptions(kTestChallenge, kTestRelyingPartyId,
                            kTestCredentialId));

  TestCreditCardFidoAuthenticator::GetAssertion(&fido_authenticator(),
                                                /*did_succeed=*/false);
  EXPECT_FALSE((*requester().did_succeed()));
}

TEST_F(CreditCardFidoAuthenticatorTest,
       AuthenticateCard_PaymentsResponseError) {
  CreditCard card = CreateServerCard(kTestGUID, kTestNumber);

  fido_authenticator().Authenticate(
      card, requester().GetWeakPtr(),
      GetTestRequestOptions(kTestChallenge, kTestRelyingPartyId,
                            kTestCredentialId));
  EXPECT_EQ(fido_authenticator().current_flow(),
            CreditCardFidoAuthenticator::Flow::kAuthenticationFlow);

  // Mock user verification.
  TestCreditCardFidoAuthenticator::GetAssertion(&fido_authenticator(),
                                                /*did_succeed=*/true);
  GetRealPan(payments::PaymentsAutofillClient::PaymentsRpcResult::kNetworkError,
             "");

  EXPECT_FALSE((*requester().did_succeed()));
}

TEST_F(CreditCardFidoAuthenticatorTest,
       AuthenticateCard_PaymentsResponseVcnRetrievalError) {
  CreditCard card = CreateServerCard(kTestGUID, kTestNumber);

  fido_authenticator().Authenticate(
      card, requester().GetWeakPtr(),
      GetTestRequestOptions(kTestChallenge, kTestRelyingPartyId,
                            kTestCredentialId));
  EXPECT_EQ(fido_authenticator().current_flow(),
            CreditCardFidoAuthenticator::Flow::kAuthenticationFlow);

  // Mock user verification.
  TestCreditCardFidoAuthenticator::GetAssertion(&fido_authenticator(),
                                                /*did_succeed=*/true);
  GetRealPan(payments::PaymentsAutofillClient::PaymentsRpcResult::
                 kVcnRetrievalPermanentFailure,
             "", /*is_virtual_card=*/true);

  EXPECT_FALSE((*requester().did_succeed()));
  EXPECT_EQ(requester().failure_type(),
            CreditCardFidoAuthenticator::FidoAuthenticationResponse::
                FailureType::kVirtualCardRetrievalPermanentFailure);
}

TEST_F(CreditCardFidoAuthenticatorTest, AuthenticateCard_Success) {
  CreditCard card = CreateServerCard(kTestGUID, kTestNumber);

  fido_authenticator().Authenticate(
      card, requester().GetWeakPtr(),
      GetTestRequestOptions(kTestChallenge, kTestRelyingPartyId,
                            kTestCredentialId));
  EXPECT_EQ(fido_authenticator().current_flow(),
            CreditCardFidoAuthenticator::Flow::kAuthenticationFlow);

  // Mock user verification and payments response.
  TestCreditCardFidoAuthenticator::GetAssertion(&fido_authenticator(),
                                                /*did_succeed=*/true);
  GetRealPan(payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess,
             kTestNumber);

  EXPECT_TRUE((*requester().did_succeed()));
  EXPECT_EQ(requester().number(), kTestNumber16);
}

// Test that virtual card FIDO authentication ends with a virtual card retrieval
// transient failure if the origin of the primary main frame is opaque, e.g.
// because the document is sandboxed.
TEST_F(CreditCardFidoAuthenticatorTest, AuthenticateVirtualCard_OpaqueOrigin) {
  CreditCard card = CreateServerCard(kTestGUID, kTestNumber);
  card.set_record_type(CreditCard::RecordType::kVirtualCard);
  autofill_client().set_last_committed_primary_main_frame_url(
      GURL("https://merchant.example/"), url::Origin());
  fido_authenticator().Authenticate(
      card, requester().GetWeakPtr(),
      GetTestRequestOptions(kTestChallenge, kTestRelyingPartyId,
                            kTestCredentialId),
      "test_context_token");

  TestCreditCardFidoAuthenticator::GetAssertion(&fido_authenticator(),
                                                /*did_succeed=*/true);

  EXPECT_EQ(fido_authenticator().current_flow(),
            CreditCardFidoAuthenticator::Flow::kNoneFlow);
  ASSERT_TRUE(requester().did_succeed().has_value());
  EXPECT_FALSE(*requester().did_succeed());
  EXPECT_EQ(requester().failure_type(),
            CreditCardFidoAuthenticator::FidoAuthenticationResponse::
                FailureType::kVirtualCardRetrievalTransientFailure);
}

// Test that, with the kill switch disabled, virtual card FIDO authentication
// identifies the merchant by the origin of the URL even if the committed origin
// is opaque.
TEST_F(CreditCardFidoAuthenticatorTest,
       AuthenticateVirtualCard_OpaqueOrigin_KillSwitchDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAutofillUsePrimaryMainFrameOriginForUnmask);
  CreditCard card = CreateServerCard(kTestGUID, kTestNumber);
  card.set_record_type(CreditCard::RecordType::kVirtualCard);
  autofill_client().set_last_committed_primary_main_frame_url(
      GURL("https://merchant.example/"), url::Origin());
  fido_authenticator().Authenticate(
      card, requester().GetWeakPtr(),
      GetTestRequestOptions(kTestChallenge, kTestRelyingPartyId,
                            kTestCredentialId),
      "test_context_token");

  TestCreditCardFidoAuthenticator::GetAssertion(&fido_authenticator(),
                                                /*did_succeed=*/true);

  const payments::UnmaskRequestDetails* request_details =
      GetUnmaskRequestDetails();
  ASSERT_TRUE(request_details);
  EXPECT_EQ(request_details->last_committed_primary_main_frame_origin,
            url::Origin::Create(GURL("https://merchant.example/")));
}

// Test that, with the kill switch disabled, virtual card FIDO authentication on
// a page whose URL has an opaque origin ends with a virtual card retrieval
// transient failure.
TEST_F(CreditCardFidoAuthenticatorTest,
       AuthenticateVirtualCard_OpaqueUrl_KillSwitchDisabled_TransientFailure) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAutofillUsePrimaryMainFrameOriginForUnmask);
  CreditCard card = CreateServerCard(kTestGUID, kTestNumber);
  card.set_record_type(CreditCard::RecordType::kVirtualCard);
  autofill_client().set_last_committed_primary_main_frame_url(
      GURL("about:blank"));
  fido_authenticator().Authenticate(
      card, requester().GetWeakPtr(),
      GetTestRequestOptions(kTestChallenge, kTestRelyingPartyId,
                            kTestCredentialId),
      "test_context_token");

  TestCreditCardFidoAuthenticator::GetAssertion(&fido_authenticator(),
                                                /*did_succeed=*/true);

  EXPECT_EQ(fido_authenticator().current_flow(),
            CreditCardFidoAuthenticator::Flow::kNoneFlow);
  ASSERT_TRUE(requester().did_succeed().has_value());
  EXPECT_FALSE(*requester().did_succeed());
  EXPECT_EQ(requester().failure_type(),
            CreditCardFidoAuthenticator::FidoAuthenticationResponse::
                FailureType::kVirtualCardRetrievalTransientFailure);
}

TEST_F(CreditCardFidoAuthenticatorTest,
       EnrollAndAuthenticateWithCreationOptions_BadCreationOptions) {
  CreditCard card = CreateServerCard(kTestGUID, kTestNumber);

  fido_authenticator().EnrollAndAuthenticateWithCreationOptions(
      card, requester().GetWeakPtr(),
      GetTestCreationOptions(/*challenge=*/"", kTestRelyingPartyId));

  EXPECT_EQ(fido_authenticator().current_flow(),
            CreditCardFidoAuthenticator::Flow::kNoneFlow);
  ASSERT_TRUE(requester().did_succeed().has_value());
  EXPECT_FALSE(*requester().did_succeed());
}

// Ensures the requester is told when the WebAuthn prompt that creates the
// credential fails, and that the failure is not treated like a failed opt-in.
TEST_F(CreditCardFidoAuthenticatorTest,
       EnrollAndAuthenticateWithCreationOptions_UserVerificationFailed) {
  CreditCard card = CreateServerCard(kTestGUID, kTestNumber);

  fido_authenticator().EnrollAndAuthenticateWithCreationOptions(
      card, requester().GetWeakPtr(),
      GetTestCreationOptions(kTestChallenge, kTestRelyingPartyId));
  EXPECT_EQ(fido_authenticator().current_flow(),
            CreditCardFidoAuthenticator::Flow::kEnrollmentDuringUnmaskFlow);

  TestCreditCardFidoAuthenticator::MakeCredential(&fido_authenticator(),
                                                  /*did_succeed=*/false);

  EXPECT_EQ(fido_authenticator().current_flow(),
            CreditCardFidoAuthenticator::Flow::kNoneFlow);
  ASSERT_TRUE(requester().did_succeed().has_value());
  EXPECT_FALSE(*requester().did_succeed());
  EXPECT_FALSE(fido_authenticator().IsUserOptedIn());
  EXPECT_EQ(fido_authenticator()
                .GetOrCreateFidoAuthenticationStrikeDatabase()
                ->GetStrikes(),
            0);
}

// Ensures the attestation of the new credential is sent with the request that
// unmasks the card, and that the device is not considered enrolled if the
// server declines that request.
TEST_F(CreditCardFidoAuthenticatorTest,
       EnrollAndAuthenticateWithCreationOptions_PaymentsResponseError) {
  CreditCard card = CreateServerCard(kTestGUID, kTestNumber);

  fido_authenticator().EnrollAndAuthenticateWithCreationOptions(
      card, requester().GetWeakPtr(),
      GetTestCreationOptions(kTestChallenge, kTestRelyingPartyId));
  TestCreditCardFidoAuthenticator::MakeCredential(&fido_authenticator(),
                                                  /*did_succeed=*/true);

  const payments::UnmaskRequestDetails* request = GetUnmaskRequestDetails();
  ASSERT_TRUE(request);
  ASSERT_TRUE(request->fido_authenticator_response.has_value());
  EXPECT_TRUE(
      request->fido_authenticator_response->contains("fido_attestation_info"));
  EXPECT_FALSE(request->fido_assertion_info.has_value());

  GetRealPan(
      payments::PaymentsAutofillClient::PaymentsRpcResult::kPermanentFailure,
      "");

  EXPECT_EQ(fido_authenticator().current_flow(),
            CreditCardFidoAuthenticator::Flow::kNoneFlow);
  ASSERT_TRUE(requester().did_succeed().has_value());
  EXPECT_FALSE(*requester().did_succeed());
  EXPECT_EQ(requester().failure_type(),
            CreditCardFidoAuthenticator::FidoAuthenticationResponse::
                FailureType::kVerificationDeclined);
  EXPECT_FALSE(fido_authenticator().IsUserOptedIn());
}

// Ensures a successful enrollment during unmask returns the card and records
// that the user is now opted in to FIDO authentication.
TEST_F(CreditCardFidoAuthenticatorTest,
       EnrollAndAuthenticateWithCreationOptions_Success) {
  CreditCard card = CreateServerCard(kTestGUID, kTestNumber);
  ASSERT_FALSE(fido_authenticator().IsUserOptedIn());

  fido_authenticator().EnrollAndAuthenticateWithCreationOptions(
      card, requester().GetWeakPtr(),
      GetTestCreationOptions(kTestChallenge, kTestRelyingPartyId));
  TestCreditCardFidoAuthenticator::MakeCredential(&fido_authenticator(),
                                                  /*did_succeed=*/true);
  GetRealPan(payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess,
             kTestNumber);

  EXPECT_EQ(fido_authenticator().current_flow(),
            CreditCardFidoAuthenticator::Flow::kNoneFlow);
  ASSERT_TRUE(requester().did_succeed().has_value());
  EXPECT_TRUE(*requester().did_succeed());
  EXPECT_EQ(requester().number(), kTestNumber16);
  EXPECT_TRUE(fido_authenticator().IsUserOptedIn());
}

#if !BUILDFLAG(IS_ANDROID)
// On desktop, creating a credential for an opt-in requires that the WebAuthn
// offer dialog is still showing. The enrollment during unmask flow has no such
// dialog and must not depend on one.
TEST_F(CreditCardFidoAuthenticatorTest,
       EnrollAndAuthenticateWithCreationOptions_NoWebauthnDialogRequired) {
  CreditCard card = CreateServerCard(kTestGUID, kTestNumber);
  payments_autofill_client().set_is_webauthn_dialog_showing(false);

  fido_authenticator().EnrollAndAuthenticateWithCreationOptions(
      card, requester().GetWeakPtr(),
      GetTestCreationOptions(kTestChallenge, kTestRelyingPartyId));

  // The credential is being created, and the requester waits for the result.
  EXPECT_TRUE(MakeCredentialCalled());
  EXPECT_EQ(fido_authenticator().current_flow(),
            CreditCardFidoAuthenticator::Flow::kEnrollmentDuringUnmaskFlow);
  EXPECT_FALSE(requester().did_succeed().has_value());
}

// Ensures a credential is still not created for an opt-in whose WebAuthn offer
// dialog was closed in the meantime.
TEST_F(CreditCardFidoAuthenticatorTest, Register_WebauthnOfferDialogClosed) {
  payments_autofill_client().set_is_webauthn_dialog_showing(false);

  fido_authenticator().Register(
      kTestAuthToken,
      GetTestCreationOptions(kTestChallenge, kTestRelyingPartyId));

  EXPECT_FALSE(MakeCredentialCalled());
  EXPECT_EQ(fido_authenticator().current_flow(),
            CreditCardFidoAuthenticator::Flow::kNoneFlow);
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(CreditCardFidoAuthenticatorTest,
       EnrollAndAuthenticateWithRequestOptions_BadRequestOptions) {
  CreditCard card = CreateServerCard(kTestGUID, kTestNumber);

  fido_authenticator().EnrollAndAuthenticateWithRequestOptions(
      card, requester().GetWeakPtr(), base::DictValue());

  EXPECT_EQ(fido_authenticator().current_flow(),
            CreditCardFidoAuthenticator::Flow::kNoneFlow);
  ASSERT_TRUE(requester().did_succeed().has_value());
  EXPECT_FALSE(*requester().did_succeed());
}

TEST_F(CreditCardFidoAuthenticatorTest,
       EnrollAndAuthenticateWithRequestOptions_UserVerificationFailed) {
  CreditCard card = CreateServerCard(kTestGUID, kTestNumber);

  fido_authenticator().EnrollAndAuthenticateWithRequestOptions(
      card, requester().GetWeakPtr(),
      GetTestRequestOptions(kTestChallenge, kTestRelyingPartyId,
                            kTestCredentialId));
  EXPECT_EQ(fido_authenticator().current_flow(),
            CreditCardFidoAuthenticator::Flow::kEnrollmentDuringUnmaskFlow);

  TestCreditCardFidoAuthenticator::GetAssertion(&fido_authenticator(),
                                                /*did_succeed=*/false);

  EXPECT_EQ(fido_authenticator().current_flow(),
            CreditCardFidoAuthenticator::Flow::kNoneFlow);
  ASSERT_TRUE(requester().did_succeed().has_value());
  EXPECT_FALSE(*requester().did_succeed());
  EXPECT_FALSE(fido_authenticator().IsUserOptedIn());
}

// Ensures that an assertion signed with an existing credential enrolls the
// device as well: it is sent as the FIDO authenticator response of the request
// that unmasks the card rather than as a plain FIDO assertion, which would
// only authenticate.
TEST_F(CreditCardFidoAuthenticatorTest,
       EnrollAndAuthenticateWithRequestOptions_Success) {
  CreditCard card = CreateServerCard(kTestGUID, kTestNumber);
  ASSERT_FALSE(fido_authenticator().IsUserOptedIn());

  fido_authenticator().EnrollAndAuthenticateWithRequestOptions(
      card, requester().GetWeakPtr(),
      GetTestRequestOptions(kTestChallenge, kTestRelyingPartyId,
                            kTestCredentialId));
  TestCreditCardFidoAuthenticator::GetAssertion(&fido_authenticator(),
                                                /*did_succeed=*/true);

  const payments::UnmaskRequestDetails* request = GetUnmaskRequestDetails();
  ASSERT_TRUE(request);
  ASSERT_TRUE(request->fido_authenticator_response.has_value());
  EXPECT_TRUE(
      request->fido_authenticator_response->contains("fido_assertion_info"));
  EXPECT_FALSE(request->fido_assertion_info.has_value());

  GetRealPan(payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess,
             kTestNumber);

  EXPECT_EQ(fido_authenticator().current_flow(),
            CreditCardFidoAuthenticator::Flow::kNoneFlow);
  ASSERT_TRUE(requester().did_succeed().has_value());
  EXPECT_TRUE(*requester().did_succeed());
  EXPECT_EQ(requester().number(), kTestNumber16);
  EXPECT_TRUE(fido_authenticator().IsUserOptedIn());
}

// Ensures the result of the WebAuthn prompt that creates the credential of an
// enrollment during unmask is logged for that flow.
TEST_F(CreditCardFidoAuthenticatorTest,
       EnrollAndAuthenticateWithCreationOptions_LogsWebauthnResult) {
  base::HistogramTester histogram_tester;
  CreditCard card = CreateServerCard(kTestGUID, kTestNumber);
  fido_authenticator().EnrollAndAuthenticateWithCreationOptions(
      card, requester().GetWeakPtr(),
      GetTestCreationOptions(kTestChallenge, kTestRelyingPartyId));

  TestCreditCardFidoAuthenticator::MakeCredential(&fido_authenticator(),
                                                  /*did_succeed=*/true);

  histogram_tester.ExpectUniqueSample(
      "Autofill.BetterAuth.WebauthnResult.EnrollmentDuringUnmask",
      autofill_metrics::WebauthnResultMetric::kSuccess, 1);
}

// Ensures the result of the WebAuthn prompt of an enrollment during unmask
// that signs with an existing credential is logged for that flow, and not as
// the result of an authentication.
TEST_F(CreditCardFidoAuthenticatorTest,
       EnrollAndAuthenticateWithRequestOptions_LogsWebauthnResult) {
  base::HistogramTester histogram_tester;
  CreditCard card = CreateServerCard(kTestGUID, kTestNumber);
  fido_authenticator().EnrollAndAuthenticateWithRequestOptions(
      card, requester().GetWeakPtr(),
      GetTestRequestOptions(kTestChallenge, kTestRelyingPartyId,
                            kTestCredentialId));

  TestCreditCardFidoAuthenticator::GetAssertion(&fido_authenticator(),
                                                /*did_succeed=*/false);

  histogram_tester.ExpectUniqueSample(
      "Autofill.BetterAuth.WebauthnResult.EnrollmentDuringUnmask",
      autofill_metrics::WebauthnResultMetric::kNotAllowedError, 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.BetterAuth.WebauthnResult.ImmediateAuthentication", 0);
}

using FidoFailureType =
    CreditCardFidoAuthenticator::FidoAuthenticationResponse::FailureType;

// A WebAuthn error, and the failure that the requester of an authentication is
// expected to be told when the WebAuthn prompt ends with that error.
using WebauthnErrorTestCase =
    std::tuple<blink::mojom::AuthenticatorStatus, FidoFailureType>;

class CreditCardFidoAuthenticatorWebauthnErrorTest
    : public CreditCardFidoAuthenticatorTest,
      public testing::WithParamInterface<WebauthnErrorTestCase> {
 protected:
  blink::mojom::AuthenticatorStatus status() const {
    return std::get<0>(GetParam());
  }
  FidoFailureType expected_failure_type() const {
    return std::get<1>(GetParam());
  }
};

INSTANTIATE_TEST_SUITE_P(
    All,
    CreditCardFidoAuthenticatorWebauthnErrorTest,
    testing::Values(
        // Treated as a cancellation: most often the user cancelled the prompt
        // or did not pass the user verification, though the authenticator may
        // also not have the credential.
        WebauthnErrorTestCase(
            blink::mojom::AuthenticatorStatus::NOT_ALLOWED_ERROR,
            FidoFailureType::kUnknown),
        // The browser did not let the authenticator handle the request.
        WebauthnErrorTestCase(blink::mojom::AuthenticatorStatus::ABORT_ERROR,
                              FidoFailureType::kUnknown),
        WebauthnErrorTestCase(
            blink::mojom::AuthenticatorStatus::PENDING_REQUEST,
            FidoFailureType::kUnknown),
        WebauthnErrorTestCase(blink::mojom::AuthenticatorStatus::NOT_FOCUSED,
                              FidoFailureType::kUnknown),
        // The authenticator could not handle the request.
        WebauthnErrorTestCase(
            blink::mojom::AuthenticatorStatus::UNKNOWN_ERROR,
            FidoFailureType::kUnrecoverableAuthenticatorError),
        WebauthnErrorTestCase(
            blink::mojom::AuthenticatorStatus::CREDENTIAL_EXCLUDED,
            FidoFailureType::kUnrecoverableAuthenticatorError),
        WebauthnErrorTestCase(
            blink::mojom::AuthenticatorStatus::USER_VERIFICATION_UNSUPPORTED,
            FidoFailureType::kUnrecoverableAuthenticatorError),
        WebauthnErrorTestCase(
            blink::mojom::AuthenticatorStatus::NOT_IMPLEMENTED,
            FidoFailureType::kUnrecoverableAuthenticatorError)));

// Ensures the requester of an authentication is told how its WebAuthn prompt
// failed: like a cancellation, or in a way that trying again cannot fix.
TEST_P(CreditCardFidoAuthenticatorWebauthnErrorTest, AuthenticateCard) {
  CreditCard card = CreateServerCard(kTestGUID, kTestNumber);
  fido_authenticator().Authenticate(
      card, requester().GetWeakPtr(),
      GetTestRequestOptions(kTestChallenge, kTestRelyingPartyId,
                            kTestCredentialId));

  FailGetAssertion(status());

  ASSERT_TRUE(requester().did_succeed().has_value());
  EXPECT_FALSE(*requester().did_succeed());
  EXPECT_EQ(requester().failure_type(), expected_failure_type());
}

// Ensures the same holds for the WebAuthn prompt that creates the credential
// of an enrollment during unmask.
TEST_P(CreditCardFidoAuthenticatorWebauthnErrorTest,
       EnrollAndAuthenticateWithCreationOptions) {
  CreditCard card = CreateServerCard(kTestGUID, kTestNumber);
  fido_authenticator().EnrollAndAuthenticateWithCreationOptions(
      card, requester().GetWeakPtr(),
      GetTestCreationOptions(kTestChallenge, kTestRelyingPartyId));

  FailMakeCredential(status());

  ASSERT_TRUE(requester().did_succeed().has_value());
  EXPECT_FALSE(*requester().did_succeed());
  EXPECT_EQ(requester().failure_type(), expected_failure_type());
}

// Ensures the same holds for the WebAuthn prompt of an enrollment during
// unmask that signs with an existing credential.
TEST_P(CreditCardFidoAuthenticatorWebauthnErrorTest,
       EnrollAndAuthenticateWithRequestOptions) {
  CreditCard card = CreateServerCard(kTestGUID, kTestNumber);
  fido_authenticator().EnrollAndAuthenticateWithRequestOptions(
      card, requester().GetWeakPtr(),
      GetTestRequestOptions(kTestChallenge, kTestRelyingPartyId,
                            kTestCredentialId));

  FailGetAssertion(status());

  ASSERT_TRUE(requester().did_succeed().has_value());
  EXPECT_FALSE(*requester().did_succeed());
  EXPECT_EQ(requester().failure_type(), expected_failure_type());
}

TEST_F(CreditCardFidoAuthenticatorTest, OptIn_PaymentsResponseError) {
  base::HistogramTester histogram_tester;
  std::string histogram_name =
      "Autofill.BetterAuth.OptInCalled.FromCheckoutFlow";

  EXPECT_FALSE(fido_authenticator().IsUserOptedIn());

  fido_authenticator().Register(kTestAuthToken);
  EXPECT_EQ(fido_authenticator().current_flow(),
            CreditCardFidoAuthenticator::Flow::kOptInFetchChallengeFlow);

  // Mock payments response.
  OptChange(payments::PaymentsAutofillClient::PaymentsRpcResult::kNetworkError,
            /*user_is_opted_in=*/false);
  EXPECT_FALSE(fido_authenticator().IsUserOptedIn());
  histogram_tester.ExpectUniqueSample(
      histogram_name,
      autofill_metrics::WebauthnOptInParameters::kFetchingChallenge, 1);
}

TEST_F(CreditCardFidoAuthenticatorTest, OptIn_Success) {
  base::HistogramTester histogram_tester;
  std::string histogram_name =
      "Autofill.BetterAuth.OptInCalled.FromCheckoutFlow";

  EXPECT_FALSE(fido_authenticator().IsUserOptedIn());

  fido_authenticator().Register(kTestAuthToken);
  EXPECT_EQ(fido_authenticator().current_flow(),
            CreditCardFidoAuthenticator::Flow::kOptInFetchChallengeFlow);

  // Mock payments response.
  OptChange(payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess,
            /*user_is_opted_in=*/true);
  EXPECT_TRUE(fido_authenticator().IsUserOptedIn());
  histogram_tester.ExpectUniqueSample(
      histogram_name,
      autofill_metrics::WebauthnOptInParameters::kFetchingChallenge, 1);
}

TEST_F(CreditCardFidoAuthenticatorTest, Register_BadCreationOptions) {
  EXPECT_FALSE(fido_authenticator().IsUserOptedIn());

  fido_authenticator().Register(
      kTestAuthToken,
      GetTestCreationOptions(/*challenge=*/"", kTestRelyingPartyId));

  EXPECT_FALSE(fido_authenticator().IsUserOptedIn());
}

TEST_F(CreditCardFidoAuthenticatorTest, Register_UserResponseFailure) {
  EXPECT_FALSE(fido_authenticator().IsUserOptedIn());

  fido_authenticator().Register(
      kTestAuthToken,
      GetTestCreationOptions(kTestChallenge, kTestRelyingPartyId));
  EXPECT_EQ(fido_authenticator().current_flow(),
            CreditCardFidoAuthenticator::Flow::kOptInWithChallengeFlow);

  // Mock user response and payments response.
  TestCreditCardFidoAuthenticator::MakeCredential(&fido_authenticator(),
                                                  /*did_succeed=*/false);
  EXPECT_FALSE(fido_authenticator().IsUserOptedIn());
}

TEST_F(CreditCardFidoAuthenticatorTest, Register_Success) {
  base::HistogramTester histogram_tester;
  std::string histogram_name =
      "Autofill.BetterAuth.OptInCalled.FromCheckoutFlow";

  EXPECT_FALSE(fido_authenticator().IsUserOptedIn());

  fido_authenticator().Register(
      kTestAuthToken,
      GetTestCreationOptions(kTestChallenge, kTestRelyingPartyId));
  EXPECT_EQ(fido_authenticator().current_flow(),
            CreditCardFidoAuthenticator::Flow::kOptInWithChallengeFlow);

  // Mock user response and payments response.
  TestCreditCardFidoAuthenticator::MakeCredential(&fido_authenticator(),
                                                  /*did_succeed=*/true);
  OptChange(payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess,
            /*user_is_opted_in=*/true);
  EXPECT_TRUE(fido_authenticator().IsUserOptedIn());

  histogram_tester.ExpectUniqueSample(
      histogram_name,
      autofill_metrics::WebauthnOptInParameters::kWithCreationChallenge, 1);
}

TEST_F(CreditCardFidoAuthenticatorTest,
       Register_EnrollAttemptReturnsCreationOptions) {
  base::HistogramTester histogram_tester;
  std::string histogram_name =
      "Autofill.BetterAuth.OptInCalled.FromCheckoutFlow";

  EXPECT_FALSE(fido_authenticator().IsUserOptedIn());

  fido_authenticator().Register(kTestAuthToken);
  EXPECT_EQ(fido_authenticator().current_flow(),
            CreditCardFidoAuthenticator::Flow::kOptInFetchChallengeFlow);

  // Mock payments response with challenge to invoke enrollment flow.
  OptChange(payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess,
            /*user_is_opted_in=*/false, /*include_creation_options=*/true);
  EXPECT_EQ(fido_authenticator().current_flow(),
            CreditCardFidoAuthenticator::Flow::kOptInWithChallengeFlow);
  EXPECT_FALSE(fido_authenticator().IsUserOptedIn());

  // Mock user response and second payments response.
  TestCreditCardFidoAuthenticator::MakeCredential(&fido_authenticator(),
                                                  /*did_succeed=*/true);
  OptChange(payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess,
            /*user_is_opted_in=*/true);
  EXPECT_TRUE(fido_authenticator().IsUserOptedIn());

  histogram_tester.ExpectTotalCount(histogram_name, 2);
  histogram_tester.ExpectBucketCount(
      histogram_name,
      autofill_metrics::WebauthnOptInParameters::kFetchingChallenge, 1);
  histogram_tester.ExpectBucketCount(
      histogram_name,
      autofill_metrics::WebauthnOptInParameters::kWithCreationChallenge, 1);
}

#if !BUILDFLAG(IS_ANDROID)
// This test is not applicable for Android (we won't opt-in with Register).
TEST_F(CreditCardFidoAuthenticatorTest,
       Register_OptInAttemptReturnsRequestOptions) {
  EXPECT_FALSE(fido_authenticator().IsUserOptedIn());

  fido_authenticator().Register(kTestAuthToken);
  EXPECT_EQ(fido_authenticator().current_flow(),
            CreditCardFidoAuthenticator::Flow::kOptInFetchChallengeFlow);

  // Mock payments response with challenge to invoke opt-in flow.
  OptChange(payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess,
            /*user_is_opted_in=*/false, /*include_creation_options=*/false,
            /*include_request_options=*/true);
  EXPECT_EQ(fido_authenticator().current_flow(),
            CreditCardFidoAuthenticator::Flow::kOptInWithChallengeFlow);
  EXPECT_FALSE(fido_authenticator().IsUserOptedIn());

  // Mock user response and second payments response.
  TestCreditCardFidoAuthenticator::GetAssertion(&fido_authenticator(),
                                                /*did_succeed=*/true);
  OptChange(payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess,
            /*user_is_opted_in=*/true);
  EXPECT_TRUE(fido_authenticator().IsUserOptedIn());
}
#endif

TEST_F(CreditCardFidoAuthenticatorTest, Register_NewCardAuthorization) {
  SetUserOptInPreference(true);
  EXPECT_TRUE(fido_authenticator().IsUserOptedIn());

  fido_authenticator().Authorize(
      requester().GetWeakPtr(), kTestAuthToken,
      GetTestRequestOptions(kTestChallenge, kTestRelyingPartyId,
                            kTestCredentialId));
  EXPECT_EQ(fido_authenticator().current_flow(),
            CreditCardFidoAuthenticator::Flow::kFollowupAfterCvcAuthFlow);

  // Mock user response and second payments response.
  TestCreditCardFidoAuthenticator::GetAssertion(&fido_authenticator(),
                                                /*did_succeed=*/true);
  OptChange(payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess,
            /*user_is_opted_in=*/true);
  EXPECT_TRUE(fido_authenticator().IsUserOptedIn());
}

// Test that if FIDO enrollment is offered, the enrollment histogram logs to the
// enrollment offered bucket.
TEST_F(CreditCardFidoAuthenticatorTest,
       Register_EnrollmentOfferedHistogramBucketLogs) {
  base::HistogramTester histogram_tester;

  SetUserOptInPreference(true);

  fido_authenticator().Authorize(
      requester().GetWeakPtr(), kTestAuthToken,
      GetTestRequestOptions(kTestChallenge, kTestRelyingPartyId,
                            kTestCredentialId));

  histogram_tester.ExpectUniqueSample(kEnrollmentOfferedHistogramName,
                                      /*sample=*/true,
                                      /*expected_bucket_count=*/1);
}

// Test that if FIDO enrollment is not offered, the enrollment histogram logs
// to the enrollment not offered bucket.
TEST_F(CreditCardFidoAuthenticatorTest,
       Register_EnrollmentNotOfferedHistogramBucketLogs) {
  base::HistogramTester histogram_tester;

  SetUserOptInPreference(true);

  fido_authenticator().Authorize(requester().GetWeakPtr(), kTestAuthToken,
                                 base::DictValue());

  histogram_tester.ExpectUniqueSample(kEnrollmentOfferedHistogramName,
                                      /*sample=*/false,
                                      /*expected_bucket_count=*/1);
}

TEST_F(CreditCardFidoAuthenticatorTest, OptOut_Success) {
  SetUserOptInPreference(true);

  EXPECT_TRUE(fido_authenticator().IsUserOptedIn());

  fido_authenticator().OptOut();
  EXPECT_EQ(fido_authenticator().current_flow(),
            CreditCardFidoAuthenticator::Flow::kOptOutFlow);

  // Mock payments response.
  OptChange(payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess,
            /*user_is_opted_in=*/false);
  EXPECT_FALSE(fido_authenticator().IsUserOptedIn());
}

// Ensures the server is asked to stop mandating FIDO authentication for this
// device with a request of its own, which carries no WebAuthn response.
TEST_F(CreditCardFidoAuthenticatorTest,
       ForceDisableMandatoryReauth_SendsRequest) {
  fido_authenticator().ForceDisableMandatoryReauth();

  const std::optional<payments::OptChangeRequestDetails>& request =
      payments_network_interface().opt_change_request();
  ASSERT_TRUE(request.has_value());
  EXPECT_EQ(
      request->reason,
      payments::OptChangeRequestDetails::Reason::kForceDisableMandatoryReauth);
  EXPECT_FALSE(request->fido_authenticator_response.has_value());
  EXPECT_TRUE(request->card_authorization_token.empty());
  EXPECT_EQ(fido_authenticator().current_flow(),
            CreditCardFidoAuthenticator::Flow::kNoneFlow);
}

// Ensures the user is no longer considered opted in once the server confirmed
// that it stopped mandating FIDO authentication for this device.
TEST_F(CreditCardFidoAuthenticatorTest, ForceDisableMandatoryReauth_Success) {
  SetUserOptInPreference(true);
  fido_authenticator().ForceDisableMandatoryReauth();

  payments::OptChangeResponseDetails response;
  response.user_is_opted_in = false;
  payments_network_interface().RespondToOptChange(
      payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess, response);

  EXPECT_FALSE(fido_authenticator().IsUserOptedIn());
}

// Ensures the user stays opted in if the request failed, as the server then
// keeps mandating FIDO authentication for this device.
TEST_F(CreditCardFidoAuthenticatorTest,
       ForceDisableMandatoryReauth_PaymentsResponseError) {
  SetUserOptInPreference(true);
  fido_authenticator().ForceDisableMandatoryReauth();

  payments_network_interface().RespondToOptChange(
      payments::PaymentsAutofillClient::PaymentsRpcResult::kNetworkError,
      payments::OptChangeResponseDetails());

  EXPECT_TRUE(fido_authenticator().IsUserOptedIn());
}

// Ensures the response is handled when another flow has started by the time it
// arrives, and that it leaves that flow alone.
TEST_F(CreditCardFidoAuthenticatorTest,
       ForceDisableMandatoryReauth_ResponseDuringAnotherFlow) {
  SetUserOptInPreference(true);
  fido_authenticator().ForceDisableMandatoryReauth();
  CreditCard card = CreateServerCard(kTestGUID, kTestNumber);
  fido_authenticator().Authenticate(
      card, requester().GetWeakPtr(),
      GetTestRequestOptions(kTestChallenge, kTestRelyingPartyId,
                            kTestCredentialId));

  payments::OptChangeResponseDetails response;
  response.user_is_opted_in = false;
  payments_network_interface().RespondToOptChange(
      payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess, response);

  EXPECT_FALSE(fido_authenticator().IsUserOptedIn());
  EXPECT_EQ(fido_authenticator().current_flow(),
            CreditCardFidoAuthenticator::Flow::kAuthenticationFlow);
  EXPECT_FALSE(requester().did_succeed().has_value());
}

}  // namespace autofill
