// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/facilitated_payments/core/browser/network_api/facilitated_payments_network_interface.h"

#include <cstdint>
#include <memory>
#include <vector>

#include "base/base64.h"
#include "base/i18n/language_tag.h"
#include "base/memory/weak_ptr.h"
#include "components/autofill/core/browser/payments/payments_autofill_client.h"
#include "components/autofill/core/browser/payments/payments_network_interface_test_base.h"
#include "components/facilitated_payments/core/browser/network_api/facilitated_payments_initiate_payment_request_details.h"
#include "components/facilitated_payments/core/browser/network_api/facilitated_payments_initiate_payment_response_details.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace payments::facilitated {

class FacilitatedPaymentsNetworkInterfaceTest
    : public autofill::payments::PaymentsNetworkInterfaceTestBase,
      public testing::Test {
 public:
  FacilitatedPaymentsNetworkInterfaceTest() = default;

  FacilitatedPaymentsNetworkInterfaceTest(
      const FacilitatedPaymentsNetworkInterfaceTest&) = delete;
  FacilitatedPaymentsNetworkInterfaceTest& operator=(
      const FacilitatedPaymentsNetworkInterfaceTest&) = delete;

  ~FacilitatedPaymentsNetworkInterfaceTest() override = default;

  void SetUp() override {
    SetUpTest();
    payments_network_interface_ =
        std::make_unique<FacilitatedPaymentsNetworkInterface>(
            test_shared_loader_factory_, *identity_test_env_.identity_manager(),
            test_personal_data_.payments_data_manager());
  }

  void TearDown() override { payments_network_interface_.reset(); }

 protected:
  void SendInitiatePaymentRequest() {
    auto request_details =
        std::make_unique<FacilitatedPaymentsInitiatePaymentRequestDetails>();
    request_details->risk_data_ = "seems pretty risky";
    request_details->client_token_ =
        std::vector<uint8_t>{'t', 'o', 'k', 'e', 'n'};
    request_details->billing_customer_number_ = 11;
    request_details->merchant_payment_page_hostname_ = "foo.com";
    request_details->instrument_id_ = 13;
    request_details->pix_code_ = "a valid code";
    id_ = payments_network_interface_->InitiatePayment(
        std::move(request_details),
        base::BindOnce(&FacilitatedPaymentsNetworkInterfaceTest::
                           OnInitiatePaymentResponseReceived,
                       weak_ptr_factory_.GetWeakPtr()),
        base::i18n::GetKnownLanguageTag("en-US"));
  }

  void SendGetDetailsForCreatePaymentInstrumentRequest(
      std::vector<uint8_t> client_token = {},
      base::DictValue account_linking_payload =
          base::DictValue().Set("pix_account_linking_info",
                                base::DictValue())) {
    id_ = payments_network_interface_->GetDetailsForCreatePaymentInstrument(
        123, client_token, std::move(account_linking_payload),
        base::BindOnce(
            &FacilitatedPaymentsNetworkInterfaceTest::
                OnGetDetailsForCreatePaymentInstrumentResponseReceived,
            weak_ptr_factory_.GetWeakPtr()),
        base::i18n::GetKnownLanguageTag("en-US"));
  }

  // TODO: crbug.com/362787977 - After single request PaymentsNetworkInterface
  // is cleaned up, move this function to the
  // payments_network_interface_test_base.*.
  void ReturnResponse(int response_code, const std::string& response_body) {
    EXPECT_TRUE(
        payments_network_interface_->operations_for_testing().contains(id_));
    payments_network_interface_->operations_for_testing()
        .at(id_)
        ->OnSimpleLoaderCompleteInternalForTesting(response_code,
                                                   response_body);
  }

  std::unique_ptr<FacilitatedPaymentsInitiatePaymentResponseDetails>
      response_details_;
  std::unique_ptr<FacilitatedPaymentsNetworkInterface>
      payments_network_interface_;
  bool is_eligible_for_account_linking_ = false;
  std::vector<uint8_t> action_token_;

 private:
  void OnInitiatePaymentResponseReceived(
      autofill::payments::PaymentsAutofillClient::PaymentsRpcResult result,
      std::unique_ptr<FacilitatedPaymentsInitiatePaymentResponseDetails>
          response_details) {
    result_ = result;
    response_details_ = std::move(response_details);
  }

  void OnGetDetailsForCreatePaymentInstrumentResponseReceived(
      autofill::payments::PaymentsAutofillClient::PaymentsRpcResult result,
      bool is_eligible_for_account_linking,
      const std::vector<uint8_t>& action_token) {
    result_ = result;
    is_eligible_for_account_linking_ = is_eligible_for_account_linking;
    action_token_ = action_token;
  }

  FacilitatedPaymentsNetworkInterface::RequestId id_;

  base::WeakPtrFactory<FacilitatedPaymentsNetworkInterfaceTest>
      weak_ptr_factory_{this};
};

