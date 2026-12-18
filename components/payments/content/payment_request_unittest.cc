// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/payments/content/payment_request.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/i18n/language_tag.h"
#include "base/memory/self_deleting.h"
#include "base/memory/weak_ptr.h"
#include "base/notreached.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "components/autofill/core/browser/data_manager/test_personal_data_manager.h"
#include "components/payments/content/mock_content_payment_request_delegate.h"
#include "components/payments/content/payment_request_display_manager.h"
#include "components/payments/content/payment_request_spec.h"
#include "components/payments/content/payment_request_state.h"
#include "components/payments/content/test_payment_app.h"
#include "components/payments/core/error_strings.h"
#include "components/payments/core/features.h"
#include "components/payments/core/payment_prefs.h"
#include "components/payments/core/payment_request_metrics.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/http/http_response_headers.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/mojom/payments/payment_request.mojom-test-utils.h"
#include "third_party/blink/public/mojom/payments/payment_request.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace payments {
namespace {

class PaymentRequestTestBase : public content::RenderViewHostTestHarness {
 protected:
  PaymentRequestTestBase() = default;
  ~PaymentRequestTestBase() override = default;

  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();
    personal_data_manager_.test_address_data_manager()
        .SetAutofillProfileEnabled(false);
    pref_service_.registry()->RegisterBooleanPref(kCanMakePaymentEnabled, true);
    NavigateAndCommit(page_url_);
  }

  std::unique_ptr<testing::NiceMock<MockContentPaymentRequestDelegate>>
  CreateMockDelegate() {
    auto delegate = std::make_unique<
        testing::NiceMock<MockContentPaymentRequestDelegate>>();
    ON_CALL(*delegate, GetRenderFrameHost())
        .WillByDefault(testing::Return(main_rfh()));
    ON_CALL(*delegate, GetDisplayManager())
        .WillByDefault(testing::Return(&display_manager_));
    ON_CALL(*delegate, GetApplicationLocale())
        .WillByDefault(
            testing::ReturnRefOfCopy(base::i18n::GetKnownLanguageTag("en-US")));
    ON_CALL(*delegate, GetLastCommittedURL())
        .WillByDefault(testing::ReturnRef(page_url_));
    ON_CALL(*delegate, GetPersonalDataManager())
        .WillByDefault(testing::Return(&personal_data_manager_));
    ON_CALL(*delegate, GetPrefService())
        .WillByDefault(testing::Return(&pref_service_));
    ON_CALL(*delegate, IsBrowserWindowActive())
        .WillByDefault(testing::Return(true));
    return delegate;
  }

  // Returns a "secure-payment-confirmation" method that passes validation.
  static mojom::PaymentMethodDataPtr CreateValidSpcMethodData() {
    auto spc_method = mojom::PaymentMethodData::New();
    spc_method->supported_method = "secure-payment-confirmation";
    spc_method->stringified_data = "{}";
    spc_method->secure_payment_confirmation =
        mojom::SecurePaymentConfirmationRequest::New();
    spc_method->secure_payment_confirmation->credential_ids.push_back(
        {1, 2, 3, 4});
    spc_method->secure_payment_confirmation->challenge = {1, 2, 3, 4};
    spc_method->secure_payment_confirmation->rp_id = "rp.id";
    spc_method->secure_payment_confirmation->instrument =
        blink::mojom::PaymentCredentialInstrument::New();
    spc_method->secure_payment_confirmation->instrument->display_name =
        "Instrument";
    spc_method->secure_payment_confirmation->instrument->icon =
        GURL("https://a.com/icon.png");
    spc_method->secure_payment_confirmation->payee_origin =
        url::Origin::Create(GURL("https://merchant.example"));
    return spc_method;
  }

  mojom::PaymentDetailsPtr CreateDummyDetails() {
    auto details = mojom::PaymentDetails::New();
    details->id = "12345";
    details->total = mojom::PaymentItem::New();
    details->total->label = "Total";
    details->total->amount = mojom::PaymentCurrencyAmount::New();
    details->total->amount->currency = "USD";
    details->total->amount->value = "1.00";
    return details;
  }

  void FinishAppDiscovery(PaymentRequestState* state,
                          const std::string& method) {
    ASSERT_TRUE(state);
    // Register two apps so the single-app skip-UI optimization is not
    // triggered and PaymentRequest transitions cleanly into Showing.
    state->OnPaymentAppCreated(std::make_unique<TestPaymentApp>(method));
    state->OnPaymentAppCreated(std::make_unique<TestPaymentApp>(method));
    while (!state->is_get_all_apps_finished()) {
      state->OnDoneCreatingPaymentApps();
    }
  }

  const GURL page_url_{"https://a.com"};
  autofill::TestPersonalDataManager personal_data_manager_;
  TestingPrefServiceSimple pref_service_;
  PaymentRequestDisplayManager display_manager_;
};

class PaymentRequestValidationTest : public PaymentRequestTestBase,
                                     public testing::WithParamInterface<bool> {
 protected:
  PaymentRequestValidationTest() = default;
  ~PaymentRequestValidationTest() override = default;

  void SetUp() override {
    if (IsSecurePaymentConfirmationEnabled()) {
      scoped_features_.InitAndEnableFeature(
          ::features::kSecurePaymentConfirmation);
    } else {
      scoped_features_.InitAndDisableFeature(
          ::features::kSecurePaymentConfirmation);
    }
    PaymentRequestTestBase::SetUp();
  }

  bool IsSecurePaymentConfirmationEnabled() const { return GetParam(); }

  mojom::PaymentMethodDataPtr CreateSpcMethodData() {
    if (IsSecurePaymentConfirmationEnabled()) {
      return CreateValidSpcMethodData();
    }
    auto spc_method = mojom::PaymentMethodData::New();
    spc_method->supported_method = "secure-payment-confirmation";
    spc_method->stringified_data = "{}";
    return spc_method;
  }

  base::test::ScopedFeatureList scoped_features_;
};

// Tests that if "secure-payment-confirmation" is present in method_data
// alongside other methods:
// - If the SPC feature is enabled, this is invalid and the renderer is
// terminated.
// - If the SPC feature is disabled, this is allowed and no termination occurs.
TEST_P(PaymentRequestValidationTest, SecurePaymentConfirmationExclusivity) {
  mojo::test::BadMessageObserver bad_message_observer;

  mojo::Remote<mojom::PaymentRequest> payment_request;
  base::MakeSelfDeleting<PaymentRequest>(
      CreateMockDelegate(), payment_request.BindNewPipeAndPassReceiver());

  mojo::PendingRemote<mojom::PaymentRequestClient> client_remote;
  auto dummy_receiver = client_remote.InitWithNewPipeAndPassReceiver();

  std::vector<mojom::PaymentMethodDataPtr> method_data;
  method_data.push_back(CreateSpcMethodData());

  auto dummy_method = mojom::PaymentMethodData::New();
  dummy_method->supported_method = "dummy-method";
  dummy_method->stringified_data = "{}";
  method_data.push_back(std::move(dummy_method));

  auto options = mojom::PaymentOptions::New();

  payment_request->Init(std::move(client_remote), std::move(method_data),
                        CreateDummyDetails(), std::move(options));

  if (IsSecurePaymentConfirmationEnabled()) {
    bad_message_observer.WaitForBadMessage();
    EXPECT_TRUE(bad_message_observer.got_bad_message());
  } else {
    // The Mojo pipe should remain open, and no bad message should be reported.
    EXPECT_TRUE(payment_request.is_connected());
    EXPECT_FALSE(bad_message_observer.got_bad_message());
  }
}

