// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/payments/credit_card_risk_based_authenticator.h"

#include <memory>

#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "components/autofill/core/browser/data_manager/test_personal_data_manager.h"
#include "components/autofill/core/browser/data_model/payments/credit_card.h"
#include "components/autofill/core/browser/foundations/test_autofill_client.h"
#include "components/autofill/core/browser/metrics/payments/card_unmask_authentication_metrics.h"
#include "components/autofill/core/browser/payments/payments_autofill_client.h"
#include "components/autofill/core/browser/payments/test_authentication_requester.h"
#include "components/autofill/core/browser/payments/test_payments_network_interface.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/sync/test/test_sync_service.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace autofill {

namespace {
constexpr std::string_view kTestNumber = "4234567890123456";
// Base64 encoding of "This is a test challenge".
constexpr std::string_view kTestChallenge = "VGhpcyBpcyBhIHRlc3QgY2hhbGxlbmdl";
// Base64 encoding of "This is a test Credential ID".
constexpr std::string_view kCredentialId =
    "VGhpcyBpcyBhIHRlc3QgQ3JlZGVudGlhbCBJRC4=";
constexpr std::string_view kGooglePaymentsRpid = "google.com";

class CreditCardRiskBasedAuthenticatorTest : public testing::Test {
 public:
  CreditCardRiskBasedAuthenticatorTest() = default;
  ~CreditCardRiskBasedAuthenticatorTest() override = default;

  void SetUp() override {
    requester_ = std::make_unique<TestAuthenticationRequester>();
    personal_data().SetSyncServiceForTest(&sync_service_);
    autofill_client_.GetPaymentsAutofillClient()
        ->set_payments_network_interface(
            std::make_unique<payments::TestPaymentsNetworkInterface>(
                autofill_client_.GetURLLoaderFactory(),
                autofill_client_.GetIdentityManager(),
                &autofill_client_.GetPersonalDataManager()));
    authenticator_ =
        std::make_unique<CreditCardRiskBasedAuthenticator>(&autofill_client_);
    card_ = test::GetMaskedServerCard();
  }

  base::DictValue GetTestRequestOptions() {
    base::DictValue request_options;
    request_options.Set("challenge", base::Value(kTestChallenge));
    request_options.Set("relying_party_id", base::Value(kGooglePaymentsRpid));

    base::DictValue key_info;
    key_info.Set("credential_id", base::Value(kCredentialId));
    request_options.Set("key_info", base::Value(base::Value::Type::LIST));
    request_options.FindList("key_info")->Append(std::move(key_info));
    return request_options;
  }

 protected:
  payments::TestPaymentsNetworkInterface* payments_network_interface() {
    return static_cast<payments::TestPaymentsNetworkInterface*>(
        autofill_client_.GetPaymentsAutofillClient()
            ->GetPaymentsNetworkInterface());
  }

  TestPersonalDataManager& personal_data() {
    return autofill_client_.GetPersonalDataManager();
  }

