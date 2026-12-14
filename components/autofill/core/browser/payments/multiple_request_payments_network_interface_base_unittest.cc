// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/payments/multiple_request_payments_network_interface_base.h"

#include <memory>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/values.h"
#include "components/autofill/core/browser/payments/payments_network_interface_base.h"
#include "components/autofill/core/browser/payments/payments_network_interface_test_base.h"
#include "components/autofill/core/browser/payments/payments_requests/payments_request.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "net/base/net_errors.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace autofill::payments {

namespace {
using RequestOperation =
    MultipleRequestPaymentsNetworkInterfaceBase::RequestOperation;
}  // namespace

class MockPaymentsRequest : public PaymentsRequest {
 public:
  MockPaymentsRequest() = default;
  ~MockPaymentsRequest() override = default;

  MOCK_METHOD(std::string, GetRequestUrlPath, (), (override));
  MOCK_METHOD(std::string, GetRequestContentType, (), (override));
  MOCK_METHOD(std::string, GetRequestContent, (), (override));
  MOCK_METHOD(void, ParseResponse, (const base::DictValue&), (override));
  MOCK_METHOD(bool, IsResponseComplete, (), (override));
  MOCK_METHOD(void,
              RespondToDelegate,
              (PaymentsAutofillClient::PaymentsRpcResult),
              (override));
};

namespace {

// A request whose `RespondToDelegate()` runs an arbitrary closure and then
// returns without touching `this`, like production requests that hand the
// result to a delegate callback (e.g. UpdateVirtualCardEnrollmentRequest).
class ClosureRunningPaymentsRequest : public PaymentsRequest {
 public:
  explicit ClosureRunningPaymentsRequest(base::OnceClosure on_respond)
      : on_respond_(std::move(on_respond)) {}
  ~ClosureRunningPaymentsRequest() override = default;

  std::string GetRequestUrlPath() override { return "path"; }
  std::string GetRequestContentType() override { return "application/json"; }
  std::string GetRequestContent() override { return "{}"; }
  void ParseResponse(const base::DictValue& response) override {}
  bool IsResponseComplete() override { return true; }
  void RespondToDelegate(
      PaymentsAutofillClient::PaymentsRpcResult result) override {
    std::move(on_respond_).Run();
  }

 private:
  base::OnceClosure on_respond_;
};

}  // namespace

// Tests to make sure multiple requests at one time are supported.
class MultipleRequestsTest : public PaymentsNetworkInterfaceTestBase,
                             public testing::Test {
 public:
  void SetUp() override {
    SetUpTest();
    payments_network_interface_base_ =
        std::make_unique<MultipleRequestPaymentsNetworkInterfaceBase>(
            test_shared_loader_factory_, *identity_test_env_.identity_manager(),
            /*is_off_the_record=*/false);
    request1_ = std::make_unique<testing::NiceMock<MockPaymentsRequest>>();
    EXPECT_CALL(*request1_, IsResponseComplete)
        .WillRepeatedly(testing::Return(true));
    request2_ = std::make_unique<testing::NiceMock<MockPaymentsRequest>>();
    EXPECT_CALL(*request2_, IsResponseComplete)
        .WillRepeatedly(testing::Return(true));
  }

 protected:
  size_t operations_size() const {
    return payments_network_interface_base_->operations_for_testing().size();
  }

  // TODO: crbug.com/362787977 - After single request PaymentsNetworkInterface
  // is cleaned up, move this function to the
  // payments_network_interface_test_base.*.
  void ReturnResponseForOperation(const RequestId& id,
                                  int response_code,
                                  const std::string& response_body) {
    EXPECT_TRUE(
        payments_network_interface_base_->operations_for_testing().contains(
            id));
    payments_network_interface_base_->operations_for_testing()
        .at(id)
        ->OnSimpleLoaderCompleteInternalForTesting(response_code,
                                                   response_body);
  }

  std::unique_ptr<MultipleRequestPaymentsNetworkInterfaceBase>
      payments_network_interface_base_;
  std::unique_ptr<testing::NiceMock<MockPaymentsRequest>> request1_;
  std::unique_ptr<testing::NiceMock<MockPaymentsRequest>> request2_;
};

