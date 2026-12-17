// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/keyboard_accessory/android/payment_method_accessory_controller_impl.h"

#include <memory>
#include <utility>

#include "base/check_deref.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/keyboard_accessory/android/accessory_controller.h"
#include "chrome/browser/keyboard_accessory/android/accessory_sheet_data.h"
#include "chrome/browser/keyboard_accessory/android/payment_method_accessory_controller_impl_test_api.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/autofill/content/browser/test_autofill_client_injector.h"
#include "components/autofill/content/browser/test_autofill_manager_injector.h"
#include "components/autofill/content/browser/test_content_autofill_client.h"
#include "components/autofill/content/common/mojom/autofill_agent.mojom.h"
#include "components/autofill/core/browser/data_manager/payments/test_payments_data_manager.h"
#include "components/autofill/core/browser/data_manager/test_personal_data_manager.h"
#include "components/autofill/core/browser/data_manager/valuables/test_valuables_data_manager.h"
#include "components/autofill/core/browser/data_manager/valuables/valuables_data_manager_test_api.h"
#include "components/autofill/core/browser/data_model/payments/bnpl_issuer.h"
#include "components/autofill/core/browser/data_model/payments/credit_card.h"
#include "components/autofill/core/browser/data_model/valuables/loyalty_card.h"
#include "components/autofill/core/browser/filling/filling_product.h"
#include "components/autofill/core/browser/foundations/autofill_manager.h"
#include "components/autofill/core/browser/foundations/browser_autofill_manager.h"
#include "components/autofill/core/browser/foundations/browser_autofill_manager_test_api.h"
#include "components/autofill/core/browser/foundations/mock_autofill_manager.h"
#include "components/autofill/core/browser/foundations/test_autofill_client.h"
#include "components/autofill/core/browser/foundations/test_browser_autofill_manager.h"
#include "components/autofill/core/browser/payments/constants.h"
#include "components/autofill/core/browser/payments/credit_card_access_manager.h"
#include "components/autofill/core/browser/payments/iban_access_manager.h"
#include "components/autofill/core/browser/payments/payments_autofill_client.h"
#include "components/autofill/core/browser/test_utils/autofill_form_test_util.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/browser/test_utils/valuables_data_test_util.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/autofill/core/common/credit_card_network_identifiers.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync/test/test_sync_service.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_renderer_host.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/gurl.h"
#include "url/origin.h"

using testing::_;
using testing::InSequence;
using testing::SaveArg;
using IsFillingSourceAvailable = AccessoryController::IsFillingSourceAvailable;

namespace autofill {
namespace {

AccessorySheetData::Builder PaymentMethodAccessorySheetDataBuilder() {
  return AccessorySheetData::Builder(AccessoryTabType::CREDIT_CARDS,
                                     /*user_info_title=*/std::u16string())
      .AppendFooterCommand(
          l10n_util::GetStringUTF16(
              IDS_MANUAL_FILLING_CREDIT_CARD_SHEET_ALL_ADDRESSES_LINK),
          AccessoryAction::MANAGE_CREDIT_CARDS);
}

}  // namespace

class MockCreditCardAccessManager : public CreditCardAccessManager {
 public:
  explicit MockCreditCardAccessManager(BrowserAutofillManager* bam)
      : CreditCardAccessManager(bam) {
    ON_CALL(*this, FetchCreditCard)
        .WillByDefault([](const CreditCard* card,
                          bool require_user_confirmation,
                          OnCreditCardFetchedCallback on_credit_card_fetched) {
          std::move(on_credit_card_fetched).Run(CHECK_DEREF(card));
        });
  }
  ~MockCreditCardAccessManager() override = default;

  MOCK_METHOD(void,
              FetchCreditCard,
              (const CreditCard* card,
               bool require_user_confirmation,
               OnCreditCardFetchedCallback on_credit_card_fetched),
              (override));
};

class MockBrowserAutofillManager : public TestBrowserAutofillManager {
 public:
  using TestBrowserAutofillManager::TestBrowserAutofillManager;
  ~MockBrowserAutofillManager() override = default;

  MOCK_METHOD(void,
              FillOrPreviewField,
              (mojom::ActionPersistence action_persistence,
               mojom::FieldActionType action_type,
               const FormGlobalId& form_id,
               const FieldGlobalId& field_id,
               const std::u16string& value,
               FillingProduct filling_product,
               std::optional<FieldType> field_type_used),
              (override));
};

class PaymentMethodAccessoryControllerTestBase
    : public ChromeRenderViewHostTestHarness {
 public:
  explicit PaymentMethodAccessoryControllerTestBase(GURL url) : url_(url) {}

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    NavigateAndCommit(url());
    autofill_client().set_last_committed_primary_main_frame_url(url());
    FocusWebContentsOnMainFrame();

    auto credit_card_access_manager =
        std::make_unique<testing::NiceMock<MockCreditCardAccessManager>>(
            &autofill_manager());
    credit_card_access_manager_ = credit_card_access_manager.get();
    test_api(autofill_manager())
        .set_credit_card_access_manager(std::move(credit_card_access_manager));
    PaymentMethodAccessoryControllerImpl::CreateForWebContentsForTesting(
        web_contents(), &paydm(), &valuables_data_manager(),
        &autofill_manager());
    controller()->RegisterFillingSourceObserver(filling_source_observer_.Get());
    paydm().SetPrefService(profile()->GetPrefs());
    paydm().SetSyncServiceForTest(&sync_service_);
  }