TEST_F(FacilitatedPaymentsNetworkInterfaceTest,
       InitiatePaymentRequest_Success) {
  SendInitiatePaymentRequest();
  IssueOAuthToken();
  ReturnResponse(
      net::HTTP_OK,
      "{\"trigger_purchase_manager\":{\"secure_payload\":{\"opaque_token\":"
      "\"dG9rZW4=\",\"secure_data\":[{\"key\":1,\"value\":\"secure_data_"
      "value\"}]}}}");

  // Verify the request contains necessary info like the payment details, and
  // the instrument id.
  EXPECT_TRUE(GetUploadData().find("payment_details") != std::string::npos);
  EXPECT_TRUE(GetUploadData().find("sender_instrument_id") !=
              std::string::npos);

  // Verify that a success result was received because the response contained
  // the action token.
  EXPECT_EQ(
      autofill::payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess,
      result_);
  std::vector<uint8_t> expected_action_token = {'t', 'o', 'k', 'e', 'n'};
  EXPECT_EQ(expected_action_token,
            response_details_->secure_payload_.action_token);
}

TEST_F(FacilitatedPaymentsNetworkInterfaceTest,
       InitiatePaymentRequest_Failure) {
  SendInitiatePaymentRequest();
  IssueOAuthToken();
  ReturnResponse(
      net::HTTP_OK,
      "{\"error\":{\"user_error_message\":\"Something went wrong!\"}}");

  // Verify the request contains necessary info like the payment details, and
  // the instrument id.
  EXPECT_TRUE(GetUploadData().find("payment_details") != std::string::npos);
  EXPECT_TRUE(GetUploadData().find("sender_instrument_id") !=
              std::string::npos);

  // Verify that a failure result was received because the response contained
  // error.
  EXPECT_EQ(autofill::payments::PaymentsAutofillClient::PaymentsRpcResult::
                kPermanentFailure,
            result_);
  EXPECT_EQ("Something went wrong!", response_details_->error_message_.value());
}

TEST_F(FacilitatedPaymentsNetworkInterfaceTest,
       GetDetailsForCreatePaymentInstrument_SuccessWithoutActionToken_AccountLinkingEligibilitySetToFalse) {
  SendGetDetailsForCreatePaymentInstrumentRequest();
  IssueOAuthToken();
  ReturnResponse(net::HTTP_OK, "{\"pix_account_linking_details\":{}}");

  // Verify that a success result was received, but eligibility is false
  // because the response contained no action token.
  EXPECT_EQ(
      autofill::payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess,
      result_);
  EXPECT_FALSE(is_eligible_for_account_linking_);
  EXPECT_TRUE(action_token_.empty());
}

TEST_F(FacilitatedPaymentsNetworkInterfaceTest,
       GetDetailsForCreatePaymentInstrument_SuccessWithActionToken) {
  SendGetDetailsForCreatePaymentInstrumentRequest();
  IssueOAuthToken();
  ReturnResponse(
      net::HTTP_OK,
      "{\"pix_account_linking_details\":{\"action_token\":\"YWJj\"}}");

  EXPECT_EQ(
      autofill::payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess,
      result_);
  EXPECT_TRUE(is_eligible_for_account_linking_);
  std::vector<uint8_t> expected_action_token = {'a', 'b', 'c'};
  EXPECT_EQ(expected_action_token, action_token_);
}

