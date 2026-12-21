// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/autofill/payments/chrome_payments_autofill_client_android.h"

#include <memory>
#include <utility>

#include "base/functional/callback.h"
#include "base/test/mock_callback.h"
#include "chrome/browser/keyboard_accessory/android/accessory_controller.h"
#include "chrome/browser/keyboard_accessory/android/payment_method_accessory_controller.h"
#include "chrome/browser/touch_to_fill/autofill/android/mock_touch_to_fill_payment_method_controller.h"
#include "chrome/browser/ui/android/autofill/autofill_snackbar_controller_impl.h"
#include "chrome/browser/ui/android/autofill/autofill_snackbar_type.h"
#include "chrome/browser/ui/android/autofill/autofill_wallet_reminder_notice_bottom_sheet_bridge.h"
#include "chrome/browser/ui/autofill/chrome_autofill_client.h"
#include "chrome/browser/ui/autofill/chrome_autofill_client_test_api.h"
#include "chrome/browser/ui/autofill/payments/chrome_payments_autofill_client_android_test_api.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/autofill/core/browser/data_model/payments/credit_card.h"
#include "components/autofill/core/browser/payments/constants.h"
#include "components/autofill/core/browser/payments/test_legal_message_line.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/browser/ui/payments/bubble_show_options.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/origin.h"

namespace autofill::payments {
namespace {

class MockAutofillSnackbarControllerImpl
    : public AutofillSnackbarControllerImpl {
 public:
  explicit MockAutofillSnackbarControllerImpl(
      content::WebContents* web_contents)
      : AutofillSnackbarControllerImpl(web_contents) {}

  MOCK_METHOD(void,
              Show,
              (AutofillSnackbarType, base::OnceClosure),
              (override));
  MOCK_METHOD(void,
              ShowPaymentsSnackbar,
              (AutofillSnackbarType type,
               const CreditCard& filled_card,
               base::OnceClosure),
              (override));
};

class MockAutofillWalletReminderNoticeBottomSheetBridge
    : public AutofillWalletReminderNoticeBottomSheetBridge {
 public:
  MockAutofillWalletReminderNoticeBottomSheetBridge()
      : AutofillWalletReminderNoticeBottomSheetBridge(
            /*window_android=*/nullptr) {}
  ~MockAutofillWalletReminderNoticeBottomSheetBridge() override = default;

  MOCK_METHOD(void, RequestShowContent, (LegalMessageLines), (override));
};

}  // namespace

class ChromePaymentsAutofillClientAndroidTest
    : public ChromeRenderViewHostTestHarness {
 public:
  ChromePaymentsAutofillClientAndroidTest() = default;
  ~ChromePaymentsAutofillClientAndroidTest() override = default;

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    ChromeAutofillClient::CreateForWebContents(web_contents());
    PaymentMethodAccessoryController::GetOrCreate(web_contents())
        ->RegisterFillingSourceObserver(mock_filling_source_observer_.Get());
  }

  ChromeAutofillClient* client() {
    return ChromeAutofillClientTestApi::FromWebContents(web_contents());
  }

  ChromePaymentsAutofillClientAndroid* chrome_payments_client_android() {
    return static_cast<ChromePaymentsAutofillClientAndroid*>(
        client()->GetPaymentsAutofillClient());
  }

  MockAutofillSnackbarControllerImpl*
  InjectMockAutofillSnackbarControllerImpl() {
    auto mock =
        std::make_unique<MockAutofillSnackbarControllerImpl>(web_contents());
    MockAutofillSnackbarControllerImpl* pointer = mock.get();
    test_api(*client()).set_autofill_snackbar_controller(std::move(mock));
    return pointer;
  }

 protected:
  base::MockCallback<AccessoryController::FillingSourceObserver>
      mock_filling_source_observer_;
};

TEST_F(ChromePaymentsAutofillClientAndroidTest, ShowWalletReminderNotice) {
  auto mock_bridge =
      std::make_unique<MockAutofillWalletReminderNoticeBottomSheetBridge>();
  EXPECT_CALL(
      *mock_bridge,
      RequestShowContent(testing::ElementsAre(testing::Property(
          &LegalMessageLine::text, testing::Eq(u"Test Legal Message")))))
      .Times(1);

  test_api(*chrome_payments_client_android())
      .SetAutofillWalletReminderNoticeBottomSheetBridge(std::move(mock_bridge));

  LegalMessageLines legal_message_lines;
  legal_message_lines.push_back(TestLegalMessageLine("Test Legal Message"));
  chrome_payments_client_android()->ShowWalletReminderNotice(
      std::move(legal_message_lines));
}