  void TearDown() override {
    credit_card_access_manager_ = nullptr;
    paydm().SetSyncServiceForTest(nullptr);
    paydm().SetPrefService(nullptr);
    paydm().ClearCreditCards();
    paydm().ClearCreditCardOfferData();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  const GURL& url() const { return url_; }

  PaymentMethodAccessoryControllerImpl* controller() {
    return PaymentMethodAccessoryControllerImpl::FromWebContents(web_contents());
  }

 protected:
  TestContentAutofillClient& autofill_client() {
    return *autofill_client_injector_[web_contents()];
  }

  testing::NiceMock<MockBrowserAutofillManager>& autofill_manager() {
    return *autofill_manager_injector_[web_contents()];
  }

  testing::NiceMock<MockCreditCardAccessManager>& credit_card_access_manager() {
    return *credit_card_access_manager_;
  }

  MockIbanAccessManager& iban_access_manager() {
    return *autofill_client()
                .GetPaymentsAutofillClient()
                ->GetIbanAccessManager();
  }

  TestPaymentsDataManager& paydm() { return paydm_; }

  TestValuablesDataManager& valuables_data_manager() {
    return valuables_data_manager_;
  }

  // Adding payment data notifies the filling source observer. Tests that do not
  // care about it call this first to keep gMock quiet.
  void AllowFillingSourceUpdates() {
    EXPECT_CALL(filling_source_observer_, Run).Times(testing::AnyNumber());
  }

  // Returns the id of a field in the focused main frame.
  FieldGlobalId FieldInMainFrame() {
    return {.frame_token = LocalFrameToken(*main_rfh()->GetFrameToken()),
            .renderer_id = FieldRendererId(123)};
  }

  static AccessorySheetField CardNumberField(const CreditCard& card) {
    return AccessorySheetField::Builder()
        .SetSuggestionType(AccessorySuggestionType::kCreditCardNumber)
        .SetDisplayText(card.ObfuscatedNumberWithVisibleLastFourDigits())
        .SetId(card.guid())
        .SetSelectable(true)
        .Build();
  }

  static AccessorySheetField IbanField(const Iban& iban,
                                       const std::string& id) {
    return AccessorySheetField::Builder()
        .SetSuggestionType(AccessorySuggestionType::kIban)
        .SetDisplayText(iban.GetIdentifierStringForAutofillDisplay())
        .SetTextToFill(iban.value())
        .SetId(id)
        .SetSelectable(true)
        .Build();
  }

  // Triggers a deferred card fetch and returns the pending callback.
  CreditCardAccessManager::OnCreditCardFetchedCallback DeferCardFetch(
      const FieldGlobalId& field_id,
      const CreditCard& card) {
    CreditCardAccessManager::OnCreditCardFetchedCallback pending_fetch;
    EXPECT_CALL(credit_card_access_manager(), FetchCreditCard)
        .WillOnce(
            [&pending_fetch](
                const CreditCard* fetched_card, bool require_user_confirmation,
                CreditCardAccessManager::OnCreditCardFetchedCallback callback) {
              pending_fetch = std::move(callback);
            });
    controller()->OnFillingTriggered(field_id, CardNumberField(card));
    return pending_fetch;
  }

  // Triggers a deferred IBAN fetch and returns the pending callback.
  IbanAccessManager::OnIbanFetchedCallback DeferIbanFetch(
      const FieldGlobalId& field_id,
      const Iban& iban,
      const std::string& id) {
    IbanAccessManager::OnIbanFetchedCallback pending_fetch;
    EXPECT_CALL(iban_access_manager(), FetchValue)
        .WillOnce([&pending_fetch](
                      const Suggestion::Payload& payload,
                      IbanAccessManager::OnIbanFetchedCallback callback) {
          pending_fetch = std::move(callback);
        });
    controller()->OnFillingTriggered(field_id, IbanField(iban, id));
    return pending_fetch;
  }

  // Changes the main frame's committed origin in place without moving focus.
  void OverrideMainFrameOrigin(
      const FieldGlobalId& expected_field_id,
      const GURL& origin_url = GURL("https://other.example")) {
    content::OverrideLastCommittedOrigin(main_rfh(),
                                         url::Origin::Create(origin_url));
    EXPECT_EQ(web_contents()->GetFocusedFrame(), main_rfh());
    EXPECT_EQ(FieldInMainFrame(), expected_field_id);
  }

  base::MockCallback<AccessoryController::FillingSourceObserver>
      filling_source_observer_;

 private:
  syncer::TestSyncService sync_service_;
  TestPaymentsDataManager paydm_;
  TestValuablesDataManager valuables_data_manager_;
  GURL url_;
  TestAutofillClientInjector<TestContentAutofillClient>
      autofill_client_injector_;
  TestAutofillManagerInjector<testing::NiceMock<MockBrowserAutofillManager>>
      autofill_manager_injector_;
  raw_ptr<testing::NiceMock<MockCreditCardAccessManager>>
      credit_card_access_manager_ = nullptr;
};

// Test with a secure context ("https").
class PaymentMethodAccessoryControllerTest
    : public PaymentMethodAccessoryControllerTestBase {
 public:
  PaymentMethodAccessoryControllerTest()
      : PaymentMethodAccessoryControllerTestBase(GURL("https://example.com")) {}
};

TEST_F(PaymentMethodAccessoryControllerTest, RefreshSuggestions) {
  CreditCard card = test::GetCreditCard();
  paydm().AddCreditCard(card);
  EXPECT_CALL(filling_source_observer_,
              Run(controller(), IsFillingSourceAvailable(true)));
  ASSERT_TRUE(controller());
  controller()->RefreshSuggestions();

  EXPECT_EQ(
      controller()->GetSheetData(),
      PaymentMethodAccessorySheetDataBuilder()
          .AddUserInfo(kVisaCard)
          .AppendField(
              AccessorySuggestionType::kCreditCardNumber,
              card.ObfuscatedNumberWithVisibleLastFourDigits(),
              /*text_to_fill=*/std::u16string(),
              /*a11y_description=*/
              card.ObfuscatedNumberWithVisibleLastFourDigits() + u" Visa",
              card.guid(),
              /*is_obfuscated=*/false,
              /*selectable=*/true)
          .AppendSimpleField(
              AccessorySuggestionType::kCreditCardExpirationMonth,
              card.Expiration2DigitMonthAsString())
          .AppendSimpleField(AccessorySuggestionType::kCreditCardExpirationYear,
                             card.Expiration4DigitYearAsString())
          .AppendSimpleField(AccessorySuggestionType::kCreditCardNameFull,
                             card.GetRawInfo(CREDIT_CARD_NAME_FULL))
          .AppendSimpleField(AccessorySuggestionType::kCreditCardCvc,
                             std::u16string())
          .Build());
}

// Test with an insecure context ("ttps").
class PaymentMethodAccessoryControllerTest_Insecure
    : public PaymentMethodAccessoryControllerTestBase {
 public:
  PaymentMethodAccessoryControllerTest_Insecure()
      : PaymentMethodAccessoryControllerTestBase(
            GURL("http://insecure.http-site.com")) {}
};

TEST_F(PaymentMethodAccessoryControllerTest_Insecure,
       PreventsFillingInsecureContexts) {
  CreditCard card = test::GetCreditCard();
  paydm().AddCreditCard(card);

  EXPECT_CALL(filling_source_observer_,
              Run(controller(), IsFillingSourceAvailable(true)));
  ASSERT_TRUE(controller());
  controller()->RefreshSuggestions();

  EXPECT_EQ(
      controller()->GetSheetData(),
      PaymentMethodAccessorySheetDataBuilder()
          .SetWarning(l10n_util::GetStringUTF16(
              IDS_AUTOFILL_WARNING_INSECURE_CONNECTION))
          .AddUserInfo(kVisaCard)
          .AppendField(
              AccessorySuggestionType::kCreditCardNumber,
              card.ObfuscatedNumberWithVisibleLastFourDigits(),
              /*text_to_fill=*/std::u16string(),
              /*a11y_description=*/
              card.ObfuscatedNumberWithVisibleLastFourDigits() + u" Visa",
              card.guid(),
              /*is_obfuscated=*/false,
              /*selectable=*/false)
          .AppendField(AccessorySuggestionType::kCreditCardExpirationMonth,
                       card.Expiration2DigitMonthAsString(),
                       card.Expiration2DigitMonthAsString(),
                       /*is_obfuscated=*/false,
                       /*selectable=*/false)
          .AppendField(AccessorySuggestionType::kCreditCardExpirationYear,
                       card.Expiration4DigitYearAsString(),
                       card.Expiration4DigitYearAsString(),
                       /*is_obfuscated=*/false,
                       /*selectable=*/false)
          .AppendField(AccessorySuggestionType::kCreditCardNameFull,
                       card.GetRawInfo(CREDIT_CARD_NAME_FULL),
                       card.GetRawInfo(CREDIT_CARD_NAME_FULL),
                       /*is_obfuscated=*/false,
                       /*selectable=*/false)
          .AppendField(AccessorySuggestionType::kCreditCardCvc,
                       std::u16string(), std::u16string(),
                       /*is_obfuscated=*/false,
                       /*selectable=*/false)
          .Build());
}

TEST_F(PaymentMethodAccessoryControllerTest_Insecure,
       PreventsFillingIbansInInsecureContexts) {
  Iban iban;
  iban.set_value(std::u16string(test::kIbanValue16));
  std::string guid = paydm().AddAsLocalIban(iban);
  EXPECT_CALL(filling_source_observer_,
              Run(controller(), IsFillingSourceAvailable(true)));
  ASSERT_TRUE(controller());
  controller()->RefreshSuggestions();

  std::optional<AccessorySheetData> sheet_data = controller()->GetSheetData();
  ASSERT_TRUE(sheet_data);
  ASSERT_EQ(sheet_data->iban_info_list().size(), 1u);
  EXPECT_FALSE(sheet_data->iban_info_list()[0].value().selectable());
  EXPECT_EQ(
      sheet_data->warning(),
      l10n_util::GetStringUTF16(IDS_AUTOFILL_WARNING_INSECURE_CONNECTION));

  // A selection from a stale sheet must not fill the IBAN either.
  AccessorySheetField field =
      AccessorySheetField::Builder()
          .SetSuggestionType(AccessorySuggestionType::kIban)
          .SetDisplayText(iban.GetIdentifierStringForAutofillDisplay())
          .SetTextToFill(iban.value())
          .SetId(guid)
          .SetSelectable(true)
          .Build();
  content::RenderFrameHost* rfh = web_contents()->GetFocusedFrame();
  ASSERT_TRUE(rfh);
  FieldGlobalId field_id{.frame_token = LocalFrameToken(*rfh->GetFrameToken()),
                         .renderer_id = FieldRendererId(123)};

  EXPECT_CALL(iban_access_manager(), FetchValue).Times(0);
  EXPECT_CALL(autofill_manager(), FillOrPreviewField).Times(0);
  controller()->OnFillingTriggered(field_id, field);
}

TEST_F(PaymentMethodAccessoryControllerTest_Insecure,
       FillsIbansWhenKillSwitchDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      autofill::features::kAutofillRequireSecureContextForIbanManualFilling);

  Iban iban;
  iban.set_value(std::u16string(test::kIbanValue16));
  std::string guid = paydm().AddAsLocalIban(iban);
  EXPECT_CALL(filling_source_observer_,
              Run(controller(), IsFillingSourceAvailable(true)));
  ASSERT_TRUE(controller());
  controller()->RefreshSuggestions();

  std::optional<AccessorySheetData> sheet_data = controller()->GetSheetData();
  ASSERT_TRUE(sheet_data);
  ASSERT_EQ(sheet_data->iban_info_list().size(), 1u);
  EXPECT_TRUE(sheet_data->iban_info_list()[0].value().selectable());

  AccessorySheetField field =
      AccessorySheetField::Builder()
          .SetSuggestionType(AccessorySuggestionType::kIban)
          .SetDisplayText(iban.GetIdentifierStringForAutofillDisplay())
          .SetTextToFill(iban.value())
          .SetId(guid)
          .SetSelectable(true)
          .Build();
  content::RenderFrameHost* rfh = web_contents()->GetFocusedFrame();
  ASSERT_TRUE(rfh);
  FieldGlobalId field_id{.frame_token = LocalFrameToken(*rfh->GetFrameToken()),
                         .renderer_id = FieldRendererId(123)};

  EXPECT_CALL(iban_access_manager(), FetchValue).Times(1);
  controller()->OnFillingTriggered(field_id, field);
}