  TestAutofillClient* autofill_client() { return &autofill_client_; }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  std::unique_ptr<TestAuthenticationRequester> requester_;
  syncer::TestSyncService sync_service_;
  TestAutofillClient autofill_client_;
  std::unique_ptr<CreditCardRiskBasedAuthenticator> authenticator_;
  CreditCard card_;
};

// Ensure the UnmaskRequestDetails is populated with the correct contents when
// we initiate a risk based authentication flow.
TEST_F(CreditCardRiskBasedAuthenticatorTest, UnmaskRequestSetCorrectly) {
  authenticator_->Authenticate(card_, requester_->GetWeakPtr());

  EXPECT_TRUE(
      payments_network_interface()->unmask_request()->context_token.empty());
  EXPECT_FALSE(
      payments_network_interface()->unmask_request()->risk_data.empty());
}

// Ensures that ServerCard authentication attempts are logged correctly.
TEST_F(CreditCardRiskBasedAuthenticatorTest,
       AuthServerCardAttemptLoggedCorrectly) {
  base::HistogramTester histogram_tester;
  authenticator_->Authenticate(card_, requester_->GetWeakPtr());

  histogram_tester.ExpectUniqueSample(
      "Autofill.RiskBasedAuth.ServerCard.Attempt", true, 1);
}

// Ensures the ServerCard authentication latency is logged correctly.
TEST_F(CreditCardRiskBasedAuthenticatorTest,
       AuthServerCardLatencyLoggedCorrectly) {
  base::HistogramTester histogram_tester;
  authenticator_->Authenticate(card_, requester_->GetWeakPtr());

  // Mock server response with valid masked server card information.
  payments::UnmaskResponseDetails response;
  response.card_type =
      payments::PaymentsAutofillClient::PaymentsRpcCardType::kServerCard;
  response.real_pan = kTestNumber;

  task_environment_.FastForwardBy(base::Minutes(1));
  authenticator_->OnUnmaskResponseReceivedForTesting(
      payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess, response);

  histogram_tester.ExpectTimeBucketCount(
      "Autofill.RiskBasedAuth.ServerCard.Latency", base::Minutes(1), 1);
}

// Test that risk-based authentication returns the full PAN upon success.
TEST_F(CreditCardRiskBasedAuthenticatorTest, AuthenticateServerCardSuccess) {
  base::HistogramTester histogram_tester;
  authenticator_->Authenticate(card_, requester_->GetWeakPtr());

  // Mock server response with valid masked server card information.
  payments::UnmaskResponseDetails response;
  response.card_type =
      payments::PaymentsAutofillClient::PaymentsRpcCardType::kServerCard;
  response.real_pan = kTestNumber;

  authenticator_->OnUnmaskResponseReceivedForTesting(
      payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess, response);
  EXPECT_EQ(requester_->risk_based_authentication_response().result,
            CreditCardRiskBasedAuthenticator::RiskBasedAuthenticationResponse::
                Result::kNoAuthenticationRequired);
  EXPECT_EQ(
      kTestNumber,
      base::UTF16ToUTF8(
          requester_->risk_based_authentication_response().card->number()));

  // Expect the metrics are logged correctly.
  histogram_tester.ExpectUniqueSample(
      "Autofill.RiskBasedAuth.ServerCard.Result",
      autofill_metrics::RiskBasedAuthEvent::kNoAuthenticationRequired, 1);
}

// Test that risk-based authentication doesn't return the full PAN when the
// server call fails.
TEST_F(CreditCardRiskBasedAuthenticatorTest, AuthenticateServerCardFailure) {
  base::HistogramTester histogram_tester;
  authenticator_->Authenticate(card_, requester_->GetWeakPtr());

  // Payment server response when unmask request fails is empty.
  payments::UnmaskResponseDetails response;

  authenticator_->OnUnmaskResponseReceivedForTesting(
      payments::PaymentsAutofillClient::PaymentsRpcResult::kPermanentFailure,
      response);
  EXPECT_EQ(requester_->risk_based_authentication_response().result,
            CreditCardRiskBasedAuthenticator::RiskBasedAuthenticationResponse::
                Result::kError);

  // Expect the metrics are logged correctly.
  histogram_tester.ExpectUniqueSample(
      "Autofill.RiskBasedAuth.ServerCard.Result",
      autofill_metrics::RiskBasedAuthEvent::kUnexpectedError, 1);
}

// Test that the requester receives `kAuthenticationCancelled` response when the
// risk-based authentication was cancelled.
TEST_F(CreditCardRiskBasedAuthenticatorTest, AuthenticateServerCardCancelled) {
  base::HistogramTester histogram_tester;
  authenticator_->Authenticate(card_, requester_->GetWeakPtr());

  authenticator_->OnUnmaskCancelled();
  EXPECT_EQ(requester_->risk_based_authentication_response().result,
            CreditCardRiskBasedAuthenticator::RiskBasedAuthenticationResponse::
                Result::kAuthenticationCancelled);

  // Expect the metrics are logged correctly.
  histogram_tester.ExpectUniqueSample(
      "Autofill.RiskBasedAuth.ServerCard.Result",
      autofill_metrics::RiskBasedAuthEvent::kAuthenticationCancelled, 1);
}

// Test that risk-based authentication determines authentication is required
// when the server call succeeds and the PAN is not returned.
TEST_F(CreditCardRiskBasedAuthenticatorTest,
       AuthenticateServerCardSuccess_PanNotReturned) {
  base::HistogramTester histogram_tester;
  authenticator_->Authenticate(card_, requester_->GetWeakPtr());

  // Mock server response with context token.
  payments::UnmaskResponseDetails response;
  response.context_token = "fake_context_token";

  authenticator_->OnUnmaskResponseReceivedForTesting(
      payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess, response);
  EXPECT_EQ(requester_->risk_based_authentication_response().result,
            CreditCardRiskBasedAuthenticator::RiskBasedAuthenticationResponse::
                Result::kAuthenticationRequired);
  EXPECT_FALSE(
      requester_->risk_based_authentication_response().card.has_value());

  // Expect the metrics are logged correctly.
  histogram_tester.ExpectUniqueSample(
      "Autofill.RiskBasedAuth.ServerCard.Result",
      autofill_metrics::RiskBasedAuthEvent::kAuthenticationRequired, 1);
}

// Test that risk-based authentication determines authentication is required
// when the server call succeeds and the `fido_request_options` is returned.
TEST_F(CreditCardRiskBasedAuthenticatorTest,
       AuthenticateServerCardSuccess_FidoReturned) {
  base::HistogramTester histogram_tester;
  authenticator_->Authenticate(card_, requester_->GetWeakPtr());

  // Mock server response with FIDO request options.
  payments::UnmaskResponseDetails response;
  response.fido_request_options = GetTestRequestOptions();

  authenticator_->OnUnmaskResponseReceivedForTesting(
      payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess, response);
  EXPECT_EQ(requester_->risk_based_authentication_response().result,
            CreditCardRiskBasedAuthenticator::RiskBasedAuthenticationResponse::
                Result::kAuthenticationRequired);
  EXPECT_FALSE(
      requester_->risk_based_authentication_response().card.has_value());
  EXPECT_FALSE(requester_->risk_based_authentication_response()
                   .fido_request_options.empty());

  // Expect the metrics are logged correctly.
  histogram_tester.ExpectUniqueSample(
      "Autofill.RiskBasedAuth.ServerCard.Result",
      autofill_metrics::RiskBasedAuthEvent::kAuthenticationRequired, 1);
}

// Ensures that VirtualCard authentication attempts are logged correctly.
TEST_F(CreditCardRiskBasedAuthenticatorTest,
       AuthVirtualCardAttemptLoggedCorrectly) {
  base::HistogramTester histogram_tester;
  authenticator_->Authenticate(test::GetVirtualCard(),
                               requester_->GetWeakPtr());

  histogram_tester.ExpectUniqueSample(
      "Autofill.RiskBasedAuth.VirtualCard.Attempt", true, 1);
}

// Test a success risk based virtual card unmask request.
TEST_F(CreditCardRiskBasedAuthenticatorTest, VirtualCardUnmaskSuccess) {
  // Name on Card: Lorem Ipsum;
  // Card Number: 5555555555554444, Mastercard;
  // Expiration Year: The next year of current time;
  // Expiration Month: 10;
  // CVC: 123;
  constexpr std::string_view kTestVirtualCardNumber = "4234567890123456";
  CreditCard card = test::GetVirtualCard();
  card.set_cvc(u"123");
  // TODO(crbug.com/383035872): Fix the response for test::NextYear() and use
  // that as the expiration year.
  card.SetExpirationYearFromString(u"2030");
  authenticator_->Authenticate(card, requester_->GetWeakPtr());
  EXPECT_TRUE(
      payments_network_interface()->unmask_request()->context_token.empty());
  EXPECT_FALSE(
      payments_network_interface()->unmask_request()->risk_data.empty());
  EXPECT_TRUE(payments_network_interface()
                  ->unmask_request()
                  ->last_committed_primary_main_frame_origin.has_value());

  // Mock server response with valid virtual card information.
  payments::UnmaskResponseDetails mocked_response;
  mocked_response.real_pan = kTestVirtualCardNumber;
  mocked_response.card_type =
      payments::PaymentsAutofillClient::PaymentsRpcCardType::kVirtualCard;
  mocked_response.expiration_year = "2030";
  mocked_response.expiration_month = "10";
  mocked_response.dcvv = "123";

  authenticator_->OnUnmaskResponseReceivedForTesting(
      payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess,
      mocked_response);
  ASSERT_TRUE(requester_->did_succeed().has_value());
  EXPECT_TRUE(requester_->did_succeed().value());
  EXPECT_EQ(
      mocked_response.real_pan,
      base::UTF16ToUTF8(
          requester_->risk_based_authentication_response().card->number()));
  EXPECT_EQ(
      CreditCard::RecordType::kVirtualCard,
      requester_->risk_based_authentication_response().card->record_type());
  EXPECT_EQ(
      mocked_response.expiration_year,
      base::NumberToString(requester_->risk_based_authentication_response()
                               .card->expiration_year()));
  EXPECT_EQ(
      mocked_response.expiration_month,
      base::NumberToString(requester_->risk_based_authentication_response()
                               .card->expiration_month()));
  EXPECT_EQ(mocked_response.dcvv,
            base::UTF16ToUTF8(
                requester_->risk_based_authentication_response().card->cvc()));
}

// Validate unmask request for risk based runtime retrieval.
TEST_F(CreditCardRiskBasedAuthenticatorTest,
       ValidateCardInfoRetrievalUnmaskRequest) {
  CreditCard card = test::GetMaskedServerCardEnrolledIntoRuntimeRetrieval();
  authenticator_->Authenticate(card, requester_->GetWeakPtr());
  EXPECT_TRUE(
      payments_network_interface()->unmask_request()->context_token.empty());
  EXPECT_FALSE(
      payments_network_interface()->unmask_request()->risk_data.empty());
  EXPECT_TRUE(payments_network_interface()
                  ->unmask_request()
                  ->last_committed_primary_main_frame_origin.has_value());
}

// Test runtime CVC retrieval overrides saved CVC for CardInfoRetrievalEnrolled
// card.
TEST_F(CreditCardRiskBasedAuthenticatorTest, CVCRetrievalOverridesStoredCVC) {
  constexpr std::string_view kTestCardNumber = "4234567890123456";
  CreditCard card = test::GetMaskedServerCardEnrolledIntoRuntimeRetrieval();
  card.set_cvc(u"456");
  authenticator_->Authenticate(card, requester_->GetWeakPtr());

  // Mock server response with valid card information.
  payments::UnmaskResponseDetails mocked_response;
  mocked_response.real_pan = kTestCardNumber;
  mocked_response.card_type =
      payments::PaymentsAutofillClient::PaymentsRpcCardType::kServerCard;
  mocked_response.expiration_year = test::NextYear();
  mocked_response.expiration_month = test::NextMonth();
  mocked_response.dcvv = "123";

  authenticator_->OnUnmaskResponseReceivedForTesting(
      payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess,
      mocked_response);
  EXPECT_EQ(requester_->risk_based_authentication_response().result,
            CreditCardRiskBasedAuthenticator::RiskBasedAuthenticationResponse::
                Result::kNoAuthenticationRequired);
  EXPECT_TRUE(
      requester_->risk_based_authentication_response().card.has_value());
  EXPECT_EQ(mocked_response.dcvv,
            base::UTF16ToUTF8(
                requester_->risk_based_authentication_response().card->cvc()));
}

// Test runtime CVC retrieval used only for CardInfoRetrievalEnrolled card.
TEST_F(CreditCardRiskBasedAuthenticatorTest,
       RetrievedCVCNotUsedForNonEnrolledCards) {
  constexpr std::string_view kTestCardNumber = "4234567890123456";
  CreditCard card = test::GetMaskedServerCard();
  authenticator_->Authenticate(card, requester_->GetWeakPtr());

  // Mock server response with valid card information.
  payments::UnmaskResponseDetails mocked_response;
  mocked_response.real_pan = kTestCardNumber;
  mocked_response.card_type =
      payments::PaymentsAutofillClient::PaymentsRpcCardType::kServerCard;
  mocked_response.expiration_year = test::NextYear();
  mocked_response.expiration_month = test::NextMonth();
  mocked_response.dcvv = "123";

  authenticator_->OnUnmaskResponseReceivedForTesting(
      payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess,
      mocked_response);
  EXPECT_EQ(requester_->risk_based_authentication_response().result,
            CreditCardRiskBasedAuthenticator::RiskBasedAuthenticationResponse::
                Result::kNoAuthenticationRequired);
  EXPECT_TRUE(
      requester_->risk_based_authentication_response().card.has_value());
  EXPECT_TRUE(
      requester_->risk_based_authentication_response().card->cvc().empty());
}

// Test a failed risk based virtual card unmask request.
TEST_F(CreditCardRiskBasedAuthenticatorTest, VirtualCardUnmaskFailure) {
  // Name on Card: Lorem Ipsum;
  // Card Number: 5555555555554444, Mastercard;
  // Expiration Year: The next year of current time;
  // Expiration Month: 10;
  // CVC: 123;
  CreditCard card = test::GetVirtualCard();
  card.set_cvc(u"123");
  card.SetExpirationYearFromString(base::UTF8ToUTF16(test::NextYear()));
  authenticator_->Authenticate(card, requester_->GetWeakPtr());
  EXPECT_TRUE(
      payments_network_interface()->unmask_request()->context_token.empty());
  EXPECT_FALSE(
      payments_network_interface()->unmask_request()->risk_data.empty());
  EXPECT_TRUE(payments_network_interface()
                  ->unmask_request()
                  ->last_committed_primary_main_frame_origin.has_value());
  // Payment server response when unmask request fails is empty.
  payments::UnmaskResponseDetails mocked_response;

  authenticator_->OnUnmaskResponseReceivedForTesting(
      payments::PaymentsAutofillClient::PaymentsRpcResult::kPermanentFailure,
      mocked_response);
  ASSERT_TRUE(requester_->did_succeed().has_value());
  EXPECT_FALSE(requester_->did_succeed().value());
  EXPECT_FALSE(
      requester_->risk_based_authentication_response().card.has_value());
}

// Test a failed risk based card info retrieval unmask request.
TEST_F(CreditCardRiskBasedAuthenticatorTest, CardInfoRetrievalUnmaskFailure) {
  // Name on Card: Lorem Ipsum;
  // Card Number: 5555555555554444, Mastercard;
  // Expiration Year: The next year of current time;
  // Expiration Month: 10;
  // CVC: 123;
  CreditCard card = test::GetMaskedServerCardEnrolledIntoRuntimeRetrieval();
  card.set_cvc(u"123");
  card.SetExpirationYearFromString(base::UTF8ToUTF16(test::NextYear()));
  authenticator_->Authenticate(card, requester_->GetWeakPtr());
  EXPECT_TRUE(
      payments_network_interface()->unmask_request()->context_token.empty());
  EXPECT_FALSE(
      payments_network_interface()->unmask_request()->risk_data.empty());
  EXPECT_TRUE(payments_network_interface()
                  ->unmask_request()
                  ->last_committed_primary_main_frame_origin.has_value());
  // Payment server response when unmask request fails is empty.
  payments::UnmaskResponseDetails mocked_response;
  authenticator_->OnUnmaskResponseReceivedForTesting(
      payments::PaymentsAutofillClient::PaymentsRpcResult::kTryAgainFailure,
      mocked_response);

  ASSERT_TRUE(requester_->did_succeed().has_value());
  EXPECT_FALSE(requester_->did_succeed().value());
  EXPECT_FALSE(
      requester_->risk_based_authentication_response().card.has_value());

  // Verify RiskBasedAuthenticationResponse.
  EXPECT_EQ(requester_->risk_based_authentication_response()
                .error_dialog_context.type,
            AutofillErrorDialogType::kCardInfoRetrievalTemporaryError);
}

// Test that no virtual card unmask request is sent and the flow ends with a
// virtual card retrieval error if the origin of the primary main frame is
// opaque, e.g. because the document is sandboxed.
TEST_F(CreditCardRiskBasedAuthenticatorTest, VirtualCardUnmask_OpaqueOrigin) {
  autofill_client()->set_last_committed_primary_main_frame_url(
      GURL("https://merchant.example/"), url::Origin());

  authenticator_->Authenticate(test::GetVirtualCard(),
                               requester_->GetWeakPtr());

  EXPECT_FALSE(payments_network_interface()->unmask_request().has_value());
  ASSERT_TRUE(requester_->did_succeed().has_value());
  EXPECT_FALSE(*requester_->did_succeed());
  EXPECT_EQ(requester_->risk_based_authentication_response().result,
            CreditCardRiskBasedAuthenticator::RiskBasedAuthenticationResponse::
                Result::kVirtualCardRetrievalError);
}

// Test that no card info retrieval unmask request is sent and the flow ends
// with an error if the origin of the primary main frame is opaque.
TEST_F(CreditCardRiskBasedAuthenticatorTest,
       CardInfoRetrievalUnmask_OpaqueOrigin) {
  autofill_client()->set_last_committed_primary_main_frame_url(
      GURL("https://merchant.example/"), url::Origin());

  authenticator_->Authenticate(
      test::GetMaskedServerCardEnrolledIntoRuntimeRetrieval(),
      requester_->GetWeakPtr());

  EXPECT_FALSE(payments_network_interface()->unmask_request().has_value());
  ASSERT_TRUE(requester_->did_succeed().has_value());
  EXPECT_FALSE(*requester_->did_succeed());
  EXPECT_EQ(requester_->risk_based_authentication_response().result,
            CreditCardRiskBasedAuthenticator::RiskBasedAuthenticationResponse::
                Result::kError);
}

// Test that, with the kill switch disabled, the virtual card unmask request
// identifies the merchant by the origin of the URL even if the committed origin
// is opaque.
TEST_F(CreditCardRiskBasedAuthenticatorTest,
       VirtualCardUnmask_OpaqueOrigin_KillSwitchDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAutofillUsePrimaryMainFrameOriginForUnmask);
  autofill_client()->set_last_committed_primary_main_frame_url(
      GURL("https://merchant.example/"), url::Origin());