// Tests that two requests both succeeded and they work independently.
TEST_F(MultipleRequestsTest, Success) {
  EXPECT_CALL(*request1_, RespondToDelegate(PaymentsRpcResult::kSuccess));
  EXPECT_CALL(*request2_, RespondToDelegate(PaymentsRpcResult::kSuccess));

  // First request starts.
  RequestId id1 =
      payments_network_interface_base_->IssueRequest(std::move(request1_));
  IssueOAuthToken();
  EXPECT_EQ(operations_size(), 1U);

  // Second request starts.
  RequestId id2 =
      payments_network_interface_base_->IssueRequest(std::move(request2_));
  IssueOAuthToken();
  EXPECT_EQ(operations_size(), 2U);

  // Simulate response for first request is received.
  ReturnResponseForOperation(id1, net::HTTP_OK, "{}");
  EXPECT_EQ(operations_size(), 1U);

  // Response for second request is received.
  ReturnResponseForOperation(id2, net::HTTP_OK, "{}");
  EXPECT_EQ(operations_size(), 0U);
}

// Tests that one request failing in access token fetching does not affect
// another request.
TEST_F(MultipleRequestsTest, AccessTokenFetchFailed) {
  EXPECT_CALL(*request1_, RespondToDelegate(PaymentsRpcResult::kSuccess));
  EXPECT_CALL(*request2_,
              RespondToDelegate(PaymentsRpcResult::kPermanentFailure));

  // First request starts.
  RequestId id1 =
      payments_network_interface_base_->IssueRequest(std::move(request1_));
  IssueOAuthToken();
  EXPECT_EQ(operations_size(), 1U);

  // Second request is never sent because of the access token fetching failure.
  payments_network_interface_base_->IssueRequest(std::move(request2_));
  EXPECT_EQ(operations_size(), 2U);
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
      GoogleServiceAuthError::FromConnectionError(net::ERR_TIMED_OUT));
  EXPECT_EQ(operations_size(), 1U);

  // Simulate response for first request is received.
  ReturnResponseForOperation(id1, net::HTTP_OK, "{}");
  EXPECT_EQ(operations_size(), 0U);
}

// Tests that one request having access token expired does not affect
// another request. The request should refetch the access token and assume
// resent request succeeded.
TEST_F(MultipleRequestsTest, AccessTokenExpired_RetrySucceeded) {
  EXPECT_CALL(*request1_, RespondToDelegate(PaymentsRpcResult::kSuccess));
  EXPECT_CALL(*request2_, RespondToDelegate(PaymentsRpcResult::kSuccess));

  // First request starts.
  RequestId id1 =
      payments_network_interface_base_->IssueRequest(std::move(request1_));
  IssueOAuthToken();
  EXPECT_EQ(operations_size(), 1U);

  // Second request starts.
  RequestId id2 =
      payments_network_interface_base_->IssueRequest(std::move(request2_));
  EXPECT_EQ(operations_size(), 2U);

  // Simulate response for first request is received, but with an unauthorized
  // error. Token refetch should start.
  ReturnResponseForOperation(id1, net::HTTP_UNAUTHORIZED, "{}");
  EXPECT_EQ(operations_size(), 2U);

  // Issue another token and resend request.
  IssueOAuthToken();
  EXPECT_EQ(operations_size(), 2U);
  ReturnResponseForOperation(id1, net::HTTP_OK, "{}");
  EXPECT_EQ(operations_size(), 1U);

  // Response for the second request is received.
  ReturnResponseForOperation(id2, net::HTTP_OK, "{}");
  EXPECT_EQ(operations_size(), 0U);
}

// Tests that one request having access token expired does not affect
// another request. The request should refetch the access token and assume
// resent request still failed with unauthorized error.
TEST_F(MultipleRequestsTest, AccessTokenExpired_RetryFailed) {
  EXPECT_CALL(*request1_,
              RespondToDelegate(PaymentsRpcResult::kPermanentFailure));
  EXPECT_CALL(*request2_, RespondToDelegate(PaymentsRpcResult::kSuccess));

  // First request starts.
  RequestId id1 =
      payments_network_interface_base_->IssueRequest(std::move(request1_));
  IssueOAuthToken();
  EXPECT_EQ(operations_size(), 1U);

  // Second request starts.
  RequestId id2 =
      payments_network_interface_base_->IssueRequest(std::move(request2_));
  EXPECT_EQ(operations_size(), 2U);

  // Simulate response for first request is received, but with an unauthorized
  // error. Token refetch should start.
  ReturnResponseForOperation(id1, net::HTTP_UNAUTHORIZED, "{}");
  EXPECT_EQ(operations_size(), 2U);

  // Issue another token and resend request, but still receive an unauthorized
  // error. This time the request will end with permanent failure.
  IssueOAuthToken();
  EXPECT_EQ(operations_size(), 2U);
  ReturnResponseForOperation(id1, net::HTTP_UNAUTHORIZED, "{}");
  EXPECT_EQ(operations_size(), 1U);

  // Response for the second request is received.
  ReturnResponseForOperation(id2, net::HTTP_OK, "{}");
  EXPECT_EQ(operations_size(), 0U);
}