TEST_F(PaymentMethodAccessoryControllerTest,
       FillsDirectFieldsViaAutofillManager) {
  ASSERT_EQ(web_contents()->GetFocusedFrame(), main_rfh());
  const FieldGlobalId field_id = FieldInMainFrame();
  struct TestCase {
    AccessorySuggestionType suggestion_type;
    FillingProduct expected_product;
    FieldType expected_field_type;
  };
  constexpr TestCase kCases[] = {
      {AccessorySuggestionType::kCreditCardNumber, FillingProduct::kCreditCard,
       CREDIT_CARD_NUMBER},
      {AccessorySuggestionType::kCreditCardExpirationMonth,
       FillingProduct::kCreditCard, CREDIT_CARD_EXP_MONTH},
      {AccessorySuggestionType::kCreditCardExpirationYear,
       FillingProduct::kCreditCard, CREDIT_CARD_EXP_4_DIGIT_YEAR},
      {AccessorySuggestionType::kCreditCardNameFull,
       FillingProduct::kCreditCard, CREDIT_CARD_NAME_FULL},
      {AccessorySuggestionType::kCreditCardCvc, FillingProduct::kCreditCard,
       CREDIT_CARD_VERIFICATION_CODE},
      {AccessorySuggestionType::kPromoCode, FillingProduct::kMerchantPromoCode,
       MERCHANT_PROMO_CODE},
      {AccessorySuggestionType::kLoyaltyCard, FillingProduct::kLoyaltyCard,
       LOYALTY_MEMBERSHIP_ID},
  };
  for (const TestCase& test_case : kCases) {
    SCOPED_TRACE(testing::Message()
                 << "suggestion type "
                 << std::to_underlying(test_case.suggestion_type));
    EXPECT_CALL(
        autofill_manager(),
        FillOrPreviewField(
            mojom::ActionPersistence::kFill,
            mojom::FieldActionType::kReplaceAll, FormGlobalId(), field_id,
            std::u16string(u"value"), test_case.expected_product,
            std::optional<FieldType>(test_case.expected_field_type)));
    controller()->OnFillingTriggered(
        field_id, AccessorySheetField::Builder()
                      .SetSuggestionType(test_case.suggestion_type)
                      .SetDisplayText(u"value")
                      .SetTextToFill(u"value")
                      .SetSelectable(true)
                      .Build());
  }
}

TEST_F(PaymentMethodAccessoryControllerTest,
       PassesCachedFormIdToFillOrPreviewField) {
  test::AutofillUnitTestEnvironment autofill_test_environment;
  ASSERT_EQ(web_contents()->GetFocusedFrame(), main_rfh());
  FormData form = test::CreateFormDataForFrame(
      test::GetFormData({
          .fields = {{.role = CREDIT_CARD_VERIFICATION_CODE}},
          .url = "https://example.com/",
      }),
      LocalFrameToken(*main_rfh()->GetFrameToken()));
  autofill_manager().AddSeenForm(form, {CREDIT_CARD_VERIFICATION_CODE});
  const FieldGlobalId field_id = form.fields().front().global_id();

  EXPECT_CALL(autofill_manager(),
              FillOrPreviewField(
                  mojom::ActionPersistence::kFill,
                  mojom::FieldActionType::kReplaceAll, form.global_id(),
                  field_id, std::u16string(u"123"), FillingProduct::kCreditCard,
                  std::optional<FieldType>(CREDIT_CARD_VERIFICATION_CODE)));
  controller()->OnFillingTriggered(
      field_id, AccessorySheetField::Builder()
                    .SetSuggestionType(AccessorySuggestionType::kCreditCardCvc)
                    .SetDisplayText(u"123")
                    .SetTextToFill(u"123")
                    .SetSelectable(true)
                    .Build());
}

class PaymentMethodAccessoryControllerCardUnmaskTest
    : public PaymentMethodAccessoryControllerTest,
      public testing::WithParamInterface<CreditCard::RecordType> {
 public:
  PaymentMethodAccessoryControllerCardUnmaskTest() = default;
  ~PaymentMethodAccessoryControllerCardUnmaskTest() override = default;

  CreditCard GetCreditCard() {
    switch (GetParam()) {
      case CreditCard::RecordType::kLocalCard:
        return test::GetCreditCard();
      case CreditCard::RecordType::kMaskedServerCard:
        return test::GetMaskedServerCard();
      case CreditCard::RecordType::kVirtualCard: {
        // The PaymentMethodAccessoryController will automatically create a virtual
        // card for this masked server card.
        CreditCard card = test::GetMaskedServerCard();
        card.set_virtual_card_enrollment_state(
            CreditCard::VirtualCardEnrollmentState::kEnrolled);
        return card;
      }
      case CreditCard::RecordType::kFullServerCard:
        // Full server cards are never unmasked, so they are not tested.
        NOTREACHED();
    }
  }

  bool IsMaskedServerCard() {
    return GetParam() == CreditCard::RecordType::kMaskedServerCard;
  }
};

TEST_P(PaymentMethodAccessoryControllerCardUnmaskTest, CardUnmask) {
  CreditCard card = GetCreditCard();
  paydm().AddCreditCard(card);
  EXPECT_CALL(filling_source_observer_,
              Run(controller(), IsFillingSourceAvailable(true)));
  ASSERT_TRUE(controller());
  controller()->RefreshSuggestions();

  AccessorySheetField field =
      AccessorySheetField::Builder()
          .SetSuggestionType(AccessorySuggestionType::kCreditCardNumber)
          .SetDisplayText(card.ObfuscatedNumberWithVisibleLastFourDigits())
          .SetId(card.guid())
          .SetSelectable(true)
          .Build();

  CreditCard card_to_unmask;

  content::RenderFrameHost* rfh = web_contents()->GetFocusedFrame();
  ASSERT_TRUE(rfh);
  FieldGlobalId field_id{.frame_token = LocalFrameToken(*rfh->GetFrameToken()),
                         .renderer_id = FieldRendererId(123)};

  EXPECT_CALL(
      autofill_manager(),
      FillOrPreviewField(mojom::ActionPersistence::kFill,
                         mojom::FieldActionType::kReplaceAll, FormGlobalId(),
                         field_id, card.number(), FillingProduct::kCreditCard,
                         std::optional<FieldType>(CREDIT_CARD_NUMBER)));

  controller()->OnFillingTriggered(field_id, field);
}

INSTANTIATE_TEST_SUITE_P(
    ,
    PaymentMethodAccessoryControllerCardUnmaskTest,
    // Full server cards are never unmasked, so they should not be present in
    // this test.
    testing::Values(CreditCard::RecordType::kLocalCard,
                    CreditCard::RecordType::kMaskedServerCard,
                    CreditCard::RecordType::kVirtualCard));

// The card or IBAN behind a sheet item can be removed after the sheet was
// built. A tap on such an item must be ignored.
TEST_F(PaymentMethodAccessoryControllerTest, IgnoresUnknownId) {
  ASSERT_EQ(web_contents()->GetFocusedFrame(), main_rfh());
  const FieldGlobalId field_id{
      .frame_token = LocalFrameToken(*main_rfh()->GetFrameToken()),
      .renderer_id = FieldRendererId(123)};
  AccessorySheetField field =
      AccessorySheetField::Builder()
          .SetSuggestionType(AccessorySuggestionType::kCreditCardNumber)
          .SetDisplayText(u"Removed card")
          .SetId("unknown-id")
          .SetSelectable(true)
          .Build();

  EXPECT_CALL(iban_access_manager(), FetchValue).Times(0);
  EXPECT_CALL(autofill_manager(), FillOrPreviewField).Times(0);
  controller()->OnFillingTriggered(field_id, field);
}

// A tap on an item whose card or IBAN is gone starts no fetch. It must not
// cancel the fill of a card that is still fetched for the same field.
TEST_F(PaymentMethodAccessoryControllerTest,
       FillsPendingCardAfterTapOnUnknownId) {
  AllowFillingSourceUpdates();
  CreditCard card = test::GetCreditCard();
  paydm().AddCreditCard(card);
  ASSERT_EQ(web_contents()->GetFocusedFrame(), main_rfh());
  const FieldGlobalId field_id = FieldInMainFrame();

  CreditCardAccessManager::OnCreditCardFetchedCallback pending_fetch =
      DeferCardFetch(field_id, card);
  ASSERT_TRUE(pending_fetch);

  EXPECT_CALL(iban_access_manager(), FetchValue).Times(0);
  controller()->OnFillingTriggered(
      field_id,
      AccessorySheetField::Builder()
          .SetSuggestionType(AccessorySuggestionType::kCreditCardNumber)
          .SetDisplayText(u"Removed card")
          .SetId("unknown-id")
          .SetSelectable(true)
          .Build());

  EXPECT_CALL(
      autofill_manager(),
      FillOrPreviewField(mojom::ActionPersistence::kFill,
                         mojom::FieldActionType::kReplaceAll, FormGlobalId(),
                         field_id, card.number(), FillingProduct::kCreditCard,
                         std::optional<FieldType>(CREDIT_CARD_NUMBER)));
  std::move(pending_fetch).Run(card);
}