// Tests that if "secure-payment-confirmation" is present in method_data
// with options requesting payer details or shipping details:
// - If the SPC feature is enabled, this is invalid and the renderer is
// terminated.
// - If the SPC feature is disabled, this is allowed and no termination occurs.
TEST_P(PaymentRequestValidationTest,
       SecurePaymentConfirmationWithPaymentOptions) {
  struct OptionsTestCase {
    bool request_shipping;
    bool request_payer_name;
    bool request_payer_phone;
    bool request_payer_email;
  };

  const std::vector<OptionsTestCase> test_cases = {
      {true, false, false, false}, {false, true, false, false},
      {false, false, true, false}, {false, false, false, true},
      {true, true, true, true},
  };

  for (const auto& test_case : test_cases) {
    mojo::test::BadMessageObserver bad_message_observer;

    mojo::Remote<mojom::PaymentRequest> payment_request;
    base::MakeSelfDeleting<PaymentRequest>(
        CreateMockDelegate(), payment_request.BindNewPipeAndPassReceiver());

    mojo::PendingRemote<mojom::PaymentRequestClient> client_remote;
    auto dummy_receiver = client_remote.InitWithNewPipeAndPassReceiver();

    std::vector<mojom::PaymentMethodDataPtr> method_data;
    method_data.push_back(CreateSpcMethodData());

    auto options = mojom::PaymentOptions::New();
    options->request_shipping = test_case.request_shipping;
    options->request_payer_name = test_case.request_payer_name;
    options->request_payer_phone = test_case.request_payer_phone;
    options->request_payer_email = test_case.request_payer_email;

    payment_request->Init(std::move(client_remote), std::move(method_data),
                          CreateDummyDetails(), std::move(options));

    if (IsSecurePaymentConfirmationEnabled()) {
      bad_message_observer.WaitForBadMessage();
      EXPECT_TRUE(bad_message_observer.got_bad_message());
    } else {
      // The Mojo pipe should remain open, and no bad message should be
      // reported.
      EXPECT_TRUE(payment_request.is_connected());
      EXPECT_FALSE(bad_message_observer.got_bad_message());
    }
  }
}

// Tests that the payment details cannot be updated for a
// "secure-payment-confirmation" request after it has been shown, because the
// dialog displays a snapshot of the details and would not reflect changes made
// while it was visible.
TEST_P(PaymentRequestValidationTest,
       SecurePaymentConfirmationRejectsUpdateWith) {
  mojo::test::BadMessageObserver bad_message_observer;

  mojo::Remote<mojom::PaymentRequest> payment_request;
  base::MakeSelfDeleting<PaymentRequest>(
      CreateMockDelegate(), payment_request.BindNewPipeAndPassReceiver());

  mojo::PendingRemote<mojom::PaymentRequestClient> client_remote;
  auto dummy_receiver = client_remote.InitWithNewPipeAndPassReceiver();

  std::vector<mojom::PaymentMethodDataPtr> method_data;
  method_data.push_back(CreateSpcMethodData());

  payment_request->Init(std::move(client_remote), std::move(method_data),
                        CreateDummyDetails(), mojom::PaymentOptions::New());
  payment_request->Show(/*wait_for_updated_details=*/false,
                        /*had_user_activation=*/true);

  auto updated_details = mojom::PaymentDetails::New();
  updated_details->total = mojom::PaymentItem::New();
  updated_details->total->label = "Total";
  updated_details->total->amount = mojom::PaymentCurrencyAmount::New();
  updated_details->total->amount->currency = "USD";
  updated_details->total->amount->value = "5000.00";
  payment_request->UpdateWith(std::move(updated_details));

  payment_request.FlushForTesting();
  EXPECT_TRUE(bad_message_observer.got_bad_message());
}

// Tests that updateWith() is allowed when resolving the promise passed into
// show() for "secure-payment-confirmation", because that update happens before
// the dialog displays the details.
TEST_P(PaymentRequestValidationTest,
       SecurePaymentConfirmationAllowsUpdateWithForShowPromise) {
  mojo::test::BadMessageObserver bad_message_observer;

  mojo::Remote<mojom::PaymentRequest> payment_request;
  base::MakeSelfDeleting<PaymentRequest>(
      CreateMockDelegate(), payment_request.BindNewPipeAndPassReceiver());

  mojo::PendingRemote<mojom::PaymentRequestClient> client_remote;
  auto dummy_receiver = client_remote.InitWithNewPipeAndPassReceiver();

  std::vector<mojom::PaymentMethodDataPtr> method_data;
  method_data.push_back(CreateSpcMethodData());

  payment_request->Init(std::move(client_remote), std::move(method_data),
                        CreateDummyDetails(), mojom::PaymentOptions::New());
  payment_request->Show(/*wait_for_updated_details=*/true,
                        /*had_user_activation=*/true);

  auto updated_details = mojom::PaymentDetails::New();
  updated_details->total = mojom::PaymentItem::New();
  updated_details->total->label = "Total";
  updated_details->total->amount = mojom::PaymentCurrencyAmount::New();
  updated_details->total->amount->currency = "USD";
  updated_details->total->amount->value = "2.00";
  payment_request->UpdateWith(std::move(updated_details));

  payment_request.FlushForTesting();
  EXPECT_FALSE(bad_message_observer.got_bad_message());
}

// Tests that updateWith() rejects and disconnects when a non-empty `error`
// field is provided while resolving the promise passed into show().
TEST_P(PaymentRequestValidationTest,
       UpdateWithRejectsNonEmptyErrorForShowPromise) {
  mojo::Remote<mojom::PaymentRequest> payment_request;
  base::MakeSelfDeleting<PaymentRequest>(
      CreateMockDelegate(), payment_request.BindNewPipeAndPassReceiver());

  mojo::PendingRemote<mojom::PaymentRequestClient> client_remote;
  auto dummy_receiver = client_remote.InitWithNewPipeAndPassReceiver();

  std::vector<mojom::PaymentMethodDataPtr> method_data;
  auto method = mojom::PaymentMethodData::New();
  method->supported_method = "https://example.test/pay";
  method->stringified_data = "{}";
  method_data.push_back(std::move(method));

  payment_request->Init(std::move(client_remote), std::move(method_data),
                        CreateDummyDetails(), mojom::PaymentOptions::New());
  payment_request->Show(/*wait_for_updated_details=*/true,
                        /*had_user_activation=*/true);

  auto updated_details = mojom::PaymentDetails::New();
  updated_details->total = mojom::PaymentItem::New();
  updated_details->total->label = "Total";
  updated_details->total->amount = mojom::PaymentCurrencyAmount::New();
  updated_details->total->amount->currency = "USD";
  updated_details->total->amount->value = "2.00";
  updated_details->error = "Cannot ship to this address";
  payment_request->UpdateWith(std::move(updated_details));

  payment_request.FlushForTesting();
  EXPECT_FALSE(payment_request.is_connected());
}

// Tests that updateWith() allows a non-empty `error` field when updating
// details after show() has already been initialized.
TEST_P(PaymentRequestValidationTest, UpdateWithAllowsNonEmptyErrorAfterShow) {
  mojo::Remote<mojom::PaymentRequest> payment_request;
  base::MakeSelfDeleting<PaymentRequest>(
      CreateMockDelegate(), payment_request.BindNewPipeAndPassReceiver());

  mojo::PendingRemote<mojom::PaymentRequestClient> client_remote;
  auto dummy_receiver = client_remote.InitWithNewPipeAndPassReceiver();

  std::vector<mojom::PaymentMethodDataPtr> method_data;
  auto method = mojom::PaymentMethodData::New();
  method->supported_method = "https://example.test/pay";
  method->stringified_data = "{}";
  method_data.push_back(std::move(method));

  auto options = mojom::PaymentOptions::New();
  options->request_shipping = true;

  payment_request->Init(std::move(client_remote), std::move(method_data),
                        CreateDummyDetails(), std::move(options));
  payment_request->Show(/*wait_for_updated_details=*/false,
                        /*had_user_activation=*/true);

  auto updated_details = mojom::PaymentDetails::New();
  updated_details->total = mojom::PaymentItem::New();
  updated_details->total->label = "Total";
  updated_details->total->amount = mojom::PaymentCurrencyAmount::New();
  updated_details->total->amount->currency = "USD";
  updated_details->total->amount->value = "2.00";
  updated_details->error = "Cannot ship to this address";
  payment_request->UpdateWith(std::move(updated_details));

  payment_request.FlushForTesting();
  EXPECT_TRUE(payment_request.is_connected());
}

class MockObserverForTest : public PaymentRequest::ObserverForTest {
 public:
  MOCK_METHOD(void, OnErrorDisplayed, (), (override));