  authenticator_->Authenticate(test::GetVirtualCard(),
                               requester_->GetWeakPtr());

  ASSERT_TRUE(payments_network_interface()->unmask_request().has_value());
  EXPECT_EQ(payments_network_interface()
                ->unmask_request()
                ->last_committed_primary_main_frame_origin,
            url::Origin::Create(GURL("https://merchant.example/")));
}

// Params of the CreditCardRiskBasedAuthenticatorCardMetadataTest:
// -- bool card_name_available;
// -- bool card_art_available;
class CreditCardRiskBasedAuthenticatorCardMetadataTest
    : public CreditCardRiskBasedAuthenticatorTest,
      public testing::WithParamInterface<std::tuple<bool, bool>> {
 public:
  CreditCardRiskBasedAuthenticatorCardMetadataTest() = default;
  ~CreditCardRiskBasedAuthenticatorCardMetadataTest() override = default;

  bool CardNameAvailable() { return std::get<0>(GetParam()); }
  bool CardArtAvailable() { return std::get<1>(GetParam()); }
};

INSTANTIATE_TEST_SUITE_P(,
                         CreditCardRiskBasedAuthenticatorCardMetadataTest,
                         testing::Combine(testing::Bool(), testing::Bool()));

TEST_P(CreditCardRiskBasedAuthenticatorCardMetadataTest, MetadataSignal) {
  base::test::ScopedFeatureList metadata_feature_list;
  CreditCard virtual_card = test::GetVirtualCard();
  if (CardNameAvailable()) {
    virtual_card.set_product_description(u"Fake card product name");
  }
  if (CardArtAvailable()) {
    virtual_card.set_card_art_url(GURL("https://www.example.com"));
  }

  authenticator_->Authenticate(virtual_card, requester_->GetWeakPtr());

  // Ensures the UnmaskRequestDetails is populated with correct contents.
  EXPECT_TRUE(
      payments_network_interface()->unmask_request()->context_token.empty());
  EXPECT_FALSE(
      payments_network_interface()->unmask_request()->risk_data.empty());
  EXPECT_TRUE(payments_network_interface()
                  ->unmask_request()
                  ->last_committed_primary_main_frame_origin.has_value());
  std::vector<ClientBehaviorConstants> signals =
      payments_network_interface()->unmask_request()->client_behavior_signals;
  if (CardNameAvailable() && CardArtAvailable()) {
    EXPECT_NE(
        signals.end(),
        std::ranges::find(
            signals,
            ClientBehaviorConstants::kShowingCardArtImageAndCardProductName));
  } else {
    EXPECT_TRUE(signals.empty());
  }
}