TEST_F(PaymentMethodAccessoryControllerTest,
       RefreshSuggestionsAddsCachedVirtualCards) {
  // Add a masked card to PersonalDataManager.
  CreditCard unmasked_card = test::GetCreditCard();
  paydm().AddCreditCard(unmasked_card);
  // Update the record type to kVirtualCard and add it to the unmasked cards
  // cache.
  unmasked_card.set_record_type(CreditCard::RecordType::kVirtualCard);
  std::u16string cvc = u"123";
  autofill_manager().GetCreditCardAccessManager()->CacheUnmaskedCardInfo(
      unmasked_card, cvc);

  EXPECT_CALL(filling_source_observer_,
              Run(controller(), IsFillingSourceAvailable(true)));
  ASSERT_TRUE(controller());
  controller()->RefreshSuggestions();

  std::u16string card_number_for_display = unmasked_card.FullDigitsForDisplay();
  std::u16string card_number_for_fill =
      unmasked_card.GetRawInfo(CREDIT_CARD_NUMBER);
  // Verify that the unmasked virtual card is at the top followed by the masked
  // card.
  EXPECT_EQ(
      controller()->GetSheetData(),
      PaymentMethodAccessorySheetDataBuilder()
          .AddUserInfo(kVisaCard)
          .AppendField(
              /*suggestion_type=*/AccessorySuggestionType::kCreditCardNumber,
              /*display_text=*/card_number_for_display,
              /*text_to_fill=*/card_number_for_fill,
              /*a11y_description=*/card_number_for_fill + u" Visa",
              /*id=*/std::string(),
              /*is_obfuscated=*/false,
              /*selectable=*/true)
          .AppendSimpleField(
              AccessorySuggestionType::kCreditCardExpirationMonth,
              unmasked_card.Expiration2DigitMonthAsString())
          .AppendSimpleField(AccessorySuggestionType::kCreditCardExpirationYear,
                             unmasked_card.Expiration4DigitYearAsString())
          .AppendSimpleField(AccessorySuggestionType::kCreditCardNameFull,
                             unmasked_card.GetRawInfo(CREDIT_CARD_NAME_FULL))
          .AppendSimpleField(AccessorySuggestionType::kCreditCardCvc, cvc)
          .AddUserInfo(kVisaCard)
          .AppendField(
              AccessorySuggestionType::kCreditCardNumber,
              unmasked_card.ObfuscatedNumberWithVisibleLastFourDigits(),
              /*text_to_fill=*/std::u16string(),
              /*a11y_description=*/
              unmasked_card.ObfuscatedNumberWithVisibleLastFourDigits() +
                  u" Visa",
              unmasked_card.guid(),
              /*is_obfuscated=*/false,
              /*selectable=*/true)
          .AppendSimpleField(
              AccessorySuggestionType::kCreditCardExpirationMonth,
              unmasked_card.Expiration2DigitMonthAsString())
          .AppendSimpleField(AccessorySuggestionType::kCreditCardExpirationYear,
                             unmasked_card.Expiration4DigitYearAsString())
          .AppendSimpleField(AccessorySuggestionType::kCreditCardNameFull,
                             unmasked_card.GetRawInfo(CREDIT_CARD_NAME_FULL))
          .AppendSimpleField(AccessorySuggestionType::kCreditCardCvc,
                             std::u16string())
          .Build());
}

TEST_F(
    PaymentMethodAccessoryControllerTest,
    RefreshSuggestionsAddsVirtualCardWhenOriginalCardIsEnrolledForVirtualCards) {
  // Add a masked card to PersonalDataManager.
  CreditCard masked_card = test::GetMaskedServerCard();
  masked_card.set_virtual_card_enrollment_state(
      CreditCard::VirtualCardEnrollmentState::kEnrolled);
  paydm().AddCreditCard(masked_card);

  EXPECT_CALL(filling_source_observer_,
              Run(controller(), IsFillingSourceAvailable(true)));
  ASSERT_TRUE(controller());
  controller()->RefreshSuggestions();

  std::u16string virtual_card_label =
      u"Virtual card " +
      masked_card.ObfuscatedNumberWithVisibleLastFourDigits();
  // Verify that a virtual card is inserted before the actual masked card.
  EXPECT_EQ(
      controller()->GetSheetData(),
      PaymentMethodAccessorySheetDataBuilder()
          .AddUserInfo(kMasterCard)
          .AppendField(AccessorySuggestionType::kCreditCardNumber,
                       virtual_card_label, /*text_to_fill*/ std::u16string(),
                       /*a11y_description=*/virtual_card_label + u" Mastercard",
                       masked_card.guid() + "_vcn",
                       /*is_obfuscated=*/false,
                       /*selectable=*/true)
          .AppendSimpleField(
              AccessorySuggestionType::kCreditCardExpirationMonth,
              masked_card.Expiration2DigitMonthAsString())
          .AppendSimpleField(AccessorySuggestionType::kCreditCardExpirationYear,
                             masked_card.Expiration4DigitYearAsString())
          .AppendSimpleField(AccessorySuggestionType::kCreditCardNameFull,
                             masked_card.GetRawInfo(CREDIT_CARD_NAME_FULL))
          .AppendSimpleField(AccessorySuggestionType::kCreditCardCvc,
                             std::u16string())
          .AddUserInfo(kMasterCard)
          .AppendField(AccessorySuggestionType::kCreditCardNumber,
                       masked_card.ObfuscatedNumberWithVisibleLastFourDigits(),
                       /*text_to_fill*/ std::u16string(),
                       /*a11y_description=*/
                       masked_card.ObfuscatedNumberWithVisibleLastFourDigits() +
                           u" Mastercard",
                       masked_card.guid(),
                       /*is_obfuscated=*/false,
                       /*selectable=*/true)
          .AppendSimpleField(
              AccessorySuggestionType::kCreditCardExpirationMonth,
              masked_card.Expiration2DigitMonthAsString())
          .AppendSimpleField(AccessorySuggestionType::kCreditCardExpirationYear,
                             masked_card.Expiration4DigitYearAsString())
          .AppendSimpleField(AccessorySuggestionType::kCreditCardNameFull,
                             masked_card.GetRawInfo(CREDIT_CARD_NAME_FULL))
          .AppendSimpleField(AccessorySuggestionType::kCreditCardCvc,
                             std::u16string())
          .Build());
}

// Test to ensure that cards enrolled in card info retrieval are unmasked
// in the manual fallback bubble.
TEST_F(PaymentMethodAccessoryControllerTest,
       RefreshSuggestion_CardInfoRetrievalCardsRemainUnmasked) {
  // Add a masked card to PersonalDataManager.
  CreditCard unmasked_card = test::GetCreditCard();
  unmasked_card.set_card_info_retrieval_enrollment_state(
      CreditCard::CardInfoRetrievalEnrollmentState::kRetrievalEnrolled);
  paydm().AddCreditCard(unmasked_card);
  // Update the record type and add it to the unmasked cards cache.
  unmasked_card.set_record_type(CreditCard::RecordType::kFullServerCard);
  std::u16string cvc = u"123";
  autofill_manager().GetCreditCardAccessManager()->CacheUnmaskedCardInfo(
      unmasked_card, cvc);

  EXPECT_CALL(filling_source_observer_,
              Run(controller(), IsFillingSourceAvailable(true)));
  ASSERT_TRUE(controller());
  controller()->RefreshSuggestions();

  std::u16string card_number_for_display = unmasked_card.FullDigitsForDisplay();
  std::u16string card_number_for_fill =
      unmasked_card.GetRawInfo(CREDIT_CARD_NUMBER);

  EXPECT_EQ(
      controller()->GetSheetData(),
      PaymentMethodAccessorySheetDataBuilder()
          .AddUserInfo(kVisaCard)
          .AppendField(
              /*suggestion_type=*/AccessorySuggestionType::kCreditCardNumber,
              /*display_text=*/card_number_for_display,
              /*text_to_fill=*/card_number_for_fill,
              /*a11y_description=*/card_number_for_fill + u" Visa",
              /*id=*/std::string(),
              /*is_obfuscated=*/false,
              /*selectable=*/true)
          .AppendSimpleField(
              AccessorySuggestionType::kCreditCardExpirationMonth,
              unmasked_card.Expiration2DigitMonthAsString())
          .AppendSimpleField(AccessorySuggestionType::kCreditCardExpirationYear,
                             unmasked_card.Expiration4DigitYearAsString())
          .AppendSimpleField(AccessorySuggestionType::kCreditCardNameFull,
                             unmasked_card.GetRawInfo(CREDIT_CARD_NAME_FULL))
          .AppendSimpleField(AccessorySuggestionType::kCreditCardCvc, cvc)
          .Build());
}