  void OnCanMakePaymentCalled() override {}
  void OnCanMakePaymentReturned() override {}
  void OnHasEnrolledInstrumentCalled() override {}
  void OnHasEnrolledInstrumentReturned() override {}
  void OnNotSupportedError() override {}
  void OnConnectionTerminated() override {}
  void OnPayCalled() override {}
  void OnAbortCalled() override {}
  void OnInternalError() override {}
  void OnPaymentRequestStateInitDone(PaymentRequestState* state) override {
    state_ = state->AsWeakPtr();
  }

  base::WeakPtr<PaymentRequestState> state() { return state_; }

  base::WeakPtr<MockObserverForTest> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  base::WeakPtr<PaymentRequestState> state_;
  base::WeakPtrFactory<MockObserverForTest> weak_ptr_factory_{this};
};

// Tests that PaymentRequest handles the case where showing the error message
// synchronously destroys the hosting WebContents (and therefore the
// PaymentRequest itself), which can happen when closing the dialog widget
// shifts activation to an observer that closes the payment window.
TEST_P(PaymentRequestValidationTest,
       CompleteFailWithSynchronousWebContentsDestruction) {
  auto delegate = CreateMockDelegate();
  auto* delegate_ptr = delegate.get();

  mojo::Remote<mojom::PaymentRequest> payment_request;
  PaymentRequest* request = base::MakeSelfDeleting<PaymentRequest>(
      std::move(delegate), payment_request.BindNewPipeAndPassReceiver());
  base::WeakPtr<PaymentRequest> weak_request = request->GetWeakPtr();

  MockObserverForTest mock_observer;
  request->set_observer_for_test(mock_observer.GetWeakPtr());

  mojo::PendingRemote<mojom::PaymentRequestClient> client_remote;
  auto dummy_receiver = client_remote.InitWithNewPipeAndPassReceiver();

  std::vector<mojom::PaymentMethodDataPtr> method_data;
  method_data.push_back(CreateSpcMethodData());

  payment_request->Init(std::move(client_remote), std::move(method_data),
                        CreateDummyDetails(), mojom::PaymentOptions::New());
  payment_request->Show(/*wait_for_updated_details=*/false,
                        /*had_user_activation=*/true);

  // Due to the observer local copy trick, the observer still gets notified
  // even if the PaymentRequest is synchronously destroyed.
  EXPECT_CALL(mock_observer, OnErrorDisplayed()).Times(1);

  EXPECT_CALL(*delegate_ptr, ShowErrorMessage()).WillOnce([this] {
    DeleteContents();
  });

  payment_request->Complete(mojom::PaymentComplete::FAIL);
  payment_request.FlushForTesting();

  // The PaymentRequest was safely destroyed without triggering the UAF.
  EXPECT_FALSE(weak_request);
}

class MockPaymentRequestClient
    : public mojom::PaymentRequestClientInterceptorForTesting {
 public:
  MockPaymentRequestClient() {
    ON_CALL(*this, AllowConnectToSource)
        .WillByDefault(base::test::RunOnceCallbackRepeatedly<3>(true));
  }
  ~MockPaymentRequestClient() override = default;

  mojom::PaymentRequestClient* GetForwardingInterface() override {
    NOTREACHED();
  }

  MOCK_METHOD(void,
              OnPaymentResponse,
              (mojom::PaymentResponsePtr response),
              (override));
  MOCK_METHOD(void,
              OnError,
              (mojom::PaymentErrorReason error,
               const std::string& error_message),
              (override));
  MOCK_METHOD(void,
              AllowConnectToSource,
              (const GURL& url,
               const GURL& url_before_redirects,
               bool did_follow_redirect,
               AllowConnectToSourceCallback callback),
              (override));
  MOCK_METHOD(void, OnComplete, (), (override));
  MOCK_METHOD(void, OnAbort, (bool aborted_successfully), (override));
  MOCK_METHOD(void,
              OnCanMakePayment,
              (mojom::CanMakePaymentQueryResult result),
              (override));
  MOCK_METHOD(void,
              OnHasEnrolledInstrument,
              (mojom::HasEnrolledInstrumentQueryResult result),
              (override));
};

// Tests that OnPaymentResponseAvailable handles synchronous teardown of the
// hosting document / WebContents (and therefore PaymentRequest) during
// ShowProcessingSpinner() without dereferencing freed memory or notifying the
// client.
TEST_P(PaymentRequestValidationTest,
       OnPaymentResponseAvailableWithSynchronousWebContentsDestruction) {
  auto delegate = CreateMockDelegate();
  auto* delegate_ptr = delegate.get();

  mojo::Remote<mojom::PaymentRequest> payment_request;
  PaymentRequest* request = base::MakeSelfDeleting<PaymentRequest>(
      std::move(delegate), payment_request.BindNewPipeAndPassReceiver());
  base::WeakPtr<PaymentRequest> weak_request = request->GetWeakPtr();

  MockPaymentRequestClient mock_client;
  mojo::Receiver<mojom::PaymentRequestClient> client_receiver(&mock_client);

  std::vector<mojom::PaymentMethodDataPtr> method_data;
  method_data.push_back(CreateSpcMethodData());

  payment_request->Init(client_receiver.BindNewPipeAndPassRemote(),
                        std::move(method_data), CreateDummyDetails(),
                        mojom::PaymentOptions::New());
  payment_request.FlushForTesting();
  ASSERT_TRUE(weak_request);

  ON_CALL(*delegate_ptr, IsInteractive()).WillByDefault(testing::Return(true));
  EXPECT_CALL(*delegate_ptr, ShowProcessingSpinner()).WillOnce([this] {
    DeleteContents();
  });
  EXPECT_CALL(mock_client, OnPaymentResponse).Times(0);

  mojom::PaymentResponsePtr response = mojom::PaymentResponse::New();
  response->method_name = "https://a.com";
  response->stringified_details = "{}";
  response->payer = mojom::PayerDetail::New();
  request->OnPaymentResponseAvailable(std::move(response));
  client_receiver.FlushForTesting();

  EXPECT_FALSE(weak_request);
}

INSTANTIATE_TEST_SUITE_P(All, PaymentRequestValidationTest, testing::Bool());

class PaymentRequestLifecycleTest : public PaymentRequestTestBase {
 protected:
  PaymentRequest* CreatePaymentRequest() {
    PaymentRequest* request = base::MakeSelfDeleting<PaymentRequest>(
        CreateMockDelegate(), payment_request_.BindNewPipeAndPassReceiver());
    request->set_observer_for_test(observer_.GetWeakPtr());
    return request;
  }

  void Init() {
    mojo::PendingRemote<mojom::PaymentRequestClient> client_remote;
    client_receivers_.push_back(client_remote.InitWithNewPipeAndPassReceiver());
    InitWithClient(std::move(client_remote));
  }

  void InitWithClient(
      mojo::PendingRemote<mojom::PaymentRequestClient> client_remote) {
    std::vector<mojom::PaymentMethodDataPtr> method_data;
    auto method = mojom::PaymentMethodData::New();
    method->supported_method = "https://example.test/pay";
    method->stringified_data = "{}";
    method_data.push_back(std::move(method));

    payment_request_->Init(std::move(client_remote), std::move(method_data),
                           CreateDummyDetails(), mojom::PaymentOptions::New());
  }

  void Show() {
    payment_request_->Show(/*wait_for_updated_details=*/false,
                           /*had_user_activation=*/true);
  }

  void FinishAppDiscovery() {
    ASSERT_TRUE(FlushAndIsConnected());
    PaymentRequestTestBase::FinishAppDiscovery(observer_.state().get(),
                                               "https://example.test/pay");
    ASSERT_TRUE(FlushAndIsConnected());
  }

  bool FlushAndIsConnected() {
    payment_request_.FlushForTesting();
    return payment_request_.is_connected();
  }

  testing::NiceMock<MockObserverForTest> observer_;
  mojo::Remote<mojom::PaymentRequest> payment_request_;
  std::vector<mojo::PendingReceiver<mojom::PaymentRequestClient>>
      client_receivers_;
};