// Params:
// 1. Function reference to call which creates the appropriate credit card
// benefit for the unittest.
// 2. Benefit source which is set for the credit card with benefits.
class CreditCardRiskBasedAuthenticatorCardBenefitsTest
    : public CreditCardRiskBasedAuthenticatorTest,
      public ::testing::WithParamInterface<
          std::tuple<base::FunctionRef<CreditCardBenefit()>,
                     std::string>> {
 public:
  void SetUp() override {
    CreditCardRiskBasedAuthenticatorTest::SetUp();
    card_ = test::GetMaskedServerCard();
    autofill_client()->set_last_committed_primary_main_frame_url(
        test::GetOriginsForMerchantBenefit().begin()->GetURL());
      test::SetUpCreditCardAndBenefitData(
          card_, /*issuer_id=*/"", GetBenefit(), GetBenefitSource(),
          personal_data(),
          autofill_client()->GetAutofillOptimizationGuideDecider());
  }

  CreditCardBenefit GetBenefit() const { return std::get<0>(GetParam())(); }

  const std::string& GetBenefitSource() const {
    return std::get<1>(GetParam());
  }

  bool ShouldShowCardBenefits() const {
#if !BUILDFLAG(IS_IOS)
    // Benefits sourced from Curinos currently only supports flat rate benefits.
    if (GetBenefitSource() == "curinos") {
      return std::holds_alternative<CreditCardFlatRateBenefit>(GetBenefit());
    }
    return true;
#else
    return false;
#endif  // !BUILDFLAG(IS_IOS)
  }

  const CreditCard& card() { return card_; }

 private:
  CreditCard card_;
};