TEST_F(PaymentMethodAccessoryControllerTest,
       CardArtIsNotShownEvenWhenMetadataIsAvailable) {
  // Add a masked card to PersonalDataManager.
  CreditCard masked_card = test::GetMaskedServerCard();
  masked_card.set_card_art_url(GURL("http://www.example.com/image.png"));
  masked_card.set_virtual_card_enrollment_state(
      CreditCard::VirtualCardEnrollmentState::kEnrolled);
  paydm().AddCreditCard(masked_card);

  EXPECT_CALL(filling_source_observer_,
              Run(controller(), IsFillingSourceAvailable(true)));
  ASSERT_TRUE(controller());
  controller()->RefreshSuggestions();

  std::optional<AccessorySheetData> result = controller()->GetSheetData();
  EXPECT_TRUE(result.has_value());
  // Verify both the virtual card and the masked server card are in the
  // suggestions.
  EXPECT_EQ(result->user_info_list().size(), 2u);
  // Verify card art is not shown for the virtual card.
  EXPECT_EQ(result->user_info_list()[0].icon_url(), GURL());
  // Verify card art is not shown for the masked server card.
  EXPECT_EQ(result->user_info_list()[1].icon_url(), GURL());
}

// Tests that promo codes are shown.
TEST_F(PaymentMethodAccessoryControllerTest,
       RefreshSuggestionsWithPromoCodeOffers) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kAutofillEnableWalletDirectOffers);
  CreditCard card = test::GetCreditCard();
  paydm().AddCreditCard(card);
  // Getting a promo code whose |merchant_origins| contains AutofillClient's
  // |last_committed_url_|.
  AutofillOfferData promo_code_valid = test::GetPromoCodeOfferData(
      /*origin=*/GURL(url()),
      /*is_expired=*/false);
  AutofillOfferData promo_code_origin_mismatch = test::GetPromoCodeOfferData(
      /*merchant_origin=*/GURL("https://someorigin.com"),
      /*is_expired=*/false);
  AutofillOfferData promo_code_expired = test::GetPromoCodeOfferData(
      /*origin=*/GURL(url()),
      /*is_expired=*/true);
  paydm().AddAutofillOfferData(promo_code_valid);
  paydm().AddAutofillOfferData(promo_code_origin_mismatch);
  paydm().AddAutofillOfferData(promo_code_expired);
  AccessorySheetData result(autofill::AccessoryTabType::CREDIT_CARDS,
                            /*user_info_title=*/std::u16string());

  EXPECT_CALL(filling_source_observer_,
              Run(controller(), IsFillingSourceAvailable(true)));
  ASSERT_TRUE(controller());
  controller()->RefreshSuggestions();

  // Only valid promo code should appear in the AccessorySheet.
  EXPECT_EQ(
      controller()->GetSheetData(),
      PaymentMethodAccessorySheetDataBuilder()
          .AddUserInfo(kVisaCard)
          .AppendField(
              AccessorySuggestionType::kCreditCardNumber,
              card.ObfuscatedNumberWithVisibleLastFourDigits(),
              /*text_to_fill=*/std::u16string(),
              /*a11y_description=*/
              card.ObfuscatedNumberWithVisibleLastFourDigits() + u" Visa",
              card.guid(),
              /*is_obfuscated=*/false,
              /*selectable=*/true)
          .AppendSimpleField(
              AccessorySuggestionType::kCreditCardExpirationMonth,
              card.Expiration2DigitMonthAsString())
          .AppendSimpleField(AccessorySuggestionType::kCreditCardExpirationYear,
                             card.Expiration4DigitYearAsString())
          .AppendSimpleField(AccessorySuggestionType::kCreditCardNameFull,
                             card.GetRawInfo(CREDIT_CARD_NAME_FULL))
          .AppendSimpleField(AccessorySuggestionType::kCreditCardCvc,
                             std::u16string())
          .AddPromoCodeInfo(
              base::ASCIIToUTF16(promo_code_valid.promo_code()),
              base::ASCIIToUTF16(
                  promo_code_valid.display_strings().value_prop_text))
          .Build());
}

// Tests that both credit cards and IBANs are shown.
TEST_F(PaymentMethodAccessoryControllerTest,
       RefreshSuggestionsWithCreditCardAndIbans) {
  CreditCard card = test::GetCreditCard();
  paydm().AddCreditCard(card);

  Iban iban;
  iban.set_value(std::u16string(test::kIbanValue16));
  std::string guid = paydm().AddAsLocalIban(iban);

  EXPECT_CALL(filling_source_observer_,
              Run(controller(), IsFillingSourceAvailable(true)));
  ASSERT_TRUE(controller());
  controller()->RefreshSuggestions();

  // IBANs should appear in the AccessorySheet.
  EXPECT_EQ(
      controller()->GetSheetData(),
      PaymentMethodAccessorySheetDataBuilder()
          .AddUserInfo(kVisaCard)
          .AppendField(
              AccessorySuggestionType::kCreditCardNumber,
              card.ObfuscatedNumberWithVisibleLastFourDigits(),
              /*text_to_fill=*/std::u16string(),
              /*a11y_description=*/
              card.ObfuscatedNumberWithVisibleLastFourDigits() + u" Visa",
              card.guid(),
              /*is_obfuscated=*/false,
              /*selectable=*/true)
          .AppendSimpleField(
              AccessorySuggestionType::kCreditCardExpirationMonth,
              card.Expiration2DigitMonthAsString())
          .AppendSimpleField(AccessorySuggestionType::kCreditCardExpirationYear,
                             card.Expiration4DigitYearAsString())
          .AppendSimpleField(AccessorySuggestionType::kCreditCardNameFull,
                             card.GetRawInfo(CREDIT_CARD_NAME_FULL))
          .AppendSimpleField(AccessorySuggestionType::kCreditCardCvc,
                             std::u16string())
          .AddIbanInfo(iban.GetIdentifierStringForAutofillDisplay(),
                       iban.value(), /*id=*/guid)
          .Build());
}

TEST_F(PaymentMethodAccessoryControllerTest, FetchLocalIban) {
  Iban iban;
  iban.set_value(std::u16string(test::kIbanValue16));
  std::string guid = paydm().AddAsLocalIban(iban);
  EXPECT_CALL(filling_source_observer_,
              Run(controller(), IsFillingSourceAvailable(true)));
  ASSERT_TRUE(controller());
  controller()->RefreshSuggestions();

  AccessorySheetField field =
      AccessorySheetField::Builder()
          .SetSuggestionType(AccessorySuggestionType::kIban)
          .SetDisplayText(iban.GetIdentifierStringForAutofillDisplay())
          .SetTextToFill(iban.value())
          .SetId(guid)
          .SetSelectable(true)
          .Build();

  content::RenderFrameHost* rfh = web_contents()->GetFocusedFrame();
  ASSERT_TRUE(rfh);
  FieldGlobalId field_id{.frame_token = LocalFrameToken(*rfh->GetFrameToken()),
                         .renderer_id = FieldRendererId(123)};

  EXPECT_CALL(iban_access_manager(), FetchValue(_, _))
      .WillOnce([&iban](const Suggestion::Payload& payload,
                        IbanAccessManager::OnIbanFetchedCallback callback) {
        std::move(callback).Run(iban.value());
      });

  EXPECT_CALL(
      autofill_manager(),
      FillOrPreviewField(mojom::ActionPersistence::kFill,
                         mojom::FieldActionType::kReplaceAll, FormGlobalId(),
                         field_id, iban.value(), FillingProduct::kIban,
                         std::optional<FieldType>(IBAN_VALUE)));

  controller()->OnFillingTriggered(field_id, field);
}

TEST_F(PaymentMethodAccessoryControllerTest, FetchServerIban) {
  Iban iban = test::GetServerIban();
  paydm().AddServerIban(iban);
  EXPECT_CALL(filling_source_observer_,
              Run(controller(), IsFillingSourceAvailable(true)));
  ASSERT_TRUE(controller());
  controller()->RefreshSuggestions();

  AccessorySheetField field =
      AccessorySheetField::Builder()
          .SetSuggestionType(AccessorySuggestionType::kIban)
          .SetDisplayText(iban.GetIdentifierStringForAutofillDisplay())
          .SetTextToFill(iban.value())
          .SetId(base::NumberToString(iban.instrument_id()))
          .SetSelectable(true)
          .Build();

  content::RenderFrameHost* rfh = web_contents()->GetFocusedFrame();
  ASSERT_TRUE(rfh);
  FieldGlobalId field_id{.frame_token = LocalFrameToken(*rfh->GetFrameToken()),
                         .renderer_id = FieldRendererId(123)};

  EXPECT_CALL(iban_access_manager(), FetchValue);

  controller()->OnFillingTriggered(field_id, field);
}

// Control for the deferred-fetch tests below: a card that arrives later is
// filled.
TEST_F(PaymentMethodAccessoryControllerTest, FillsCardAfterDeferredFetch) {
  AllowFillingSourceUpdates();
  CreditCard card = test::GetCreditCard();
  paydm().AddCreditCard(card);
  ASSERT_EQ(web_contents()->GetFocusedFrame(), main_rfh());
  const FieldGlobalId field_id = FieldInMainFrame();

  CreditCardAccessManager::OnCreditCardFetchedCallback pending_fetch =
      DeferCardFetch(field_id, card);
  ASSERT_TRUE(pending_fetch);

  EXPECT_CALL(
      autofill_manager(),
      FillOrPreviewField(mojom::ActionPersistence::kFill,
                         mojom::FieldActionType::kReplaceAll, FormGlobalId(),
                         field_id, card.number(), FillingProduct::kCreditCard,
                         std::optional<FieldType>(CREDIT_CARD_NUMBER)));
  std::move(pending_fetch).Run(card);
}