// Positive control for the tests below, which rely on show() alone keeping the
// connection open while the payment apps are still being looked up.
TEST_F(PaymentRequestLifecycleTest, InitThenShowStaysConnected) {
  PaymentRequest* request = CreatePaymentRequest();
  Init();
  ASSERT_TRUE(FlushAndIsConnected());
  EXPECT_FALSE(request->skipped_payment_request_ui());

  Show();
  ASSERT_TRUE(FlushAndIsConnected());
  EXPECT_FALSE(request->skipped_payment_request_ui());
}

TEST_F(PaymentRequestLifecycleTest, InitTwiceDisconnects) {
  CreatePaymentRequest();
  Init();
  ASSERT_TRUE(FlushAndIsConnected());

  Init();
  EXPECT_FALSE(FlushAndIsConnected());
}

TEST_F(PaymentRequestLifecycleTest, ShowWithoutInitDisconnects) {
  CreatePaymentRequest();
  Show();
  EXPECT_FALSE(FlushAndIsConnected());
}

TEST_F(PaymentRequestLifecycleTest, ShowTwiceDisconnects) {
  CreatePaymentRequest();
  Init();
  Show();
  ASSERT_TRUE(FlushAndIsConnected());

  Show();
  EXPECT_FALSE(FlushAndIsConnected());
}

TEST_F(PaymentRequestLifecycleTest, InitAfterShowDisconnects) {
  CreatePaymentRequest();
  Init();
  Show();
  ASSERT_TRUE(FlushAndIsConnected());

  Init();
  EXPECT_FALSE(FlushAndIsConnected());
}

TEST_F(PaymentRequestLifecycleTest, OnUserCancelledDefaultsToUserCancel) {
  PaymentRequest* request = CreatePaymentRequest();
  testing::NiceMock<MockPaymentRequestClient> client;
  mojo::Receiver<mojom::PaymentRequestClient> client_receiver{&client};
  EXPECT_CALL(client, OnError(mojom::PaymentErrorReason::USER_CANCEL,
                              errors::kUserCancelled))
      .Times(1);
  InitWithClient(client_receiver.BindNewPipeAndPassRemote());
  Show();
  ASSERT_TRUE(FlushAndIsConnected());

  request->OnUserCancelled();
  client_receiver.FlushForTesting();
  EXPECT_FALSE(FlushAndIsConnected());
}

TEST_F(PaymentRequestLifecycleTest, OnUserCancelledForwardsAppErrorMessage) {
  PaymentRequest* request = CreatePaymentRequest();
  testing::NiceMock<MockPaymentRequestClient> client;
  mojo::Receiver<mojom::PaymentRequestClient> client_receiver{&client};
  EXPECT_CALL(client, OnError(mojom::PaymentErrorReason::PAYMENT_APP_ERROR,
                              "App declined"))
      .Times(1);
  InitWithClient(client_receiver.BindNewPipeAndPassRemote());
  Show();
  ASSERT_TRUE(FlushAndIsConnected());

  request->OnPaymentResponseError(
      mojom::PaymentEventResponseType::PAYMENT_EVENT_INTERNAL_ERROR,
      "App declined");
  request->OnUserCancelled();
  client_receiver.FlushForTesting();
  EXPECT_FALSE(FlushAndIsConnected());
}

TEST_F(PaymentRequestLifecycleTest,
       OnUserCancelledAfterCompleteFailForwardsAppError) {
  PaymentRequest* request = CreatePaymentRequest();
  testing::NiceMock<MockPaymentRequestClient> client;
  mojo::Receiver<mojom::PaymentRequestClient> client_receiver{&client};
  EXPECT_CALL(client, OnError(mojom::PaymentErrorReason::PAYMENT_APP_ERROR,
                              "App declined"))
      .Times(1);
  InitWithClient(client_receiver.BindNewPipeAndPassRemote());
  Show();
  ASSERT_TRUE(FlushAndIsConnected());

  request->OnPaymentResponseError(
      mojom::PaymentEventResponseType::PAYMENT_EVENT_INTERNAL_ERROR,
      "App declined");
  payment_request_->Complete(mojom::PaymentComplete::FAIL);
  ASSERT_TRUE(FlushAndIsConnected());

  request->OnUserCancelled();
  client_receiver.FlushForTesting();
  EXPECT_FALSE(FlushAndIsConnected());
}

TEST_F(PaymentRequestLifecycleTest,
       OnUserCancelledFallsBackToUserCancelledMessageOnEmptyAppError) {
  PaymentRequest* request = CreatePaymentRequest();
  testing::NiceMock<MockPaymentRequestClient> client;
  mojo::Receiver<mojom::PaymentRequestClient> client_receiver{&client};
  EXPECT_CALL(client, OnError(mojom::PaymentErrorReason::PAYMENT_APP_ERROR,
                              errors::kUserCancelled))
      .Times(1);
  InitWithClient(client_receiver.BindNewPipeAndPassRemote());
  Show();
  ASSERT_TRUE(FlushAndIsConnected());

  request->OnPaymentResponseError(
      mojom::PaymentEventResponseType::PAYMENT_EVENT_INTERNAL_ERROR, "");
  request->OnUserCancelled();
  client_receiver.FlushForTesting();
  EXPECT_FALSE(FlushAndIsConnected());
}

TEST_F(PaymentRequestLifecycleTest, InitBailoutRecordsInitiatedFunnelStep) {
  base::HistogramTester histogram_tester;
  CreatePaymentRequest();
  mojo::PendingRemote<mojom::PaymentRequestClient> client_remote;
  auto dummy_receiver = client_remote.InitWithNewPipeAndPassReceiver();

  payment_request_->Init(std::move(client_remote),
                         /*method_data=*/{}, CreateDummyDetails(),
                         mojom::PaymentOptions::New());
  EXPECT_FALSE(FlushAndIsConnected());
  histogram_tester.ExpectBucketCount(
      "PaymentRequest.CheckoutFunnel",
      JourneyLogger::CheckoutFunnelStep::kInitiated, 1);
}

TEST_F(PaymentRequestLifecycleTest,
       InitBailoutInCrossSiteIframeRecordsCrossSiteEvent) {
  base::HistogramTester histogram_tester;
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(main_rfh())
          ->AppendChild("cross_site_iframe");
  const GURL iframe_url("https://b.com");
  subframe = content::NavigationSimulator::NavigateAndCommitFromDocument(
      iframe_url, subframe);

  auto delegate = CreateMockDelegate();
  ON_CALL(*delegate, GetRenderFrameHost())
      .WillByDefault(testing::Return(subframe));
  ON_CALL(*delegate, GetLastCommittedURL())
      .WillByDefault(testing::ReturnRef(iframe_url));

  mojo::Remote<mojom::PaymentRequest> payment_request;
  base::MakeSelfDeleting<PaymentRequest>(
      std::move(delegate), payment_request.BindNewPipeAndPassReceiver());
  mojo::PendingRemote<mojom::PaymentRequestClient> client_remote;
  auto dummy_receiver = client_remote.InitWithNewPipeAndPassReceiver();

  payment_request->Init(std::move(client_remote),
                        /*method_data=*/{}, CreateDummyDetails(),
                        mojom::PaymentOptions::New());
  payment_request.FlushForTesting();
  EXPECT_FALSE(payment_request.is_connected());

  std::vector<base::Bucket> buckets =
      histogram_tester.GetAllSamples("PaymentRequest.Events2");
  ASSERT_EQ(1u, buckets.size());
  EXPECT_NE(0, buckets[0].min &
                   static_cast<int>(
                       JourneyLogger::Event2::kInitiatedInCrossSiteIframe));
}

TEST_F(PaymentRequestLifecycleTest, ShowWithoutInitDoesNotRecordShowCalled) {
  base::HistogramTester histogram_tester;
  CreatePaymentRequest();
  Show();
  EXPECT_FALSE(FlushAndIsConnected());
  histogram_tester.ExpectBucketCount(
      "PaymentRequest.CheckoutFunnel",
      JourneyLogger::CheckoutFunnelStep::kShowCalled, 0);
}

TEST_F(PaymentRequestLifecycleTest, ShowTwiceRecordsShowCalledOnce) {
  base::HistogramTester histogram_tester;
  CreatePaymentRequest();
  Init();
  Show();
  ASSERT_TRUE(FlushAndIsConnected());

  Show();
  EXPECT_FALSE(FlushAndIsConnected());
  histogram_tester.ExpectBucketCount(
      "PaymentRequest.CheckoutFunnel",
      JourneyLogger::CheckoutFunnelStep::kShowCalled, 1);
}

