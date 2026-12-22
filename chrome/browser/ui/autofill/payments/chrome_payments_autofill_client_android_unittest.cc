// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/autofill/payments/chrome_payments_autofill_client_android.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/language_tag.h"
#include "base/test/mock_callback.h"
#include "chrome/browser/autofill/mock_manual_filling_view.h"
#include "chrome/browser/feature_engagement/tracker_factory.h"
#include "chrome/browser/keyboard_accessory/android/accessory_controller.h"
#include "chrome/browser/keyboard_accessory/android/manual_filling_controller_impl.h"
#include "chrome/browser/keyboard_accessory/android/payment_method_accessory_controller.h"
#include "chrome/browser/keyboard_accessory/test_utils/android/mock_address_accessory_controller.h"
#include "chrome/browser/keyboard_accessory/test_utils/android/mock_password_accessory_controller.h"
#include "chrome/browser/keyboard_accessory/test_utils/android/mock_payment_method_accessory_controller.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/touch_to_fill/autofill/android/mock_touch_to_fill_payment_method_controller.h"
#include "chrome/browser/ui/android/autofill/autofill_snackbar_controller_impl.h"
#include "chrome/browser/ui/android/autofill/autofill_snackbar_type.h"
#include "chrome/browser/ui/android/autofill/autofill_wallet_reminder_notice_bottom_sheet_bridge.h"
#include "chrome/browser/ui/autofill/chrome_autofill_client.h"
#include "chrome/browser/ui/autofill/chrome_autofill_client_test_api.h"
#include "chrome/browser/ui/autofill/payments/chrome_payments_autofill_client_android_test_api.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/autofill/content/browser/content_autofill_client.h"
#include "components/autofill/core/browser/data_model/payments/bnpl_issuer.h"
#include "components/autofill/core/browser/data_model/payments/credit_card.h"
#include "components/autofill/core/browser/data_model/payments/iban.h"
#include "components/autofill/core/browser/data_model/valuables/loyalty_card.h"
#include "components/autofill/core/browser/payments/autofill_error_dialog_context.h"
#include "components/autofill/core/browser/payments/bnpl_util.h"
#include "components/autofill/core/browser/payments/constants.h"
#include "components/autofill/core/browser/payments/test_legal_message_line.h"
#include "components/autofill/core/browser/suggestions/suggestion.h"
#include "components/autofill/core/browser/suggestions/suggestion_type.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/browser/test_utils/valuables_data_test_util.h"
#include "components/autofill/core/browser/ui/payments/autofill_error_dialog_controller_impl.h"
#include "components/autofill/core/browser/ui/payments/bubble_show_options.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/feature_engagement/test/mock_tracker.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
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

using ::autofill::test::CreateLoyaltyCard;
using ::testing::_;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::ElementsAreArray;
using ::testing::Eq;
using ::testing::Field;
using ::testing::IsNull;
using ::testing::Matcher;
using ::testing::NiceMock;
using ::testing::NotNull;
using ::testing::Property;
using ::testing::Ref;
using ::testing::Return;

Matcher<BnplIssuerContext> EqualsBnplIssuerContext(
    BnplIssuer::IssuerId issuer_id,
    BnplIssuerEligibilityForPage eligibility) {
  return AllOf(Field(&BnplIssuerContext::issuer,
                     Property(&BnplIssuer::issuer_id, Eq(issuer_id))),
               Field(&BnplIssuerContext::eligibility, eligibility));
}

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

  MockTouchToFillPaymentMethodController*
  InjectMockTouchToFillPaymentMethodController() {
    auto mock = std::make_unique<MockTouchToFillPaymentMethodController>();
    MockTouchToFillPaymentMethodController* pointer = mock.get();
    test_api(*chrome_payments_client_android())
        .SetTouchToFillPaymentMethodController(std::move(mock));
    return pointer;
  }

  void InjectFeatureEngagementMockTracker() {
    feature_engagement::TrackerFactory::GetInstance()->SetTestingFactory(
        Profile::FromBrowserContext(web_contents()->GetBrowserContext()),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          auto tracker =
              std::make_unique<feature_engagement::test::MockTracker>();
          ON_CALL(*tracker, IsInitialized()).WillByDefault(Return(true));
          return tracker;
        }));
  }

 protected:
  base::MockCallback<AccessoryController::FillingSourceObserver>
      mock_filling_source_observer_;
};

TEST_F(ChromePaymentsAutofillClientAndroidTest,
       GetTouchToFillPaymentMethodController_EagerlyInitialized) {
  EXPECT_NE(
      chrome_payments_client_android()->GetTouchToFillPaymentMethodController(),
      nullptr);
}