// Before pairing a field with the focused frame's origin and starting a fetch,
// the field ID must be valid and belong to the focused frame.
TEST_F(PaymentMethodAccessoryControllerTest,
       DoesNotFetchForEmptyOrUnfocusedField) {
  AllowFillingSourceUpdates();
  CreditCard card = test::GetCreditCard();
  paydm().AddCreditCard(card);
  Iban iban;
  iban.set_value(std::u16string(test::kIbanValue16));
  std::string guid = paydm().AddAsLocalIban(iban);
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");
  ASSERT_EQ(web_contents()->GetFocusedFrame(), main_rfh());

  const FieldGlobalId empty_field_id;
  const FieldGlobalId null_renderer_id{
      .frame_token = LocalFrameToken(*main_rfh()->GetFrameToken()),
      .renderer_id = FieldRendererId()};
  const FieldGlobalId unfocused_frame_field_id{
      .frame_token = LocalFrameToken(*subframe->GetFrameToken()),
      .renderer_id = FieldRendererId(123)};

  EXPECT_CALL(credit_card_access_manager(), FetchCreditCard).Times(0);
  EXPECT_CALL(iban_access_manager(), FetchValue).Times(0);
  EXPECT_CALL(autofill_manager(), FillOrPreviewField).Times(0);
  for (const FieldGlobalId& field_id :
       {empty_field_id, null_renderer_id, unfocused_frame_field_id}) {
    controller()->OnFillingTriggered(field_id, CardNumberField(card));
    controller()->OnFillingTriggered(field_id, IbanField(iban, guid));
  }
}

// The focused frame can commit another origin while a card is fetched. The
// card was requested for the old origin and must not be filled anymore. The
// frame stays the same here, so only the origin tells the difference.
// `content::OverrideLastCommittedOrigin()` changes the origin without a
// navigation. The origin-change tests in this file therefore show that the
// origins are compared, not that a real navigation keeps the frame.
TEST_F(PaymentMethodAccessoryControllerTest, DoesNotFillCardAfterOriginChange) {
  AllowFillingSourceUpdates();
  CreditCard card = test::GetCreditCard();
  paydm().AddCreditCard(card);
  ASSERT_EQ(web_contents()->GetFocusedFrame(), main_rfh());
  const FieldGlobalId field_id = FieldInMainFrame();

  CreditCardAccessManager::OnCreditCardFetchedCallback pending_fetch =
      DeferCardFetch(field_id, card);
  ASSERT_TRUE(pending_fetch);

  OverrideMainFrameOrigin(field_id);

  EXPECT_CALL(autofill_manager(), FillOrPreviewField).Times(0);
  std::move(pending_fetch).Run(card);
}

TEST_F(PaymentMethodAccessoryControllerTest,
       DoesNotFillCardAfterFocusMovesToOtherFrame) {
  AllowFillingSourceUpdates();
  CreditCard card = test::GetCreditCard();
  paydm().AddCreditCard(card);
  const FieldGlobalId field_id = FieldInMainFrame();

  CreditCardAccessManager::OnCreditCardFetchedCallback pending_fetch =
      DeferCardFetch(field_id, card);
  ASSERT_TRUE(pending_fetch);

  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");
  FocusWebContentsOnFrame(subframe);

  EXPECT_CALL(autofill_manager(), FillOrPreviewField).Times(0);
  std::move(pending_fetch).Run(card);
}

TEST_F(PaymentMethodAccessoryControllerTest,
       DoesNotFillCardAfterFocusedSubframeDetaches) {
  AllowFillingSourceUpdates();
  CreditCard card = test::GetCreditCard();
  paydm().AddCreditCard(card);
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");
  FocusWebContentsOnFrame(subframe);
  ASSERT_EQ(web_contents()->GetFocusedFrame(), subframe);
  const FieldGlobalId field_id{
      .frame_token = LocalFrameToken(*subframe->GetFrameToken()),
      .renderer_id = FieldRendererId(123)};

  CreditCardAccessManager::OnCreditCardFetchedCallback pending_fetch =
      DeferCardFetch(field_id, card);
  ASSERT_TRUE(pending_fetch);

  content::RenderFrameHostTester::For(subframe)->Detach();
  ASSERT_EQ(web_contents()->GetFocusedFrame(), nullptr);

  EXPECT_CALL(autofill_manager(), FillOrPreviewField).Times(0);
  std::move(pending_fetch).Run(card);
}

TEST_F(PaymentMethodAccessoryControllerTest, DoesNotFillIbanAfterOriginChange) {
  AllowFillingSourceUpdates();
  Iban iban;
  iban.set_value(std::u16string(test::kIbanValue16));
  std::string guid = paydm().AddAsLocalIban(iban);
  ASSERT_EQ(web_contents()->GetFocusedFrame(), main_rfh());
  const FieldGlobalId field_id = FieldInMainFrame();

  IbanAccessManager::OnIbanFetchedCallback pending_fetch =
      DeferIbanFetch(field_id, iban, guid);
  ASSERT_TRUE(pending_fetch);

  OverrideMainFrameOrigin(field_id);

  EXPECT_CALL(autofill_manager(), FillOrPreviewField).Times(0);
  std::move(pending_fetch).Run(iban.value());
}

// The user can tap a second item while the value of the first one is still
// fetched. Each value belongs to the field that was focused at its own tap.
TEST_F(PaymentMethodAccessoryControllerTest,
       FillsOverlappingFetchesIntoTheirOwnFields) {
  AllowFillingSourceUpdates();
  CreditCard card = test::GetCreditCard();
  paydm().AddCreditCard(card);
  Iban iban;
  iban.set_value(std::u16string(test::kIbanValue16));
  std::string guid = paydm().AddAsLocalIban(iban);
  ASSERT_EQ(web_contents()->GetFocusedFrame(), main_rfh());
  const FieldGlobalId card_field_id = FieldInMainFrame();
  FieldGlobalId iban_field_id = FieldInMainFrame();
  iban_field_id.renderer_id = FieldRendererId(456);

  CreditCardAccessManager::OnCreditCardFetchedCallback pending_card_fetch =
      DeferCardFetch(card_field_id, card);
  IbanAccessManager::OnIbanFetchedCallback pending_iban_fetch =
      DeferIbanFetch(iban_field_id, iban, guid);
  ASSERT_TRUE(pending_card_fetch);
  ASSERT_TRUE(pending_iban_fetch);

  EXPECT_CALL(autofill_manager(),
              FillOrPreviewField(mojom::ActionPersistence::kFill,
                                 mojom::FieldActionType::kReplaceAll,
                                 FormGlobalId(), card_field_id, card.number(),
                                 FillingProduct::kCreditCard,
                                 std::optional<FieldType>(CREDIT_CARD_NUMBER)));
  EXPECT_CALL(
      autofill_manager(),
      FillOrPreviewField(mojom::ActionPersistence::kFill,
                         mojom::FieldActionType::kReplaceAll, FormGlobalId(),
                         iban_field_id, iban.value(), FillingProduct::kIban,
                         std::optional<FieldType>(IBAN_VALUE)));
  std::move(pending_card_fetch).Run(card);
  std::move(pending_iban_fetch).Run(iban.value());
}

// A card is fetched for one origin. Then the frame shows another origin and
// the user taps an IBAN there. The card must not follow the later tap into the
// new origin. The IBAN was requested for the new origin and is filled.
TEST_F(PaymentMethodAccessoryControllerTest,
       DoesNotFillCardIntoOriginOfLaterTap) {
  AllowFillingSourceUpdates();
  CreditCard card = test::GetCreditCard();
  paydm().AddCreditCard(card);
  Iban iban;
  iban.set_value(std::u16string(test::kIbanValue16));
  std::string guid = paydm().AddAsLocalIban(iban);
  ASSERT_EQ(web_contents()->GetFocusedFrame(), main_rfh());
  const FieldGlobalId field_id = FieldInMainFrame();

  CreditCardAccessManager::OnCreditCardFetchedCallback pending_card_fetch =
      DeferCardFetch(field_id, card);
  ASSERT_TRUE(pending_card_fetch);

  OverrideMainFrameOrigin(field_id);

  IbanAccessManager::OnIbanFetchedCallback pending_iban_fetch =
      DeferIbanFetch(field_id, iban, guid);
  ASSERT_TRUE(pending_iban_fetch);

  EXPECT_CALL(autofill_manager(),
              FillOrPreviewField(_, _, _, _, card.number(), _, _))
      .Times(0);
  EXPECT_CALL(
      autofill_manager(),
      FillOrPreviewField(mojom::ActionPersistence::kFill,
                         mojom::FieldActionType::kReplaceAll, FormGlobalId(),
                         field_id, iban.value(), FillingProduct::kIban,
                         std::optional<FieldType>(IBAN_VALUE)));
  std::move(pending_card_fetch).Run(card);
  std::move(pending_iban_fetch).Run(iban.value());
}