INSTANTIATE_TEST_SUITE_P(
    CreditCardRiskBasedAuthenticatorTest,
    CreditCardRiskBasedAuthenticatorCardBenefitsTest,
    testing::Combine(
        ::testing::Values(&test::GetActiveCreditCardFlatRateBenefit,
                          &test::GetActiveCreditCardCategoryBenefit,
                          &test::GetActiveCreditCardMerchantBenefit),
        ::testing::Values("amex", "bmo", "curinos")));

// Checks that ClientBehaviorConstants::kShowingCardBenefits is populated as a
// signal if a card benefit was shown when unmasking a credit card suggestion
// through the risk based authenticator.
TEST_P(CreditCardRiskBasedAuthenticatorCardBenefitsTest,
       Benefits_ClientBehaviorConstants) {
  authenticator_->Authenticate(card(), requester_->GetWeakPtr());
  ASSERT_TRUE(
      payments_network_interface()->unmask_request()->context_token.empty());
  ASSERT_FALSE(
      payments_network_interface()->unmask_request()->risk_data.empty());

  std::vector<ClientBehaviorConstants> signals =
      payments_network_interface()->unmask_request()->client_behavior_signals;
  EXPECT_EQ(std::ranges::find(signals,
                              ClientBehaviorConstants::kShowingCardBenefits) !=
                signals.end(),
            ShouldShowCardBenefits());
}

}  // namespace
}  // namespace autofill