TEST_F(PaymentRequestLifecycleTest,
       ShowWhileAnotherUiShowingRecordsShowCalled) {
  base::HistogramTester histogram_tester;
  auto other_delegate = CreateMockDelegate();
  std::unique_ptr<PaymentRequestDisplayManager::DisplayHandle> other_ui =
      display_manager_.TryShow(other_delegate->GetContentWeakPtr());
  ASSERT_TRUE(other_ui);

  CreatePaymentRequest();
  testing::NiceMock<MockPaymentRequestClient> client;
  mojo::Receiver<mojom::PaymentRequestClient> client_receiver{&client};
  EXPECT_CALL(client, OnError(mojom::PaymentErrorReason::ALREADY_SHOWING,
                              errors::kAnotherUiShowing))
      .Times(1);
  InitWithClient(client_receiver.BindNewPipeAndPassRemote());

  Show();
  EXPECT_FALSE(FlushAndIsConnected());
  client_receiver.FlushForTesting();
  histogram_tester.ExpectBucketCount(
      "PaymentRequest.CheckoutFunnel",
      JourneyLogger::CheckoutFunnelStep::kShowCalled, 1);
}

TEST_F(PaymentRequestLifecycleTest, AllowedActivationlessShowIsRecorded) {
  base::HistogramTester histogram_tester;
  PaymentRequest* first_request = CreatePaymentRequest();
  Init();

  payment_request_->Show(/*wait_for_updated_details=*/false,
                         /*had_user_activation=*/false);
  ASSERT_TRUE(FlushAndIsConnected());
  histogram_tester.ExpectBucketCount(
      "PaymentRequest.CheckoutFunnel",
      JourneyLogger::CheckoutFunnelStep::kShowCalled, 1);

  first_request->OnUserCancelled();
  ASSERT_FALSE(FlushAndIsConnected());

  payment_request_.reset();
  CreatePaymentRequest();
  testing::NiceMock<MockPaymentRequestClient> client;
  mojo::Receiver<mojom::PaymentRequestClient> client_receiver{&client};
  EXPECT_CALL(client,
              OnError(mojom::PaymentErrorReason::USER_ACTIVATION_REQUIRED,
                      errors::kCannotShowWithoutUserActivation))
      .Times(1);
  InitWithClient(client_receiver.BindNewPipeAndPassRemote());

  payment_request_->Show(/*wait_for_updated_details=*/false,
                         /*had_user_activation=*/false);
  EXPECT_FALSE(FlushAndIsConnected());
  client_receiver.FlushForTesting();
  histogram_tester.ExpectBucketCount(
      "PaymentRequest.CheckoutFunnel",
      JourneyLogger::CheckoutFunnelStep::kShowCalled, 2);
}

// A show() without user activation that is rejected for being in a background
// tab still uses up the tab's only activationless show.
TEST_F(PaymentRequestLifecycleTest,
       ActivationlessShowRejectedInBackgroundTabIsRecorded) {
  base::HistogramTester histogram_tester;
  auto background_delegate = CreateMockDelegate();
  ON_CALL(*background_delegate, IsBrowserWindowActive())
      .WillByDefault(testing::Return(false));
  base::MakeSelfDeleting<PaymentRequest>(
      std::move(background_delegate),
      payment_request_.BindNewPipeAndPassReceiver());
  testing::NiceMock<MockPaymentRequestClient> background_client;
  mojo::Receiver<mojom::PaymentRequestClient> background_client_receiver{
      &background_client};
  EXPECT_CALL(background_client, OnError(mojom::PaymentErrorReason::USER_CANCEL,
                                         errors::kCannotShowInBackgroundTab))
      .Times(1);
  InitWithClient(background_client_receiver.BindNewPipeAndPassRemote());

  payment_request_->Show(/*wait_for_updated_details=*/false,
                         /*had_user_activation=*/false);
  ASSERT_FALSE(FlushAndIsConnected());
  background_client_receiver.FlushForTesting();

  payment_request_.reset();
  CreatePaymentRequest();
  testing::NiceMock<MockPaymentRequestClient> client;
  mojo::Receiver<mojom::PaymentRequestClient> client_receiver{&client};
  EXPECT_CALL(client,
              OnError(mojom::PaymentErrorReason::USER_ACTIVATION_REQUIRED,
                      errors::kCannotShowWithoutUserActivation))
      .Times(1);
  InitWithClient(client_receiver.BindNewPipeAndPassRemote());

  payment_request_->Show(/*wait_for_updated_details=*/false,
                         /*had_user_activation=*/false);
  EXPECT_FALSE(FlushAndIsConnected());
  client_receiver.FlushForTesting();
  histogram_tester.ExpectBucketCount(
      "PaymentRequest.CheckoutFunnel",
      JourneyLogger::CheckoutFunnelStep::kShowCalled, 2);
}

// Ensures that PaymentRequest stays connected when UpdateWith() is called after
// Complete() with kPaymentRequestRejectPostCompleteCalls disabled.
TEST_F(PaymentRequestLifecycleTest, UpdateWithAfterCompleteStaysConnected) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndDisableFeature(
      blink::features::kPaymentRequestRejectPostCompleteCalls);

  CreatePaymentRequest();
  Init();
  Show();
  ASSERT_TRUE(FlushAndIsConnected());

  payment_request_->Complete(mojom::PaymentComplete::FAIL);
  ASSERT_TRUE(FlushAndIsConnected());

  auto updated_details = mojom::PaymentDetails::New();
  updated_details->total = mojom::PaymentItem::New();
  updated_details->total->label = "Total";
  updated_details->total->amount = mojom::PaymentCurrencyAmount::New();
  updated_details->total->amount->currency = "USD";
  updated_details->total->amount->value = "2.00";
  payment_request_->UpdateWith(std::move(updated_details));
  EXPECT_TRUE(FlushAndIsConnected());
}

TEST_F(PaymentRequestLifecycleTest, InitAfterCompleteDisconnects) {
  base::test::ScopedFeatureList scoped_features(
      blink::features::kPaymentRequestRejectPostCompleteCalls);
  CreatePaymentRequest();
  Init();
  Show();
  FinishAppDiscovery();
  payment_request_->Complete(mojom::PaymentComplete::FAIL);
  ASSERT_TRUE(FlushAndIsConnected());

  Init();
  EXPECT_FALSE(FlushAndIsConnected());
}

TEST_F(PaymentRequestLifecycleTest, ShowAfterCompleteDisconnects) {
  base::test::ScopedFeatureList scoped_features(
      blink::features::kPaymentRequestRejectPostCompleteCalls);
  CreatePaymentRequest();
  Init();
  Show();
  FinishAppDiscovery();
  payment_request_->Complete(mojom::PaymentComplete::FAIL);
  ASSERT_TRUE(FlushAndIsConnected());

  Show();
  EXPECT_FALSE(FlushAndIsConnected());
}

TEST_F(PaymentRequestLifecycleTest, LateAppDiscoveryAfterCompleteIsIgnored) {
  base::test::ScopedFeatureList scoped_features(
      blink::features::kPaymentRequestRejectPostCompleteCalls);
  CreatePaymentRequest();
  Init();
  Show();
  ASSERT_TRUE(FlushAndIsConnected());

  payment_request_->Complete(mojom::PaymentComplete::FAIL);
  ASSERT_TRUE(FlushAndIsConnected());

  FinishAppDiscovery();
  payment_request_->CanMakePayment();
  EXPECT_FALSE(FlushAndIsConnected());
}

struct MojoCallCase {
  const char* name;
  void (*invoke)(mojom::PaymentRequest*);
};

// Parameterized lifecycle tests for PaymentRequest methods that are only valid
// after Show() (e.g., UpdateWith, Retry).
class PaymentRequestCallsRequiringShowTest
    : public PaymentRequestLifecycleTest,
      public testing::WithParamInterface<MojoCallCase> {
 protected:
  void InvokeCallRequiringShow() { GetParam().invoke(payment_request_.get()); }
};