// Test that one request with an error response does not affect another request.
TEST_F(MultipleRequestsTest, ResponseError) {
  EXPECT_CALL(*request1_,
              RespondToDelegate(PaymentsRpcResult::kTryAgainFailure));
  EXPECT_CALL(*request2_, RespondToDelegate(PaymentsRpcResult::kSuccess));

  // First request starts.
  RequestId id1 =
      payments_network_interface_base_->IssueRequest(std::move(request1_));
  IssueOAuthToken();
  EXPECT_EQ(operations_size(), 1U);

  // Second request starts.
  RequestId id2 =
      payments_network_interface_base_->IssueRequest(std::move(request2_));
  IssueOAuthToken();
  EXPECT_EQ(operations_size(), 2U);

  // Simulate response for first request is received but with a temporary error.
  ReturnResponseForOperation(id1, net::HTTP_OK,
                             "{\"error\": {\"code\": \"internal\", "
                             "\"api_error_reason\": \"\"}, "
                             "\"decline_details\": {\"user_message_title\": "
                             "\"\", \"user_message_description\": "
                             "\"\"}}");
  EXPECT_EQ(operations_size(), 1U);

  // Response for second request is received.
  ReturnResponseForOperation(id2, net::HTTP_OK, "{}");
  EXPECT_EQ(operations_size(), 0U);
}

// Tests that canceling one request does not affect other requests.
TEST_F(MultipleRequestsTest, RequestCanceled) {
  EXPECT_CALL(*request1_, RespondToDelegate(PaymentsRpcResult::kSuccess));
  EXPECT_CALL(*request2_, RespondToDelegate).Times(0);

  // First request starts.
  RequestId id1 =
      payments_network_interface_base_->IssueRequest(std::move(request1_));
  IssueOAuthToken();
  EXPECT_EQ(operations_size(), 1U);

  // Second request starts.
  RequestId id2 =
      payments_network_interface_base_->IssueRequest(std::move(request2_));
  IssueOAuthToken();
  EXPECT_EQ(operations_size(), 2U);

  // Cancel the second request (it is invalidated but is still being tracked).
  payments_network_interface_base_->CancelRequestWithId(id2);
  EXPECT_EQ(operations_size(), 2U);

  // Simulate response for first request is received.
  ReturnResponseForOperation(id1, net::HTTP_OK, "{}");
  EXPECT_EQ(operations_size(), 1U);
  // Simulate response for second request is received.
  ReturnResponseForOperation(id2, net::HTTP_OK, "{}");
  EXPECT_EQ(operations_size(), 0U);
}

// Tests that the delegate may destroy the network interface synchronously from
// within `PaymentsRequest::RespondToDelegate()`. This happens in production
// when the Android server card editor's virtual card enrollment response
// callback destroys the AutofillPaymentMethodsDelegate, which owns both the
// VirtualCardEnrollmentManager and the network interface.
// Regression test for crbug.com/594668788.
TEST_F(MultipleRequestsTest, DelegateDestroysNetworkInterfaceInResponse) {
  RequestId id = payments_network_interface_base_->IssueRequest(
      std::make_unique<ClosureRunningPaymentsRequest>(base::BindOnce(
          [](std::unique_ptr<MultipleRequestPaymentsNetworkInterfaceBase>*
                 payments_network_interface_base) {
            payments_network_interface_base->reset();
          },
          &payments_network_interface_base_)));
  IssueOAuthToken();
  EXPECT_EQ(operations_size(), 1U);

  // Must not use the destroyed interface or its operation after responding.
  ReturnResponseForOperation(id, net::HTTP_OK, "{}");
  EXPECT_FALSE(payments_network_interface_base_);
}

}  // namespace autofill::payments