TEST_F(ChromePaymentsAutofillClientAndroidTest, ShowTouchToFillCreditCard) {
  NiceMock<MockPasswordAccessoryController> mock_pwd_controller;
  NiceMock<MockAddressAccessoryController> mock_address_controller;
  NiceMock<MockPaymentMethodAccessoryController> mock_payment_method_controller;
  ManualFillingControllerImpl::CreateForWebContentsForTesting(
      web_contents(), mock_pwd_controller.AsWeakPtr(),
      mock_address_controller.AsWeakPtr(),
      mock_payment_method_controller.AsWeakPtr(),
      std::make_unique<NiceMock<MockManualFillingView>>());
  MockTouchToFillPaymentMethodController* ttf_payment_method_controller =
      InjectMockTouchToFillPaymentMethodController();
  const std::vector<Suggestion> suggestions = {
      Suggestion(SuggestionType::kCreditCardEntry)};

  EXPECT_CALL(*ttf_payment_method_controller,
              ShowPaymentMethods(NotNull(), _, ElementsAreArray(suggestions)))
      .WillOnce(Return(true));

  EXPECT_TRUE(chrome_payments_client_android()->ShowTouchToFillCreditCard(
      /*delegate=*/nullptr, suggestions));
}

TEST_F(ChromePaymentsAutofillClientAndroidTest, ShowTouchToFillIban) {
  MockTouchToFillPaymentMethodController* ttf_payment_method_controller =
      InjectMockTouchToFillPaymentMethodController();
  const std::vector<Iban> ibans = {test::GetLocalIban()};

  EXPECT_CALL(*ttf_payment_method_controller,
              ShowIbans(NotNull(), _, ElementsAreArray(ibans)))
      .WillOnce(Return(true));

  EXPECT_TRUE(chrome_payments_client_android()->ShowTouchToFillIban(
      /*delegate=*/nullptr, ibans));
}

// Test that calling `ShowAffiliatedLoyaltyCards` passes the correct lists of
// loyalty cards.
TEST_F(ChromePaymentsAutofillClientAndroidTest,
       ShowTouchToFillAffiliatedLoyaltyCard) {
  MockTouchToFillPaymentMethodController* ttf_payment_method_controller =
      InjectMockTouchToFillPaymentMethodController();

  const LoyaltyCard affiliated_card_1 = LoyaltyCard(
      /*loyalty_card_id=*/ValuableId("id_2"),
      /*merchant_name=*/"Walgreens",
      /*program_name=*/"CustomerCard",
      /*program_logo=*/GURL(""),
      /*loyalty_card_number=*/"998766823",
      /*merchant_domains=*/{GURL("https://example.com")},
      /*use_date=*/{}, /*use_count=*/0);
  const LoyaltyCard affiliated_card_2 = LoyaltyCard(
      /*loyalty_card_id=*/ValuableId("id_3"),
      /*merchant_name=*/"Ticket Maester",
      /*program_name=*/"TourLoyal",
      /*program_logo=*/GURL(""),
      /*loyalty_card_number=*/"37262999281",
      /*merchant_domains=*/{GURL("https://affiliated.example.com")},
      /*use_date=*/{}, /*use_count=*/0);
  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://example.com"));

  const std::vector<LoyaltyCard> cards = {CreateLoyaltyCard(),
                                          affiliated_card_1, affiliated_card_2};
  EXPECT_CALL(
      *ttf_payment_method_controller,
      ShowAffiliatedLoyaltyCards(
          NotNull(), _, ElementsAre(affiliated_card_1, affiliated_card_2),
          ElementsAreArray(cards), _))
      .WillOnce(Return(true));

  EXPECT_TRUE(
      chrome_payments_client_android()->ShowTouchToFillAffiliatedLoyaltyCard(
          /*delegate=*/nullptr, cards));
}

// Test that calling ShowAffiliatedLoyaltyCards checks/updates for IPH status
// correctly if IPH was never shown before.
TEST_F(ChromePaymentsAutofillClientAndroidTest,
       ShowTouchToFillAffiliatedLoyaltyCardFirstTimeUsage) {
  MockTouchToFillPaymentMethodController* ttf_payment_method_controller =
      InjectMockTouchToFillPaymentMethodController();
  InjectFeatureEngagementMockTracker();
  feature_engagement::test::MockTracker* tracker =
      static_cast<feature_engagement::test::MockTracker*>(
          feature_engagement::TrackerFactory::GetForBrowserContext(
              Profile::FromBrowserContext(
                  web_contents()->GetBrowserContext())));
  ON_CALL(*tracker,
          WouldTriggerHelpUI(
              Ref(feature_engagement::kIPHAutofillEnableLoyaltyCardsFeature)))
      .WillByDefault(Return(true));
  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://example.com"));

  EXPECT_CALL(*ttf_payment_method_controller,
              ShowAffiliatedLoyaltyCards(NotNull(), _, _, _,
                                         /*first_time_usage=*/true))
      .WillOnce(Return(true));
  EXPECT_CALL(*tracker,
              NotifyEvent("keyboard_accessory_loyalty_cards_autofilled"));

  EXPECT_TRUE(
      chrome_payments_client_android()->ShowTouchToFillAffiliatedLoyaltyCard(
          /*delegate=*/nullptr, {CreateLoyaltyCard()}));
}