TEST_P(PaymentRequestCallsRequiringShowTest, DisconnectsEarlyCallBeforeInit) {
  CreatePaymentRequest();
  InvokeCallRequiringShow();
  EXPECT_FALSE(FlushAndIsConnected());
}

TEST_P(PaymentRequestCallsRequiringShowTest, DisconnectsEarlyCallTo) {
  testing::StrictMock<MockPaymentRequestClient> client;
  EXPECT_CALL(client, AllowConnectToSource).Times(testing::AnyNumber());
  mojo::Receiver<mojom::PaymentRequestClient> client_receiver{&client};
  CreatePaymentRequest();
  InitWithClient(client_receiver.BindNewPipeAndPassRemote());
  ASSERT_TRUE(FlushAndIsConnected());

  InvokeCallRequiringShow();
  EXPECT_FALSE(FlushAndIsConnected());
  client_receiver.FlushForTesting();
}

// Verifies that calling each Show()-requiring method after Show() does not
// disconnect the pipe, ensuring none of the test inputs (such as Retry's
// PaymentValidationErrors) trigger a secondary argument-validation rejection.
TEST_P(PaymentRequestCallsRequiringShowTest, AcceptedAfterShow) {
  testing::NiceMock<MockPaymentRequestClient> client;
  mojo::Receiver<mojom::PaymentRequestClient> client_receiver{&client};
  EXPECT_CALL(client, OnError).Times(0);
  CreatePaymentRequest();
  InitWithClient(client_receiver.BindNewPipeAndPassRemote());
  Show();
  ASSERT_TRUE(FlushAndIsConnected());

  InvokeCallRequiringShow();
  EXPECT_TRUE(FlushAndIsConnected());
  client_receiver.FlushForTesting();
}

// Ensures that calls requiring Show() disconnect after Complete() with
// kPaymentRequestRejectPostCompleteCalls enabled.
TEST_P(PaymentRequestCallsRequiringShowTest, DisconnectsAfterComplete) {
  base::test::ScopedFeatureList scoped_features(
      blink::features::kPaymentRequestRejectPostCompleteCalls);
  CreatePaymentRequest();
  Init();
  Show();
  payment_request_->Complete(mojom::PaymentComplete::FAIL);
  ASSERT_TRUE(FlushAndIsConnected());

  InvokeCallRequiringShow();
  EXPECT_FALSE(FlushAndIsConnected());
}

INSTANTIATE_TEST_SUITE_P(
    All,
    PaymentRequestCallsRequiringShowTest,
    testing::Values(
        MojoCallCase{.name = "UpdateWith",
                     .invoke =
                         [](mojom::PaymentRequest* request) {
                           auto details = mojom::PaymentDetails::New();
                           details->total = mojom::PaymentItem::New();
                           details->total->label = "Total";
                           details->total->amount =
                               mojom::PaymentCurrencyAmount::New();
                           details->total->amount->currency = "USD";
                           details->total->amount->value = "2.00";
                           request->UpdateWith(std::move(details));
                         }},
        MojoCallCase{.name = "Retry",
                     .invoke =
                         [](mojom::PaymentRequest* request) {
                           request->Retry(mojom::PaymentValidationErrors::New(
                               /*error=*/"", mojom::PayerErrors::New(),
                               mojom::AddressErrors::New()));
                         }},
        MojoCallCase{.name = "OnPaymentDetailsNotUpdated",
                     .invoke =
                         [](mojom::PaymentRequest* request) {
                           request->OnPaymentDetailsNotUpdated();
                         }},
        MojoCallCase{
            .name = "Abort",
            .invoke = [](mojom::PaymentRequest* request) { request->Abort(); }},
        MojoCallCase{.name = "Complete",
                     .invoke =
                         [](mojom::PaymentRequest* request) {
                           request->Complete(mojom::PaymentComplete::FAIL);
                         }}),
    [](const testing::TestParamInfo<MojoCallCase>& info) {
      return info.param.name;
    });

// Parameterized lifecycle tests for PaymentRequest methods that require Init()
// and are valid both before and after Show() (e.g., CanMakePayment).
class PaymentRequestCallsRequiringInitTest
    : public PaymentRequestLifecycleTest,
      public testing::WithParamInterface<MojoCallCase> {
 protected:
  void InvokeCallRequiringInit() { GetParam().invoke(payment_request_.get()); }
};

TEST_P(PaymentRequestCallsRequiringInitTest, DisconnectsBeforeInit) {
  CreatePaymentRequest();
  InvokeCallRequiringInit();
  EXPECT_FALSE(FlushAndIsConnected());
}

TEST_P(PaymentRequestCallsRequiringInitTest, AcceptedAfterInit) {
  testing::NiceMock<MockPaymentRequestClient> client;
  mojo::Receiver<mojom::PaymentRequestClient> client_receiver{&client};
  EXPECT_CALL(client, OnError).Times(0);
  CreatePaymentRequest();
  InitWithClient(client_receiver.BindNewPipeAndPassRemote());
  ASSERT_TRUE(FlushAndIsConnected());

  InvokeCallRequiringInit();
  EXPECT_TRUE(FlushAndIsConnected());
  client_receiver.FlushForTesting();
}

TEST_P(PaymentRequestCallsRequiringInitTest, AcceptedAfterShow) {
  testing::NiceMock<MockPaymentRequestClient> client;
  mojo::Receiver<mojom::PaymentRequestClient> client_receiver{&client};
  EXPECT_CALL(client, OnError).Times(0);
  CreatePaymentRequest();
  InitWithClient(client_receiver.BindNewPipeAndPassRemote());
  Show();
  ASSERT_TRUE(FlushAndIsConnected());

  InvokeCallRequiringInit();
  EXPECT_TRUE(FlushAndIsConnected());
  client_receiver.FlushForTesting();
}

// Ensures that calls requiring Init() disconnect after Complete() with
// kPaymentRequestRejectPostCompleteCalls enabled.
TEST_P(PaymentRequestCallsRequiringInitTest, DisconnectsAfterComplete) {
  base::test::ScopedFeatureList scoped_features(
      blink::features::kPaymentRequestRejectPostCompleteCalls);
  CreatePaymentRequest();
  Init();
  Show();
  payment_request_->Complete(mojom::PaymentComplete::FAIL);
  ASSERT_TRUE(FlushAndIsConnected());

  InvokeCallRequiringInit();
  EXPECT_FALSE(FlushAndIsConnected());
}

INSTANTIATE_TEST_SUITE_P(
    All,
    PaymentRequestCallsRequiringInitTest,
    testing::Values(MojoCallCase{.name = "CanMakePayment",
                                 .invoke =
                                     [](mojom::PaymentRequest* request) {
                                       request->CanMakePayment();
                                     }},
                    MojoCallCase{.name = "HasEnrolledInstrument",
                                 .invoke =
                                     [](mojom::PaymentRequest* request) {
                                       request->HasEnrolledInstrument();
                                     }}),
    [](const testing::TestParamInfo<MojoCallCase>& info) {
      return info.param.name;
    });

// Pins down the places where PaymentRequest treats a Secure Payment
// Confirmation (SPC) request differently from a normal PaymentRequest (PR)
// request. Each rule has one test per flow. If one of these tests fails, an SPC
// rule has changed, which must only happen on purpose.
class PaymentRequestFlowRulesTest : public PaymentRequestTestBase {
 protected:
  PaymentRequestFlowRulesTest() {
    scoped_features_.InitAndEnableFeature(
        ::features::kSecurePaymentConfirmation);
  }

  static std::vector<mojom::PaymentMethodDataPtr> PaymentRequestMethodData() {
    std::vector<mojom::PaymentMethodDataPtr> method_data;
    auto method = mojom::PaymentMethodData::New();
    method->supported_method = "https://example.test/pay";
    method->stringified_data = "{}";
    method_data.push_back(std::move(method));
    return method_data;
  }

  static std::vector<mojom::PaymentMethodDataPtr>
  SecurePaymentConfirmationMethodData() {
    std::vector<mojom::PaymentMethodDataPtr> method_data;
    method_data.push_back(CreateValidSpcMethodData());
    return method_data;
  }