TEST_F(ChromePaymentsAutofillClientAndroidTest, CloseTouchToFillProgress) {
  auto mock_controller =
      std::make_unique<MockTouchToFillPaymentMethodController>();
  EXPECT_CALL(*mock_controller, CloseProgressScreen());

  chrome_payments_client_android()
      ->SetTouchToFillPaymentMethodControllerForTesting(
          std::move(mock_controller));

  chrome_payments_client_android()->CloseTouchToFillProgress();
}

TEST_F(ChromePaymentsAutofillClientAndroidTest,
       OnCardDataAvailable_BnplCard_ShowsBnplSnackbar) {
  MockAutofillSnackbarControllerImpl* snackbar_controller =
      InjectMockAutofillSnackbarControllerImpl();

  CreditCard card = test::GetCreditCard();
  card.set_record_type(CreditCard::RecordType::kVirtualCard);
  card.set_issuer_id(kBnplAffirmIssuerId);
  card.set_is_bnpl_card(true);

  FilledCardInformationBubbleOptions options;
  options.filled_card = card;

  EXPECT_CALL(mock_filling_source_observer_, Run);
  EXPECT_CALL(*snackbar_controller,
              ShowPaymentsSnackbar(AutofillSnackbarType::kBnpl,
                                   options.filled_card, testing::_))
      .WillOnce([snackbar_controller](AutofillSnackbarType type,
                                      const CreditCard& filled_card,
                                      base::OnceClosure callback) {
        snackbar_controller
            ->AutofillSnackbarControllerImpl::ShowPaymentsSnackbar(
                type, filled_card, std::move(callback));
      });
  EXPECT_CALL(*snackbar_controller,
              Show(AutofillSnackbarType::kBnpl, testing::_));

  chrome_payments_client_android()->OnCardDataAvailable(options, url::Origin());
}

TEST_F(ChromePaymentsAutofillClientAndroidTest,
       OnCardDataAvailable_VirtualCard_ShowsVirtualCardSnackbar) {
  MockAutofillSnackbarControllerImpl* snackbar_controller =
      InjectMockAutofillSnackbarControllerImpl();

  CreditCard card = test::GetCreditCard();
  card.set_record_type(CreditCard::RecordType::kVirtualCard);

  FilledCardInformationBubbleOptions options;
  options.filled_card = card;

  EXPECT_CALL(mock_filling_source_observer_, Run);
  EXPECT_CALL(*snackbar_controller,
              ShowPaymentsSnackbar(AutofillSnackbarType::kVirtualCard,
                                   options.filled_card, testing::_))
      .WillOnce([snackbar_controller](AutofillSnackbarType type,
                                      const CreditCard& filled_card,
                                      base::OnceClosure callback) {
        snackbar_controller
            ->AutofillSnackbarControllerImpl::ShowPaymentsSnackbar(
                type, filled_card, std::move(callback));
      });
  EXPECT_CALL(*snackbar_controller,
              Show(AutofillSnackbarType::kVirtualCard, testing::_));

  chrome_payments_client_android()->OnCardDataAvailable(options, url::Origin());
}

TEST_F(ChromePaymentsAutofillClientAndroidTest,
       OnCardDataAvailable_ShowsCardInfoRetrievalSnackbar) {
  MockAutofillSnackbarControllerImpl* snackbar_controller =
      InjectMockAutofillSnackbarControllerImpl();

  CreditCard card = test::GetCreditCard();
  card.set_record_type(CreditCard::RecordType::kMaskedServerCard);

  FilledCardInformationBubbleOptions options;
  options.filled_card = card;

  EXPECT_CALL(mock_filling_source_observer_, Run);
  EXPECT_CALL(*snackbar_controller,
              ShowPaymentsSnackbar(AutofillSnackbarType::kCardInfoRetrieval,
                                   options.filled_card, testing::_))
      .WillOnce([snackbar_controller](AutofillSnackbarType type,
                                      const CreditCard& filled_card,
                                      base::OnceClosure callback) {
        snackbar_controller
            ->AutofillSnackbarControllerImpl::ShowPaymentsSnackbar(
                type, filled_card, std::move(callback));
      });
  EXPECT_CALL(*snackbar_controller,
              Show(AutofillSnackbarType::kCardInfoRetrieval, testing::_));

  chrome_payments_client_android()->OnCardDataAvailable(options, url::Origin());
}

}  // namespace autofill::payments