// Test that calling ShowAffiliatedLoyaltyCards does not update IPH status if
// IPH already shown.
TEST_F(ChromePaymentsAutofillClientAndroidTest,
       ShowTouchToFillAffiliatedLoyaltyCardNotFirstTimeUsage) {
  MockTouchToFillPaymentMethodController* ttf_payment_method_controller =
      InjectMockTouchToFillPaymentMethodController();
  InjectFeatureEngagementMockTracker();
  feature_engagement::test::MockTracker* tracker =
      static_cast<feature_engagement::test::MockTracker*>(
          feature_engagement::TrackerFactory::GetForBrowserContext(
              Profile::FromBrowserContext(
                  web_contents()->GetBrowserContext())));
  ON_CALL(*tracker,
          WouldTriggerHelpUI(
              Ref(feature_engagement::kIPHAutofillEnableLoyaltyCardsFeature)))
      .WillByDefault(Return(false));
  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://example.com"));

  EXPECT_CALL(*ttf_payment_method_controller,
              ShowAffiliatedLoyaltyCards(NotNull(), _, _, _,
                                         /*first_time_usage=*/false))
      .WillOnce(Return(true));
  EXPECT_CALL(*tracker,
              NotifyEvent("keyboard_accessory_loyalty_cards_autofilled"))
      .Times(0);

  EXPECT_TRUE(
      chrome_payments_client_android()->ShowTouchToFillAffiliatedLoyaltyCard(
          /*delegate=*/nullptr, {CreateLoyaltyCard()}));
}

TEST_F(ChromePaymentsAutofillClientAndroidTest,
       ShowTouchToFillForAllLoyaltyCards) {
  MockTouchToFillPaymentMethodController* ttf_payment_method_controller =
      InjectMockTouchToFillPaymentMethodController();
  const std::vector<LoyaltyCard> cards = {CreateLoyaltyCard()};

  EXPECT_CALL(*ttf_payment_method_controller,
              ShowAllLoyaltyCards(NotNull(), _, ElementsAreArray(cards)))
      .WillOnce(Return(true));

  EXPECT_TRUE(
      chrome_payments_client_android()->ShowTouchToFillForAllLoyaltyCards(
          /*delegate=*/nullptr, cards));
}

TEST_F(ChromePaymentsAutofillClientAndroidTest, ShowTouchToFillBnplIssuers) {
  MockTouchToFillPaymentMethodController* ttf_payment_method_controller =
      InjectMockTouchToFillPaymentMethodController();
  const std::vector<BnplIssuerContext> issuer_context = {
      BnplIssuerContext(test::GetTestLinkedBnplIssuer(),
                        BnplIssuerEligibilityForPage::kIsEligible)};

  EXPECT_CALL(*ttf_payment_method_controller,
              ShowBnplIssuers(ElementsAre(EqualsBnplIssuerContext(
                                  issuer_context[0].issuer.issuer_id(),
                                  issuer_context[0].eligibility)),
                              /*app_locale=*/
                              base::i18n::GetKnownLanguageTag("en-US"), _, _))
      .WillOnce(Return(true));

  EXPECT_TRUE(chrome_payments_client_android()->ShowTouchToFillBnplIssuers(
      issuer_context, /*app_locale=*/base::i18n::GetKnownLanguageTag("en-US"),
      /*selected_issuer_callback=*/base::DoNothing(),
      /*cancel_callback=*/base::DoNothing()));
}

TEST_F(ChromePaymentsAutofillClientAndroidTest, OnPurchaseAmountExtracted) {
  MockTouchToFillPaymentMethodController* ttf_payment_method_controller =
      InjectMockTouchToFillPaymentMethodController();
  std::optional<int64_t> extracted_amount = 12345;
  std::optional<base::i18n::LanguageTag> app_locale =
      base::i18n::GetKnownLanguageTag("en-US");
  const std::vector<BnplIssuerContext> issuer_context = {
      BnplIssuerContext(test::GetTestLinkedBnplIssuer(),
                        BnplIssuerEligibilityForPage::kIsEligible)};

  EXPECT_CALL(
      *ttf_payment_method_controller,
      OnPurchaseAmountExtracted(ElementsAre(EqualsBnplIssuerContext(
                                    issuer_context[0].issuer.issuer_id(),
                                    issuer_context[0].eligibility)),
                                extracted_amount,
                                /*is_amount_supported_by_any_issuer=*/true,
                                /*app_locale=*/app_locale, _, _))
      .WillOnce(Return(true));

  EXPECT_TRUE(chrome_payments_client_android()->OnPurchaseAmountExtracted(
      issuer_context, extracted_amount,
      /*is_amount_supported_by_any_issuer=*/true, app_locale,
      /*selected_issuer_callback=*/base::DoNothing(),
      /*cancel_callback=*/base::DoNothing()));
}