// As above, but the later tap asks for a second card. The access manager
// ignores that request while the first card is fetched. The first card was
// requested for the old origin and must not be filled.
TEST_F(PaymentMethodAccessoryControllerTest,
       DoesNotFillCardAfterSecondCardTapOnOtherOrigin) {
  AllowFillingSourceUpdates();
  CreditCard card = test::GetCreditCard();
  CreditCard second_card = test::GetCreditCard2();
  paydm().AddCreditCard(card);
  paydm().AddCreditCard(second_card);
  ASSERT_EQ(web_contents()->GetFocusedFrame(), main_rfh());
  // Both cards must be known. Otherwise, the second tap names an unknown id.
  ASSERT_EQ(controller()->GetSheetData()->user_info_list().size(), 2u);
  const FieldGlobalId field_id = FieldInMainFrame();

  CreditCardAccessManager::OnCreditCardFetchedCallback pending_fetch =
      DeferCardFetch(field_id, card);
  ASSERT_TRUE(pending_fetch);

  OverrideMainFrameOrigin(field_id);
  // Like `CreditCardAccessManager` during an authentication, ignore the second
  // request while the first card fetch is still pending.
  EXPECT_CALL(credit_card_access_manager(), FetchCreditCard)
      .WillOnce(testing::Return());
  controller()->OnFillingTriggered(field_id, CardNumberField(second_card));

  EXPECT_CALL(autofill_manager(), FillOrPreviewField).Times(0);
  std::move(pending_fetch).Run(card);
}

TEST_F(PaymentMethodAccessoryControllerTest,
       RefreshSuggestionsWithLoyaltyCards) {
  LoyaltyCard loyalty_card = test::CreateLoyaltyCard();
  test_api(valuables_data_manager()).AddLoyaltyCard(loyalty_card);

  EXPECT_CALL(filling_source_observer_,
              Run(controller(), IsFillingSourceAvailable(true)));
  ASSERT_TRUE(controller());
  controller()->RefreshSuggestions();

  EXPECT_EQ(
      controller()->GetSheetData(),
      AccessorySheetData::Builder(
          AccessoryTabType::CREDIT_CARDS,
          /*user_info_title=*/
          l10n_util::GetStringUTF16(
              IDS_MANUAL_FILLING_CREDIT_CARD_SHEET_EMPTY_MESSAGE))
          .AddLoyaltyCardInfo(
              loyalty_card.merchant_name(), loyalty_card.program_logo(),
              base::UTF8ToUTF16(loyalty_card.loyalty_card_number()))
          .AppendFooterCommand(
              l10n_util::GetStringUTF16(
                  IDS_MANUAL_FILLING_CREDIT_CARD_SHEET_ALL_ADDRESSES_LINK),
              AccessoryAction::MANAGE_CREDIT_CARDS)
          .AppendFooterCommand(
              l10n_util::GetStringUTF16(
                  IDS_MANUAL_FILLING_CREDIT_CARD_SHEET_ALL_LOYALTY_CARDS_LINK),
              AccessoryAction::MANAGE_LOYALTY_CARDS)
          .Build());
}

TEST_F(PaymentMethodAccessoryControllerTest, LoyaltyCardDataIsChangedBySync) {
  {
    InSequence seq;
    // First, there're no loyalty cards, so the filling source is not available.
    EXPECT_CALL(filling_source_observer_,
                Run(controller(), IsFillingSourceAvailable(false)));
    // The filling source should become available after a loyalty card is added.
    EXPECT_CALL(filling_source_observer_,
                Run(controller(), IsFillingSourceAvailable(true)));
  }

  ASSERT_TRUE(controller());
  controller()->RefreshSuggestions();
  EXPECT_EQ(
      controller()->GetSheetData(),
      AccessorySheetData::Builder(
          AccessoryTabType::CREDIT_CARDS,
          /*user_info_title=*/
          l10n_util::GetStringUTF16(
              IDS_MANUAL_FILLING_CREDIT_CARD_SHEET_EMPTY_MESSAGE))
          .AppendFooterCommand(
              l10n_util::GetStringUTF16(
                  IDS_MANUAL_FILLING_CREDIT_CARD_SHEET_ALL_ADDRESSES_LINK),
              AccessoryAction::MANAGE_CREDIT_CARDS)
          .Build());

  LoyaltyCard loyalty_card = test::CreateLoyaltyCard();
  test_api(valuables_data_manager()).AddLoyaltyCard(loyalty_card);
  test_api(valuables_data_manager()).NotifyObservers();

  EXPECT_EQ(
      controller()->GetSheetData(),
      AccessorySheetData::Builder(
          AccessoryTabType::CREDIT_CARDS,
          /*user_info_title=*/
          l10n_util::GetStringUTF16(
              IDS_MANUAL_FILLING_CREDIT_CARD_SHEET_EMPTY_MESSAGE))
          .AddLoyaltyCardInfo(
              loyalty_card.merchant_name(), loyalty_card.program_logo(),
              base::UTF8ToUTF16(loyalty_card.loyalty_card_number()))
          .AppendFooterCommand(
              l10n_util::GetStringUTF16(
                  IDS_MANUAL_FILLING_CREDIT_CARD_SHEET_ALL_ADDRESSES_LINK),
              AccessoryAction::MANAGE_CREDIT_CARDS)
          .AppendFooterCommand(
              l10n_util::GetStringUTF16(
                  IDS_MANUAL_FILLING_CREDIT_CARD_SHEET_ALL_LOYALTY_CARDS_LINK),
              AccessoryAction::MANAGE_LOYALTY_CARDS)
          .Build());
}

TEST_F(PaymentMethodAccessoryControllerTest, FillLoyaltyCardNumber) {
  content::RenderFrameHost* rfh = web_contents()->GetFocusedFrame();
  ASSERT_TRUE(rfh);
  FieldGlobalId field_id{.frame_token = LocalFrameToken(*rfh->GetFrameToken()),
                         .renderer_id = FieldRendererId(123)};

  LoyaltyCard loyalty_card = test::CreateLoyaltyCard();
  LoyaltyCardInfo loyalty_card_info(
      loyalty_card.merchant_name(), loyalty_card.program_logo(),
      base::UTF8ToUTF16(loyalty_card.loyalty_card_number()));
  EXPECT_CALL(
      autofill_manager(),
      FillOrPreviewField(mojom::ActionPersistence::kFill,
                         mojom::FieldActionType::kReplaceAll, FormGlobalId(),
                         field_id, loyalty_card_info.value().text_to_fill(),
                         FillingProduct::kLoyaltyCard,
                         std::optional<FieldType>(LOYALTY_MEMBERSHIP_ID)));

  controller()->OnFillingTriggered(field_id, loyalty_card_info.value());
}

// The field id handed to the controller can name a frame that lost focus in
// the meantime. Values that are filled without a fetch must not go there.
TEST_F(PaymentMethodAccessoryControllerTest, DoesNotFillFieldOfUnfocusedFrame) {
  content::RenderFrameHost* child =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("child");
  ASSERT_EQ(web_contents()->GetFocusedFrame(), main_rfh());
  const FieldGlobalId field_id{
      .frame_token = LocalFrameToken(*child->GetFrameToken()),
      .renderer_id = FieldRendererId(123)};
  LoyaltyCard loyalty_card = test::CreateLoyaltyCard();

  EXPECT_CALL(autofill_manager(), FillOrPreviewField).Times(0);
  {
    SCOPED_TRACE("CVC");
    controller()->OnFillingTriggered(
        field_id,
        AccessorySheetField::Builder()
            .SetSuggestionType(AccessorySuggestionType::kCreditCardCvc)
            .SetDisplayText(u"123")
            .SetTextToFill(u"123")
            .SetSelectable(true)
            .Build());
  }
  {
    SCOPED_TRACE("promo code");
    controller()->OnFillingTriggered(
        field_id, PromoCodeInfo(u"PROMO", u"10% off").promo_code());
  }
  {
    SCOPED_TRACE("loyalty card");
    controller()->OnFillingTriggered(
        field_id, LoyaltyCardInfo(
                      loyalty_card.merchant_name(), loyalty_card.program_logo(),
                      base::UTF8ToUTF16(loyalty_card.loyalty_card_number()))
                      .value());
  }
}

// For a field in a frame that lost focus, the controller must not even start
// to fetch the value.
TEST_F(PaymentMethodAccessoryControllerTest,
       DoesNotFetchIbanForFieldOfUnfocusedFrame) {
  EXPECT_CALL(filling_source_observer_, Run).Times(testing::AnyNumber());
  Iban iban;
  iban.set_value(std::u16string(test::kIbanValue16));
  std::string guid = paydm().AddAsLocalIban(iban);
  content::RenderFrameHost* child =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("child");
  ASSERT_EQ(web_contents()->GetFocusedFrame(), main_rfh());
  const FieldGlobalId field_id{
      .frame_token = LocalFrameToken(*child->GetFrameToken()),
      .renderer_id = FieldRendererId(123)};

  EXPECT_CALL(iban_access_manager(), FetchValue).Times(0);
  EXPECT_CALL(autofill_manager(), FillOrPreviewField).Times(0);
  controller()->OnFillingTriggered(
      field_id,
      AccessorySheetField::Builder()
          .SetSuggestionType(AccessorySuggestionType::kIban)
          .SetDisplayText(iban.GetIdentifierStringForAutofillDisplay())
          .SetTextToFill(iban.value())
          .SetId(guid)
          .SetSelectable(true)
          .Build());
}