  // Creates a request with `delegate`, bound to `payment_request_`. Returns a
  // weak pointer, because the request deletes itself.
  base::WeakPtr<PaymentRequest> CreateRequest(
      std::unique_ptr<MockContentPaymentRequestDelegate> delegate) {
    return base::MakeSelfDeleting<PaymentRequest>(
               std::move(delegate),
               payment_request_.BindNewPipeAndPassReceiver())
        ->GetWeakPtr();
  }

  // Calls Init() with `method_data`, with `client_` as the client.
  void Init(std::vector<mojom::PaymentMethodDataPtr> method_data) {
    payment_request_->Init(client_receiver_.BindNewPipeAndPassRemote(),
                           std::move(method_data), CreateDummyDetails(),
                           mojom::PaymentOptions::New());
  }

  // Creates a request for `method_data`, then calls Init(), Show() and
  // UpdateWith() with a total of `new_total`, in that order, and flushes. The
  // three calls are sent together, so the request is still showing when
  // UpdateWith() arrives. Returns the request, which is null if it was torn
  // down.
  base::WeakPtr<PaymentRequest> ShowThenUpdateWith(
      std::vector<mojom::PaymentMethodDataPtr> method_data,
      const std::string& new_total) {
    base::WeakPtr<PaymentRequest> request = CreateRequest(CreateMockDelegate());
    Init(std::move(method_data));
    payment_request_->Show(/*wait_for_updated_details=*/false,
                           /*had_user_activation=*/true);
    auto details = mojom::PaymentDetails::New();
    details->total = mojom::PaymentItem::New();
    details->total->label = "Total";
    details->total->amount = mojom::PaymentCurrencyAmount::New();
    details->total->amount->currency = "USD";
    details->total->amount->value = new_total;
    payment_request_->UpdateWith(std::move(details));
    payment_request_.FlushForTesting();
    return request;
  }

  // Turns the kCanMakePaymentEnabled pref off, then creates a request for
  // `method_data` and inits it. Service worker payment apps are turned off
  // first, so that the SPC app factory is the only factory. The mock delegate
  // has no authenticator, so that factory finishes synchronously without
  // creating an app, and the list of payment apps is final, and empty, once
  // Init() is done. Stores the request in `request_` and returns the delegate.
  MockContentPaymentRequestDelegate& InitWithPrefDisabled(
      std::vector<mojom::PaymentMethodDataPtr> method_data) {
    app_factory_features_.InitAndDisableFeature(
        ::features::kServiceWorkerPaymentApps);
    pref_service_.SetBoolean(kCanMakePaymentEnabled, false);
    std::unique_ptr<MockContentPaymentRequestDelegate> delegate =
        CreateMockDelegate();
    MockContentPaymentRequestDelegate& delegate_ref = *delegate;
    request_ = CreateRequest(std::move(delegate));
    Init(std::move(method_data));
    payment_request_.FlushForTesting();
    return delegate_ref;
  }

  // Calls canMakePayment() and returns the answer.
  mojom::CanMakePaymentQueryResult CanMakePayment() {
    base::test::TestFuture<mojom::CanMakePaymentQueryResult> future;
    ON_CALL(client_, OnCanMakePayment)
        .WillByDefault(base::test::InvokeFuture(future));
    payment_request_->CanMakePayment();
    return future.Take();
  }

  // Calls hasEnrolledInstrument() and returns the answer.
  mojom::HasEnrolledInstrumentQueryResult HasEnrolledInstrument() {
    base::test::TestFuture<mojom::HasEnrolledInstrumentQueryResult> future;
    ON_CALL(client_, OnHasEnrolledInstrument)
        .WillByDefault(base::test::InvokeFuture(future));
    payment_request_->HasEnrolledInstrument();
    return future.Take();
  }

  base::test::ScopedFeatureList scoped_features_;
  base::test::ScopedFeatureList app_factory_features_;
  base::WeakPtr<PaymentRequest> request_;
  mojo::Remote<mojom::PaymentRequest> payment_request_;
  testing::NiceMock<MockPaymentRequestClient> client_;
  mojo::Receiver<mojom::PaymentRequestClient> client_receiver_{&client_};
};

// PR accepts updateWith() after the payment details are initialized.
TEST_F(PaymentRequestFlowRulesTest,
       PaymentRequestAcceptsUpdateWithAfterDetailsInitialized) {
  mojo::test::BadMessageObserver bad_message_observer;

  base::WeakPtr<PaymentRequest> request =
      ShowThenUpdateWith(PaymentRequestMethodData(), "5000.00");

  EXPECT_FALSE(bad_message_observer.got_bad_message());
  // The PR payment app lookup doesn't finish in this test, so the request
  // stays alive and showing.
  ASSERT_TRUE(request);
  EXPECT_EQ("5000.00", request->spec()->details().total->amount->value);
}

// SPC rejects updateWith() after the payment details are initialized. The SPC
// dialog shows a snapshot of the details and doesn't refresh, so otherwise the
// amount could change after the user has seen it.
TEST_F(PaymentRequestFlowRulesTest,
       SecurePaymentConfirmationRejectsUpdateWithAfterDetailsInitialized) {
  mojo::test::BadMessageObserver bad_message_observer;

  base::WeakPtr<PaymentRequest> request =
      ShowThenUpdateWith(SecurePaymentConfirmationMethodData(), "5000.00");

  // Check the message, so that a bad message from Init() or Show() can't make
  // this pass.
  ASSERT_TRUE(bad_message_observer.got_bad_message());
  EXPECT_EQ(errors::kSecurePaymentConfirmationUpdateWithNotAllowed,
            bad_message_observer.WaitForBadMessage());
  EXPECT_FALSE(request);
}

// With the kCanMakePaymentEnabled pref off, PR doesn't check its payment apps
// and canMakePayment() always answers true, so the site can't learn whether the
// user can pay. It records that the pref blocked the call.
TEST_F(PaymentRequestFlowRulesTest,
       PaymentRequestCanMakePaymentIsTrueWithPrefDisabled) {
  base::HistogramTester histogram_tester;
  InitWithPrefDisabled(PaymentRequestMethodData());

  EXPECT_EQ(mojom::CanMakePaymentQueryResult::CAN_MAKE_PAYMENT,
            CanMakePayment());
  histogram_tester.ExpectUniqueSample(
      "PaymentRequest.CanMakePayment.CallAllowedByPref", false, 1);
}

// SPC's canMakePayment() is only feature detection and doesn't talk to payment
// apps, so it ignores the kCanMakePaymentEnabled pref.
TEST_F(PaymentRequestFlowRulesTest,
       SecurePaymentConfirmationCanMakePaymentIgnoresPref) {
  base::HistogramTester histogram_tester;
  MockContentPaymentRequestDelegate& delegate =
      InitWithPrefDisabled(SecurePaymentConfirmationMethodData());
  EXPECT_CALL(delegate, GetPrefService()).Times(0);

  // The answer comes from the payment apps. There is no SPC app, because the
  // mock delegate has no authenticator, so the answer is "false". With the pref
  // applied, it would have been "true".
  EXPECT_EQ(mojom::CanMakePaymentQueryResult::CANNOT_MAKE_PAYMENT,
            CanMakePayment());
  histogram_tester.ExpectTotalCount(
      "PaymentRequest.CanMakePayment.CallAllowedByPref", 0);
}

// With the kCanMakePaymentEnabled pref off, PR doesn't check its payment apps
// and hasEnrolledInstrument() always answers false. It records that the pref
// blocked the call.
TEST_F(PaymentRequestFlowRulesTest,
       PaymentRequestHasEnrolledInstrumentIsFalseWithPrefDisabled) {
  base::HistogramTester histogram_tester;
  InitWithPrefDisabled(PaymentRequestMethodData());
  // Make the state answer "true" even though there are no apps, so that the
  // "false" answer can only come from the pref.
  ASSERT_TRUE(request_);
  request_->state()->SetCanMakePaymentEvenWithoutApps();

  EXPECT_EQ(mojom::HasEnrolledInstrumentQueryResult::HAS_NO_ENROLLED_INSTRUMENT,
            HasEnrolledInstrument());
  histogram_tester.ExpectUniqueSample(
      "PaymentRequest.HasEnrolledInstrument.CallAllowedByPref", false, 1);
}