TEST_F(ChromePaymentsAutofillClientAndroidTest, ShowTouchToFillBnplTos) {
  MockTouchToFillPaymentMethodController* ttf_payment_method_controller =
      InjectMockTouchToFillPaymentMethodController();
  BnplTosModel bnpl_tos_model;
  bnpl_tos_model.issuer = test::GetTestUnlinkedBnplIssuer();

  EXPECT_CALL(*ttf_payment_method_controller,
              ShowBnplIssuerTos(bnpl_tos_model, _, _))
      .WillOnce(Return(true));

  EXPECT_TRUE(chrome_payments_client_android()->ShowTouchToFillBnplTos(
      bnpl_tos_model, /*accept_callback=*/base::DoNothing(),
      /*cancel_callback=*/base::DoNothing()));
}

TEST_F(ChromePaymentsAutofillClientAndroidTest, ShowTouchToFillProgress) {
  MockTouchToFillPaymentMethodController* ttf_payment_method_controller =
      InjectMockTouchToFillPaymentMethodController();

  EXPECT_CALL(*ttf_payment_method_controller, ShowProgressScreen(IsNull(), _))
      .WillOnce(Return(true));

  EXPECT_TRUE(chrome_payments_client_android()->ShowTouchToFillProgress(
      /*cancel_callback=*/base::DoNothing()));
}

TEST_F(ChromePaymentsAutofillClientAndroidTest, ShowTouchToFillError) {
  MockTouchToFillPaymentMethodController* ttf_payment_method_controller =
      InjectMockTouchToFillPaymentMethodController();
  AutofillErrorDialogContext context =
      AutofillErrorDialogContext::WithBnplPermanentOrTemporaryError(
          /*is_permanent_error=*/true);
  AutofillErrorDialogControllerImpl error_dialog_controller(context);

  EXPECT_CALL(*ttf_payment_method_controller,
              ShowErrorScreen(IsNull(), error_dialog_controller.GetTitle(),
                              error_dialog_controller.GetDescription()))
      .WillOnce(Return(true));

  EXPECT_TRUE(chrome_payments_client_android()->ShowTouchToFillError(context));
}

TEST_F(ChromePaymentsAutofillClientAndroidTest, HideTouchToFillPaymentMethod) {
  MockTouchToFillPaymentMethodController* ttf_payment_method_controller =
      InjectMockTouchToFillPaymentMethodController();

  EXPECT_CALL(*ttf_payment_method_controller, Hide());

  chrome_payments_client_android()->HideTouchToFillPaymentMethod();
}

TEST_F(ChromePaymentsAutofillClientAndroidTest, SetTouchToFillVisible) {
  MockTouchToFillPaymentMethodController* ttf_payment_method_controller =
      InjectMockTouchToFillPaymentMethodController();

  EXPECT_CALL(*ttf_payment_method_controller, SetVisible(false));

  chrome_payments_client_android()->SetTouchToFillVisible(false);
}

TEST_F(ChromePaymentsAutofillClientAndroidTest, ShowWalletReminderNotice) {
  auto mock_bridge =
      std::make_unique<MockAutofillWalletReminderNoticeBottomSheetBridge>();
  EXPECT_CALL(*mock_bridge,
              RequestShowContent(ElementsAre(Property(
                  &LegalMessageLine::text, Eq(u"Test Legal Message")))))
      .Times(1);

  test_api(*chrome_payments_client_android())
      .SetAutofillWalletReminderNoticeBottomSheetBridge(std::move(mock_bridge));

  LegalMessageLines legal_message_lines;
  legal_message_lines.push_back(TestLegalMessageLine("Test Legal Message"));
  chrome_payments_client_android()->ShowWalletReminderNotice(
      std::move(legal_message_lines));
}

TEST_F(ChromePaymentsAutofillClientAndroidTest, CloseTouchToFillProgress) {
  MockTouchToFillPaymentMethodController* ttf_payment_method_controller =
      InjectMockTouchToFillPaymentMethodController();
  EXPECT_CALL(*ttf_payment_method_controller, CloseProgressScreen());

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