// The same for a card: its fetch is what asks the user to authenticate.
TEST_F(PaymentMethodAccessoryControllerTest,
       DoesNotFetchCardForFieldOfUnfocusedFrame) {
  EXPECT_CALL(filling_source_observer_, Run).Times(testing::AnyNumber());
  CreditCard card = test::GetCreditCard();
  paydm().AddCreditCard(card);
  content::RenderFrameHost* child =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("child");
  ASSERT_EQ(web_contents()->GetFocusedFrame(), main_rfh());
  const FieldGlobalId field_id{
      .frame_token = LocalFrameToken(*child->GetFrameToken()),
      .renderer_id = FieldRendererId(123)};

  EXPECT_CALL(credit_card_access_manager(), FetchCreditCard).Times(0);
  EXPECT_CALL(autofill_manager(), FillOrPreviewField).Times(0);
  controller()->OnFillingTriggered(
      field_id,
      AccessorySheetField::Builder()
          .SetSuggestionType(AccessorySuggestionType::kCreditCardNumber)
          .SetDisplayText(card.ObfuscatedNumberWithVisibleLastFourDigits())
          .SetId(card.guid())
          .SetSelectable(true)
          .Build());
}

class PaymentMethodAccessoryControllerTestForBnpl
    : public PaymentMethodAccessoryControllerTestBase {
 public:
  PaymentMethodAccessoryControllerTestForBnpl()
      : PaymentMethodAccessoryControllerTestBase(GURL("https://example.com")) {}
};

TEST_F(PaymentMethodAccessoryControllerTestForBnpl,
       RefreshSuggestionsWithCachedBnplCard) {
  test::AutofillUnitTestEnvironment autofill_test_environment;
  CreditCard bnpl_card = test::GetVirtualCard();
  bnpl_card.set_issuer_id(kBnplAffirmIssuerId);
  bnpl_card.SetNickname(BnplIssuerIdToDisplayName(
      ConvertToBnplIssuerIdEnum(bnpl_card.issuer_id())));
  bnpl_card.set_is_bnpl_card(true);
  bnpl_card.set_guid("bnpl-card-guid");
  bnpl_card.set_virtual_card_enrollment_state(
      CreditCard::VirtualCardEnrollmentState::kUnspecified);

  FormData form = test::GetFormData({
      .fields = {{.role = CREDIT_CARD_NUMBER}},
      .url = "https://example.com/",
  });
  autofill_manager().OnAskForValuesToFillTest(
      form, form.fields().front().global_id());
  autofill_manager().FillOrPreviewForm(
      mojom::ActionPersistence::kFill, form.global_id(),
      form.fields().front().global_id(), FillingProduct::kCreditCard,
      FillingPayload(&bnpl_card),
      AutofillTriggerSource::kKeyboardAccessoryOrBottomSheet,
      /*require_user_confirmation=*/false,
      /*blocked_fields=*/{});

  std::u16string cvc = u"123";
  autofill_manager().GetCreditCardAccessManager()->CacheUnmaskedCardInfo(
      bnpl_card, cvc);
  paydm().AddCreditCard(bnpl_card);

  EXPECT_CALL(filling_source_observer_,
              Run(controller(), IsFillingSourceAvailable(true)));
  ASSERT_TRUE(controller());
  controller()->RefreshSuggestions();

  std::u16string card_number_for_display = bnpl_card.FullDigitsForDisplay();
  std::u16string card_number_for_fill =
      bnpl_card.GetRawInfo(CREDIT_CARD_NUMBER);
  std::u16string unmasked_a11y = card_number_for_fill + u" " + u"Affirm";

  EXPECT_EQ(
      controller()->GetSheetData(),
      PaymentMethodAccessorySheetDataBuilder()
          .AddUserInfo(bnpl_card.issuer_id())
          .AppendField(
              /*suggestion_type=*/AccessorySuggestionType::kCreditCardNumber,
              /*display_text=*/card_number_for_display,
              /*text_to_fill=*/card_number_for_fill,
              /*a11y_description=*/unmasked_a11y,
              /*id=*/std::string(),
              /*is_obfuscated=*/false,
              /*selectable=*/true)
          .AppendSimpleField(
              AccessorySuggestionType::kCreditCardExpirationMonth,
              bnpl_card.Expiration2DigitMonthAsString())
          .AppendSimpleField(AccessorySuggestionType::kCreditCardExpirationYear,
                             bnpl_card.Expiration4DigitYearAsString())
          .AppendSimpleField(AccessorySuggestionType::kCreditCardNameFull,
                             bnpl_card.GetRawInfo(CREDIT_CARD_NAME_FULL))
          .AppendSimpleField(AccessorySuggestionType::kCreditCardCvc, cvc)
          .Build());
}

// Fixture in which no frame of the WebContents is focused.
class PaymentMethodAccessoryControllerNoFocusedFrameTest
    : public ChromeRenderViewHostTestHarness {
 protected:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    NavigateAndCommit(GURL("https://example.com"));
    PaymentMethodAccessoryControllerImpl::CreateForWebContentsForTesting(
        web_contents(), /*payments_data_manager=*/nullptr,
        /*valuables_data_manager=*/nullptr, /*af_manager=*/nullptr);
  }

  PaymentMethodAccessoryControllerImpl* controller() {
    return PaymentMethodAccessoryControllerImpl::FromWebContents(
        web_contents());
  }
};

// The public entry points check for a focused frame before they ask for the
// manager.
TEST_F(PaymentMethodAccessoryControllerNoFocusedFrameTest,
       PublicEntryPointsAreGuarded) {
  ASSERT_FALSE(web_contents()->GetFocusedFrame());
  base::MockCallback<AccessoryController::FillingSourceObserver> observer;
  controller()->RegisterFillingSourceObserver(observer.Get());

  EXPECT_CALL(observer, Run(controller(), IsFillingSourceAvailable(false)));
  controller()->RefreshSuggestions();
  EXPECT_TRUE(controller()->GetSheetData());
  controller()->OnFillingTriggered(
      FieldGlobalId(),
      AccessorySheetField::Builder()
          .SetSuggestionType(AccessorySuggestionType::kCreditCardNumber)
          .SetId("some-id")
          .Build());
}

// The next test calls the internal getter via test_api directly. No public
// entry point reaches it without a focused frame (see the test above), so this
// test only pins that the getter itself tolerates a missing frame.
TEST_F(PaymentMethodAccessoryControllerNoFocusedFrameTest,
       GetAutofillManagerReturnsNull) {
  ASSERT_FALSE(web_contents()->GetFocusedFrame());
  EXPECT_FALSE(test_api(controller()).GetAutofillManager());
}

class PlatformAutofillTestClient : public TestContentAutofillClient {
 public:
  using TestContentAutofillClient::TestContentAutofillClient;

  bool HasPersonalDataManager() const override { return false; }

  TestPersonalDataManager& GetPersonalDataManager() override { NOTREACHED(); }

  bool UsesPlatformAutofill() const override { return true; }

  std::unique_ptr<AutofillManager> CreateManager(
      base::PassKey<ContentAutofillDriver> pass_key,
      ContentAutofillDriver& driver) override {
    return std::make_unique<testing::NiceMock<MockAutofillManager>>(&driver);
  }
};

class PaymentMethodAccessoryControllerPlatformAutofillTest
    : public ChromeRenderViewHostTestHarness {
 protected:
  TestAutofillClientInjector<PlatformAutofillTestClient>
      autofill_client_injector_;
};

TEST_F(PaymentMethodAccessoryControllerPlatformAutofillTest,
       DoesNotCrashWhenUsingPlatformAutofill) {
  NavigateAndCommit(GURL("https://example.com"));
  FocusWebContentsOnMainFrame();

  PaymentMethodAccessoryController* controller =
      PaymentMethodAccessoryController::GetOrCreate(web_contents());
  ASSERT_TRUE(controller);

  base::MockCallback<AccessoryController::FillingSourceObserver> observer;
  controller->RegisterFillingSourceObserver(observer.Get());
  EXPECT_CALL(observer, Run(controller, IsFillingSourceAvailable(false)));
  controller->RefreshSuggestions();

  EXPECT_EQ(
      controller->GetSheetData(),
      AccessorySheetData::Builder(
          AccessoryTabType::CREDIT_CARDS,
          l10n_util::GetStringUTF16(
              IDS_MANUAL_FILLING_CREDIT_CARD_SHEET_EMPTY_MESSAGE))
          .AppendFooterCommand(
              l10n_util::GetStringUTF16(
                  IDS_MANUAL_FILLING_CREDIT_CARD_SHEET_ALL_ADDRESSES_LINK),
              AccessoryAction::MANAGE_CREDIT_CARDS)
          .Build());
}

}  // namespace autofill