TEST_F(FacilitatedPaymentsNetworkInterfaceTest,
       GetDetailsForCreatePaymentInstrument_Failure) {
  SendGetDetailsForCreatePaymentInstrumentRequest();
  IssueOAuthToken();
  ReturnResponse(net::HTTP_OK, "{\"error\":{\"code\":\"invalid_argument\"}}");

  // Verify that a failure result was received because the response contained
  // error.
  EXPECT_EQ(autofill::payments::PaymentsAutofillClient::PaymentsRpcResult::
                kPermanentFailure,
            result_);
  EXPECT_FALSE(is_eligible_for_account_linking_);
}

TEST_F(FacilitatedPaymentsNetworkInterfaceTest,
       GetDetailsForCreatePaymentInstrument_ClientToken) {
  std::vector<uint8_t> client_token = {'a', 'b', 'c'};
  SendGetDetailsForCreatePaymentInstrumentRequest(client_token);
  IssueOAuthToken();
  ReturnResponse(net::HTTP_OK, "{\"pix_account_linking_details\":{}}");

  // Verify that the upload data contains the base64 encoded client token.
  EXPECT_TRUE(GetUploadData().find("client_token") != std::string::npos);
  EXPECT_TRUE(GetUploadData().find(base::Base64Encode(client_token)) !=
              std::string::npos);
}

TEST_F(FacilitatedPaymentsNetworkInterfaceTest,
       GetDetailsForCreatePaymentInstrument_EwalletPayload) {
  base::DictValue ewallet_payload;
  ewallet_payload.Set("ewallet_account_linking_info",
                      base::DictValue().Set("issuer_id", "shopeepay"));
  SendGetDetailsForCreatePaymentInstrumentRequest({},
                                                  std::move(ewallet_payload));
  IssueOAuthToken();
  ReturnResponse(
      net::HTTP_OK,
      "{\"ewallet_account_linking_details\":{\"action_token\":\"YWJj\"}}");

  // Verify that the upload data contains ewallet_account_linking_info and
  // issuer_id.
  EXPECT_TRUE(GetUploadData().find("ewallet_account_linking_info") !=
              std::string::npos);
  EXPECT_TRUE(GetUploadData().find("shopeepay") != std::string::npos);

  // Verify that response was parsed and callback invoked with success.
  EXPECT_EQ(
      autofill::payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess,
      result_);
  EXPECT_TRUE(is_eligible_for_account_linking_);
  EXPECT_EQ(action_token_, (std::vector<uint8_t>{'a', 'b', 'c'}));
}

TEST_F(FacilitatedPaymentsNetworkInterfaceTest,
       GetDetailsForCreatePaymentInstrument_EwalletFailure) {
  base::DictValue ewallet_payload;
  ewallet_payload.Set("ewallet_account_linking_info",
                      base::DictValue().Set("issuer_id", "shopeepay"));
  SendGetDetailsForCreatePaymentInstrumentRequest({},
                                                  std::move(ewallet_payload));
  IssueOAuthToken();
  ReturnResponse(net::HTTP_OK, "{\"error\":{\"code\":\"invalid_argument\"}}");

  EXPECT_EQ(autofill::payments::PaymentsAutofillClient::PaymentsRpcResult::
                kPermanentFailure,
            result_);
  EXPECT_FALSE(is_eligible_for_account_linking_);
}

#if DCHECK_IS_ON()
TEST_F(FacilitatedPaymentsNetworkInterfaceTest,
       GetDetailsForCreatePaymentInstrument_UnsupportedPayload_DeathTest) {
  base::DictValue unsupported_payload;
  unsupported_payload.Set("unsupported_info", base::DictValue());
  EXPECT_DEATH_IF_SUPPORTED(SendGetDetailsForCreatePaymentInstrumentRequest(
                                {}, std::move(unsupported_payload)),
                            "Unsupported account linking payload provided.");
}
#endif

}  // namespace payments::facilitated