// SPC's hasEnrolledInstrument() is only feature detection and doesn't talk to
// payment apps, so it ignores the kCanMakePaymentEnabled pref.
TEST_F(PaymentRequestFlowRulesTest,
       SecurePaymentConfirmationHasEnrolledInstrumentIgnoresPref) {
  base::HistogramTester histogram_tester;
  MockContentPaymentRequestDelegate& delegate =
      InitWithPrefDisabled(SecurePaymentConfirmationMethodData());
  EXPECT_CALL(delegate, GetPrefService()).Times(0);
  // Make the state answer "true" even though there are no apps. With the pref
  // applied, the answer would have been "false".
  ASSERT_TRUE(request_);
  request_->state()->SetCanMakePaymentEvenWithoutApps();

  EXPECT_EQ(mojom::HasEnrolledInstrumentQueryResult::HAS_ENROLLED_INSTRUMENT,
            HasEnrolledInstrument());
  histogram_tester.ExpectTotalCount(
      "PaymentRequest.HasEnrolledInstrument.CallAllowedByPref", 0);
}

class PaymentRequestDiscardTest : public PaymentRequestTestBase {
 protected:
  PaymentRequestDiscardTest() {
    scoped_features_.InitAndEnableFeature(::features::kWebContentsDiscard);
  }

  std::vector<mojom::PaymentMethodDataPtr> CreateDummyMethodData() {
    std::vector<mojom::PaymentMethodDataPtr> method_data;
    auto method = mojom::PaymentMethodData::New();
    method->supported_method = "https://a.com";
    method->stringified_data = "{}";
    method_data.push_back(std::move(method));
    return method_data;
  }

 private:
  base::test::ScopedFeatureList scoped_features_;
};

// Tests that discarding the hosting WebContents under kWebContentsDiscard
// immediately destroys the PaymentRequest, closes its dialog, and records
// kAbortedOther.
TEST_F(PaymentRequestDiscardTest, WasDiscardedDestroysPaymentRequest) {
  base::HistogramTester histogram_tester;
  auto delegate = CreateMockDelegate();
  auto* delegate_ptr = delegate.get();

  mojo::Remote<mojom::PaymentRequest> payment_request;
  PaymentRequest* request = base::MakeSelfDeleting<PaymentRequest>(
      std::move(delegate), payment_request.BindNewPipeAndPassReceiver());
  base::WeakPtr<PaymentRequest> weak_request = request->GetWeakPtr();

  mojo::PendingRemote<mojom::PaymentRequestClient> client_remote;
  auto dummy_receiver = client_remote.InitWithNewPipeAndPassReceiver();

  payment_request->Init(std::move(client_remote), CreateDummyMethodData(),
                        CreateDummyDetails(), mojom::PaymentOptions::New());
  payment_request.FlushForTesting();
  ASSERT_TRUE(weak_request);

  EXPECT_CALL(*delegate_ptr, CloseDialog()).Times(1);

  web_contents()->Discard(base::NullCallback());

  EXPECT_FALSE(weak_request);
  histogram_tester.ExpectUniqueSample("PaymentRequest.Outcome",
                                      PaymentRequestOutcome::kAbortedOther, 1);
}

// Tests that initializing a PaymentRequest on an already-discarded WebContents
// immediately tears it down instead of keeping a zombie request alive.
TEST_F(PaymentRequestDiscardTest,
       InitOnAlreadyDiscardedWebContentsDestroysPaymentRequest) {
  web_contents()->Discard(base::NullCallback());
  ASSERT_TRUE(web_contents()->WasDiscarded());

  base::HistogramTester histogram_tester;
  auto delegate = CreateMockDelegate();
  mojo::Remote<mojom::PaymentRequest> payment_request;
  PaymentRequest* request = base::MakeSelfDeleting<PaymentRequest>(
      std::move(delegate), payment_request.BindNewPipeAndPassReceiver());
  base::WeakPtr<PaymentRequest> weak_request = request->GetWeakPtr();

  mojo::PendingRemote<mojom::PaymentRequestClient> client_remote;
  auto dummy_receiver = client_remote.InitWithNewPipeAndPassReceiver();

  payment_request->Init(std::move(client_remote), CreateDummyMethodData(),
                        CreateDummyDetails(), mojom::PaymentOptions::New());
  payment_request.FlushForTesting();

  EXPECT_FALSE(weak_request);
  histogram_tester.ExpectUniqueSample("PaymentRequest.Outcome",
                                      PaymentRequestOutcome::kAbortedOther, 1);
  histogram_tester.ExpectBucketCount(
      "PaymentRequest.CheckoutFunnel",
      JourneyLogger::CheckoutFunnelStep::kInitiated, 0);
}

class PaymentRequestOpaqueOriginTest : public PaymentRequestTestBase {
 protected:
  void NavigateToSandboxedPage() {
    auto simulator = content::NavigationSimulator::CreateBrowserInitiated(
        page_url_, web_contents());
    auto headers =
        base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK\r\n");
    headers->AddHeader("Content-Security-Policy", "sandbox allow-scripts");
    simulator->SetResponseHeaders(headers);
    simulator->Commit();
    ASSERT_EQ(page_url_, main_rfh()->GetLastCommittedURL());
    ASSERT_TRUE(main_rfh()->GetLastCommittedOrigin().opaque());
  }

  void InitPaymentRequestWithUrlMethod(
      mojo::Remote<mojom::PaymentRequest>& payment_request,
      mojo::Receiver<mojom::PaymentRequestClient>& client_receiver) {
    base::MakeSelfDeleting<PaymentRequest>(
        CreateMockDelegate(), payment_request.BindNewPipeAndPassReceiver());

    std::vector<mojom::PaymentMethodDataPtr> method_data;
    auto method = mojom::PaymentMethodData::New();
    method->supported_method = "https://example.test/pay";
    method->stringified_data = "{}";
    method_data.push_back(std::move(method));

    payment_request->Init(client_receiver.BindNewPipeAndPassRemote(),
                          std::move(method_data), CreateDummyDetails(),
                          mojom::PaymentOptions::New());
    payment_request.FlushForTesting();
    client_receiver.FlushForTesting();
  }
};

// Tests that PaymentRequest::Init() rejects requests from an opaque origin.
TEST_F(PaymentRequestOpaqueOriginTest, OpaqueOriginRejected) {
  NavigateToSandboxedPage();

  MockPaymentRequestClient mock_client;
  mojo::Receiver<mojom::PaymentRequestClient> client_receiver(&mock_client);
  EXPECT_CALL(
      mock_client,
      OnError(
          mojom::PaymentErrorReason::NOT_SUPPORTED_FOR_INVALID_ORIGIN_OR_SSL,
          errors::kProhibitedSandboxOrOpaqueOrigin))
      .Times(1);

  mojo::Remote<mojom::PaymentRequest> payment_request;
  InitPaymentRequestWithUrlMethod(payment_request, client_receiver);
  EXPECT_FALSE(payment_request.is_connected());
}

// Tests that PaymentRequest::Init() allows opaque origins when
// kPaymentRequestRejectOpaqueOrigins is disabled.
TEST_F(PaymentRequestOpaqueOriginTest,
       OpaqueOriginAllowedWhenRejectOpaqueOriginsDisabled) {
  base::test::ScopedFeatureList scoped_features(
      /*enabled_features=*/{},
      /*disabled_features=*/{features::kPaymentRequestRejectOpaqueOrigins});

  NavigateToSandboxedPage();

  MockPaymentRequestClient mock_client;
  mojo::Receiver<mojom::PaymentRequestClient> client_receiver(&mock_client);
  EXPECT_CALL(mock_client, OnError(testing::_, testing::_)).Times(0);
  EXPECT_CALL(mock_client, AllowConnectToSource)
      .WillOnce(base::test::RunOnceCallback<3>(false));

  mojo::Remote<mojom::PaymentRequest> payment_request;
  InitPaymentRequestWithUrlMethod(payment_request, client_receiver);
  EXPECT_TRUE(payment_request.is_connected());
}

}  // namespace
}  // namespace payments
