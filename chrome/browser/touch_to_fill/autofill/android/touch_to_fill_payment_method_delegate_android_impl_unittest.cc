// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/touch_to_fill/autofill/android/touch_to_fill_payment_method_delegate_android_impl.h"

#include <optional>
#include <vector>

#include "base/functional/callback.h"
#include "base/notreached.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/gmock_move_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/types/expected.h"
#include "components/autofill/core/browser/autofill_field.h"
#include "components/autofill/core/browser/data_manager/payments/payments_data_manager.h"
#include "components/autofill/core/browser/data_manager/valuables/valuables_data_manager.h"
#include "components/autofill/core/browser/data_manager/valuables/valuables_data_manager_test_api.h"
#include "components/autofill/core/browser/data_model/payments/credit_card.h"
#include "components/autofill/core/browser/data_model/valuables/loyalty_card.h"
#include "components/autofill/core/browser/filling/filling_product.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/autofill/core/browser/foundations/autofill_manager_test_api.h"
#include "components/autofill/core/browser/foundations/mock_autofill_manager_observer.h"
#include "components/autofill/core/browser/foundations/test_autofill_client.h"
#include "components/autofill/core/browser/foundations/test_autofill_driver.h"
#include "components/autofill/core/browser/foundations/test_browser_autofill_manager.h"
#include "components/autofill/core/browser/foundations/with_test_autofill_client_driver_manager.h"
#include "components/autofill/core/browser/payments/iban_access_manager.h"
#include "components/autofill/core/browser/payments/payments_autofill_client.h"
#include "components/autofill/core/browser/suggestions/payments/payments_suggestion_generator_util.h"
#include "components/autofill/core/browser/suggestions/suggestion.h"
#include "components/autofill/core/browser/suggestions/suggestion_type.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/browser/test_utils/valuables_data_test_util.h"
#include "components/autofill/core/browser/ui/autofill_external_delegate.h"
#include "components/autofill/core/common/autofill_clock.h"
#include "components/autofill/core/common/autofill_constants.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/autofill/core/common/form_data_test_api.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom-shared.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace autofill {
namespace {

using test::CreateTestCreditCardFormData;
using ::testing::_;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::ElementsAreArray;
using ::testing::Field;
using ::testing::IsEmpty;
using ::testing::Matcher;
using ::testing::NiceMock;
using ::testing::Optional;
using ::testing::Pointee;
using ::testing::Property;
using ::testing::Ref;
using ::testing::Return;
using ::testing::UnorderedElementsAre;

Matcher<Suggestion> EqualsSuggestionFields(const std::u16string& main_text,
                                           const std::u16string& minor_text,
                                           bool is_selectable) {
  return AllOf(
      Field(&Suggestion::main_text,
            Suggestion::Text(main_text, Suggestion::Text::IsPrimary(false))),
      Field(&Suggestion::minor_texts,
            std::vector<Suggestion::Text>{Suggestion::Text(minor_text)}),
      Property(&Suggestion::IsSelectable, is_selectable));
}

class MockPaymentsAutofillClient : public payments::TestPaymentsAutofillClient {
 public:
  explicit MockPaymentsAutofillClient(AutofillClient* client)
      : payments::TestPaymentsAutofillClient(client) {}
  MockPaymentsAutofillClient(const MockPaymentsAutofillClient&) = delete;
  MockPaymentsAutofillClient& operator=(const MockPaymentsAutofillClient&) =
      delete;
  ~MockPaymentsAutofillClient() override = default;

  MOCK_METHOD(void,
              ScanCreditCard,
              (CreditCardScanCallback callback),
              (override));
  MOCK_METHOD(bool,
              ShowTouchToFillCreditCard,
              ((base::WeakPtr<TouchToFillPaymentMethodDelegate> delegate),
               (base::span<const Suggestion> suggestions)),
              (override));
  MOCK_METHOD(bool,
              ShowTouchToFillIban,
              (base::WeakPtr<TouchToFillPaymentMethodDelegate> delegate,
               base::span<const Iban> ibans_to_suggest),
              (override));
  MOCK_METHOD(bool,
              ShowTouchToFillAffiliatedLoyaltyCard,
              (base::WeakPtr<TouchToFillPaymentMethodDelegate> delegate,
               std::vector<LoyaltyCard> loyalty_cards_to_suggest),
              (override));
  MOCK_METHOD(bool,
              ShowTouchToFillForAllLoyaltyCards,
              (base::WeakPtr<TouchToFillPaymentMethodDelegate> delegate,
               std::vector<LoyaltyCard> loyalty_cards_to_suggest),
              (override));
  MOCK_METHOD(void, HideTouchToFillPaymentMethod, (), (override));

  void ExpectDelegateWeakPtrFromShowInvalidatedOnHideForCards() {
    EXPECT_CALL(*this, ShowTouchToFillCreditCard)
        .WillOnce(
            [this](base::WeakPtr<TouchToFillPaymentMethodDelegate> delegate,
                   base::span<const Suggestion> suggestions) {
              captured_delegate_ = delegate;
              return true;
            });
    EXPECT_CALL(*this, HideTouchToFillPaymentMethod).WillOnce([this] {
      EXPECT_FALSE(captured_delegate_);
    });
  }

  void ExpectDelegateWeakPtrFromShowInvalidatedOnHideForIbans() {
    EXPECT_CALL(*this, ShowTouchToFillIban)
        .WillOnce(
            [this](base::WeakPtr<TouchToFillPaymentMethodDelegate> delegate,
                   base::span<const Iban> ibans_to_suggest) {
              captured_delegate_ = delegate;
              return true;
            });
    EXPECT_CALL(*this, HideTouchToFillPaymentMethod).WillOnce([this] {
      EXPECT_FALSE(captured_delegate_);
    });
  }

  void
  ExpectDelegateWeakPtrFromShowInvalidatedOnHideForAffiliatedLoyaltyCards() {
    EXPECT_CALL(*this, ShowTouchToFillAffiliatedLoyaltyCard)
        .WillOnce(
            [this](base::WeakPtr<TouchToFillPaymentMethodDelegate> delegate,
                   base::span<const LoyaltyCard> loyalty_cards_to_suggest) {
              captured_delegate_ = delegate;
              return true;
            });
    EXPECT_CALL(*this, HideTouchToFillPaymentMethod).WillOnce([this] {
      EXPECT_FALSE(captured_delegate_);
    });
  }

  void ExpectDelegateWeakPtrFromShowInvalidatedOnHideForAllLoyaltyCards() {
    EXPECT_CALL(*this, ShowTouchToFillForAllLoyaltyCards)
        .WillOnce(
            [this](base::WeakPtr<TouchToFillPaymentMethodDelegate> delegate,
                   base::span<const LoyaltyCard> loyalty_cards_to_suggest) {
              captured_delegate_ = delegate;
              return true;
            });
    EXPECT_CALL(*this, HideTouchToFillPaymentMethod).WillOnce([this] {
      EXPECT_FALSE(captured_delegate_);
    });
  }

 private:
  base::WeakPtr<TouchToFillPaymentMethodDelegate> captured_delegate_;
};

class MockAutofillClient : public TestAutofillClient {
 public:
  MockAutofillClient() {
    set_payments_autofill_client(
        std::make_unique<MockPaymentsAutofillClient>(this));
  }
  MockAutofillClient(const MockAutofillClient&) = delete;
  MockAutofillClient& operator=(const MockAutofillClient&) = delete;
  ~MockAutofillClient() override = default;

  MOCK_METHOD(void, ShowAutofillSettings, (SuggestionType), (override));
  MOCK_METHOD(void,
              HideSuggestions,
              (SuggestionHidingReason reason,
               std::optional<FillingProduct> product),
              (override));
};

class MockBrowserAutofillManager : public TestBrowserAutofillManager {
 public:
  explicit MockBrowserAutofillManager(TestAutofillDriver* driver)
      : TestBrowserAutofillManager(driver) {}
  MockBrowserAutofillManager(const MockBrowserAutofillManager&) = delete;
  MockBrowserAutofillManager& operator=(const MockBrowserAutofillManager&) =
      delete;
  ~MockBrowserAutofillManager() override = default;

  MOCK_METHOD(void,
              FillOrPreviewForm,
              (mojom::ActionPersistence action_persistence,
               const FormGlobalId& form_id,
               const FieldGlobalId& field_id,
               FillingProduct filling_product,
               const FillingPayload& filling_payload,
               AutofillTriggerSource trigger_source,
               bool require_user_confirmation,
               const base::flat_set<FieldGlobalId>& blocked_fields),
              (override));
  MOCK_METHOD(void,
              FillOrPreviewField,
              (mojom::ActionPersistence action_persistence,
               mojom::FieldActionType action_type,
               const FormGlobalId& form_id,
               const FieldGlobalId& field_id,
               const std::u16string& value,
               FillingProduct filling_product,
               std::optional<FieldType> field_type),
              (override));
  MOCK_METHOD(bool, CanShowAutofillUi, (), (const, override));
  MOCK_METHOD(AutofillField*,
              GetAutofillField,
              (const FormData& form, const FormFieldData& field));
  MOCK_METHOD(void,
              LogAndRecordLoyaltyCardFill,
              (const LoyaltyCard&, const FormGlobalId&, const FieldGlobalId&),
              (override));
};

class TouchToFillPaymentMethodDelegateAndroidImplUnitTest
    : public testing::Test,
      public WithTestAutofillClientDriverManager<
          NiceMock<MockAutofillClient>,
          TestAutofillDriver,
          NiceMock<MockBrowserAutofillManager>,
          MockPaymentsAutofillClient> {
 public:
  TouchToFillPaymentMethodDelegateAndroidImplUnitTest() {
    features_.InitAndEnableFeature(
        features::kAutofillEnableBuyNowPayLaterSyncing);
    // Some date after in the 2000s because Autofill doesn't allow expiration
    // dates before 2000.
    task_environment_.AdvanceClock(base::Days(365 * 50));
  }

 protected:
  void SetUp() override {
    InitAutofillClient();
    CreateAndActivateAutofillDriver();

    auto touch_to_fill_delegate =
        std::make_unique<TouchToFillPaymentMethodDelegateAndroidImpl>(&autofill_manager());
    touch_to_fill_delegate_ = touch_to_fill_delegate.get();
    base::WeakPtr<TouchToFillPaymentMethodDelegateAndroidImpl> touch_to_fill_delegate_weak =
        touch_to_fill_delegate->GetWeakPtr();
    autofill_manager().set_touch_to_fill_payment_method_delegate(
        std::move(touch_to_fill_delegate));

    // Default setup for successful `TryToShowTouchToFill`.
    ON_CALL(autofill_manager(), CanShowAutofillUi).WillByDefault(Return(true));
    ON_CALL(payments_autofill_client(), ShowTouchToFillCreditCard)
        .WillByDefault(Return(true));
    ON_CALL(payments_autofill_client(), ShowTouchToFillIban)
        .WillByDefault(Return(true));
    ON_CALL(payments_autofill_client(), ShowTouchToFillAffiliatedLoyaltyCard)
        .WillByDefault(Return(true));
    ON_CALL(payments_autofill_client(), ShowTouchToFillForAllLoyaltyCards)
        .WillByDefault(Return(true));
    // Calling HideTouchToFillPaymentMethod in production code leads to that
    // OnDismissed gets triggered (HideTouchToFillPaymentMethod calls
    // view->Hide() on java side, which in its turn triggers onDismissed). Here
    // we mock this call.
    ON_CALL(payments_autofill_client(), HideTouchToFillPaymentMethod)
        .WillByDefault([delegate = touch_to_fill_delegate_weak] {
          if (delegate) {
            delegate->OnDismissed(/*dismissed_by_user=*/false,
                                  /*should_reshow=*/false);
          }
        });
  }

  void set_last_committed_primary_main_frame_url(const GURL& url) {
    autofill_client().set_last_committed_primary_main_frame_url(url);
    for (auto& field : test_api(form_).fields()) {
      field.set_origin(url::Origin::Create(url));
    }
  }

  // Helper method to add the given `card` and create a card form.
  void ConfigureForCreditCards(const CreditCard& card) {
    form_ = test::CreateTestCreditCardFormData(/*is_https=*/true,
                                               /*use_month_type=*/false);
    test_api(form_).field(0).set_is_focusable(true);
    autofill_client()
        .GetPersonalDataManager()
        .payments_data_manager()
        .AddCreditCard(card);
  }

  // Helper method to add an IBAN and create an IBAN form.
  std::string ConfigureForIbans() {
    Iban iban;
    iban.set_value(std::u16string(test::kIbanValue16));
    std::string guid = autofill_client()
                           .GetPersonalDataManager()
                           .test_payments_data_manager()
                           .AddAsLocalIban(std::move(iban));
    form_ = test::CreateTestIbanFormData(/*value=*/"");
    test_api(form_).field(0).set_is_focusable(true);
    return guid;
  }

  void ConfigureForLoyaltyCards() {
    LoyaltyCard loyalty_card = test::CreateLoyaltyCard();
    // The touch-to-fill bottom sheet is shown only if the user has at least
    // 1 saved loyalty card.
    test_api(*autofill_client().GetValuablesDataManager())
        .AddLoyaltyCard(loyalty_card);
    form_ = test::CreateTestLoyaltyCardFormData();
    test_api(form_).field(0).set_is_focusable(true);
    // The current URL matches the loyalty card merchant domain.
    set_last_committed_primary_main_frame_url(GURL("https://domain.example"));
  }

  void OnFormsSeen() {
    if (!autofill_manager().FindCachedFormById(form_.global_id())) {
      autofill_manager().OnFormsSeen(
          {form_}, {}, autofill::AutofillManagerTestApi::pass_key());
    }
  }

  void IntendsToShowTouchToFill(bool expected_success) {
    OnFormsSeen();
    EXPECT_EQ(expected_success,
              touch_to_fill_delegate_->IntendsToShowTouchToFill(
                  form_.global_id(), form_.fields()[0].global_id()));
  }

  void TryToShowTouchToFill(bool expected_success) {
    EXPECT_CALL(autofill_client(),
                HideSuggestions(
                    SuggestionHidingReason::kOverlappingWithTouchToFillSurface,
                    testing::Eq(std::nullopt)))
        .Times(expected_success ? 1 : 0);

    OnFormsSeen();
    EXPECT_EQ(expected_success, touch_to_fill_delegate_->TryToShowTouchToFill(
                                    form_, form_.fields()[0]));
    EXPECT_EQ(expected_success,
              touch_to_fill_delegate_->IsShowingTouchToFill());
  }

  void TryShowTouchToFillForAllLoyaltyCards(bool expected_success) {
    EXPECT_CALL(autofill_client(),
                HideSuggestions(
                    SuggestionHidingReason::kOverlappingWithTouchToFillSurface,
                    testing::Eq(std::nullopt)))
        .Times(expected_success ? 1 : 0);

    OnFormsSeen();
    EXPECT_EQ(expected_success,
              touch_to_fill_delegate_->ShowTouchToFillForAllLoyaltyCards(
                  form_, form_.fields()[0]));
    EXPECT_EQ(expected_success,
              touch_to_fill_delegate_->IsShowingTouchToFill());
  }

  FormData form_;

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  test::AutofillUnitTestEnvironment autofill_test_environment_;
  base::test::ScopedFeatureList features_;
  raw_ptr<TouchToFillPaymentMethodDelegateAndroidImpl> touch_to_fill_delegate_;
  base::HistogramTester histogram_tester_;
};

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplUnitTest,
       BnplSuggestionSelected_WithValidAmount) {
  std::optional<int64_t> extracted_amount = 12345;
  EXPECT_CALL(*autofill_manager().GetPaymentsBnplManager(),
              OnUserDecisionToUseBnpl(extracted_amount, _));

  touch_to_fill_delegate_->BnplSuggestionSelected(extracted_amount);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplUnitTest,
       BnplSuggestionSelected_WithNullAmount) {
  EXPECT_CALL(*autofill_manager().GetPaymentsBnplManager(),
              OnUserDecisionToUseBnpl(testing::Eq(std::nullopt), _));

  touch_to_fill_delegate_->BnplSuggestionSelected(
      /*extracted_amount=*/std::nullopt);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplUnitTest,
       TryToShowTouchToFillFailsIfPaymentsBlockedByPolicy) {
  ConfigureForCreditCards(test::GetCreditCard());
  autofill_client().SetAutofillTypeBlockedByPolicy(
      AutofillClient::AutofillPolicyDataCategory::kPayments, true);

  IntendsToShowTouchToFill(/*expected_success=*/false);
  TryToShowTouchToFill(/*expected_success=*/false);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplUnitTest,
       BnplSuggestionSelected_CallbackFillsForm) {
  CreditCard test_card = test::GetCreditCard();

  ConfigureForCreditCards(test_card);
  TryToShowTouchToFill(/*expected_success=*/true);

  base::OnceCallback<void(const CreditCard&)> captured_callback;
  EXPECT_CALL(*autofill_manager().GetPaymentsBnplManager(),
              OnUserDecisionToUseBnpl)
      .WillOnce(MoveArg<1>(&captured_callback));

  touch_to_fill_delegate_->BnplSuggestionSelected(
      /*extracted_amount=*/12345);
  ASSERT_TRUE(captured_callback);

  EXPECT_CALL(autofill_manager(),
              FillOrPreviewForm(
                  mojom::ActionPersistence::kFill, form_.global_id(),
                  form_.fields()[0].global_id(), FillingProduct::kCreditCard,
                  ::testing::VariantWith<const CreditCard*>(Pointee(test_card)),
                  AutofillTriggerSource::kKeyboardAccessoryOrBottomSheet,
                  /*require_user_confirmation=*/false, _));

  // Run the captured callback, simulating a successful VCN fetch.
  std::move(captured_callback).Run(test_card);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplUnitTest,
       BnplSuggestionSelected_CallbackDoesNothingAfterDelegateReset) {
  CreditCard test_card = test::GetCreditCard();

  ConfigureForCreditCards(test_card);
  TryToShowTouchToFill(/*expected_success=*/true);

  base::OnceCallback<void(const CreditCard&)> captured_callback;
  EXPECT_CALL(*autofill_manager().GetPaymentsBnplManager(),
              OnUserDecisionToUseBnpl)
      .WillOnce(MoveArg<1>(&captured_callback));

  touch_to_fill_delegate_->BnplSuggestionSelected(
      /*extracted_amount=*/12345);
  ASSERT_TRUE(captured_callback);

  // Expect FillOrPreviewForm is not called after delegate is reset.
  autofill_manager().set_touch_to_fill_payment_method_delegate(nullptr);
  EXPECT_CALL(autofill_manager(), FillOrPreviewForm).Times(0);

  std::move(captured_callback).Run(test_card);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplUnitTest,
       BnplSuggestionSelected_PreservesTargetFieldAcrossSubsequentShowAttempt) {
  CreditCard test_card = test::GetCreditCard();

  ConfigureForCreditCards(test_card);
  TryToShowTouchToFill(/*expected_success=*/true);

  base::OnceCallback<void(const CreditCard&)> captured_callback;
  EXPECT_CALL(*autofill_manager().GetPaymentsBnplManager(),
              OnUserDecisionToUseBnpl)
      .WillOnce(MoveArg<1>(&captured_callback));

  touch_to_fill_delegate_->BnplSuggestionSelected(
      /*extracted_amount=*/12345);
  ASSERT_TRUE(captured_callback);

  touch_to_fill_delegate_->OnDismissed(/*dismissed_by_user=*/false,
                                       /*should_reshow=*/false);

  FormData other_form = test::CreateTestUnclassifiedFormData();
  autofill_manager().OnFormsSeen({other_form}, {},
                                 autofill::AutofillManagerTestApi::pass_key());
  EXPECT_FALSE(touch_to_fill_delegate_->TryToShowTouchToFill(
      other_form, other_form.fields()[0]));

  test_api(*autofill_client().GetValuablesDataManager())
      .AddLoyaltyCard(test::CreateLoyaltyCard());
  FormData loyalty_form = test::CreateTestLoyaltyCardFormData();
  autofill_manager().OnFormsSeen({loyalty_form}, {},
                                 autofill::AutofillManagerTestApi::pass_key());
  EXPECT_CALL(autofill_client(),
              HideSuggestions(
                  SuggestionHidingReason::kOverlappingWithTouchToFillSurface,
                  testing::Eq(std::nullopt)));
  EXPECT_TRUE(touch_to_fill_delegate_->ShowTouchToFillForAllLoyaltyCards(
      loyalty_form, loyalty_form.fields()[0]));

  EXPECT_CALL(autofill_manager(),
              FillOrPreviewForm(
                  mojom::ActionPersistence::kFill, form_.global_id(),
                  form_.fields()[0].global_id(), FillingProduct::kCreditCard,
                  ::testing::VariantWith<const CreditCard*>(Pointee(test_card)),
                  AutofillTriggerSource::kKeyboardAccessoryOrBottomSheet,
                  /*require_user_confirmation=*/false, _));

  std::move(captured_callback).Run(test_card);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplUnitTest,
       BnplSuggestionSelected_CallbackDoesNothingAfterReset) {
  CreditCard test_card = test::GetCreditCard();

  ConfigureForCreditCards(test_card);
  TryToShowTouchToFill(/*expected_success=*/true);

  base::OnceCallback<void(const CreditCard&)> captured_callback;
  EXPECT_CALL(*autofill_manager().GetPaymentsBnplManager(),
              OnUserDecisionToUseBnpl)
      .WillOnce(MoveArg<1>(&captured_callback));

  touch_to_fill_delegate_->BnplSuggestionSelected(
      /*extracted_amount=*/12345);
  ASSERT_TRUE(captured_callback);

  touch_to_fill_delegate_->Reset();
  TryToShowTouchToFill(/*expected_success=*/true);

  EXPECT_CALL(autofill_manager(), FillOrPreviewForm).Times(0);

  std::move(captured_callback).Run(test_card);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplUnitTest,
       OnUserDecisionToUseSavedCards_CallsBnplManager) {
  EXPECT_CALL(*autofill_manager().GetPaymentsBnplManager(),
              OnUserDecisionToUseSavedCards);

  touch_to_fill_delegate_->OnUserDecisionToUseSavedCards();
}

// Params of TouchToFillPaymentMethodDelegateAndroidImplPaymentMethodUnitTest:
// -- FillingProduct: Indicates the Autofill data type to test. Supported data
// types are:
// * Credit card
// * IBAN
// * Loyalty card
class TouchToFillPaymentMethodDelegateAndroidImplPaymentMethodUnitTest
    : public TouchToFillPaymentMethodDelegateAndroidImplUnitTest,
      public testing::WithParamInterface<FillingProduct> {
 protected:
  void SetUp() override {
    TouchToFillPaymentMethodDelegateAndroidImplUnitTest::SetUp();
    switch (GetFillingProduct()) {
      case FillingProduct::kCreditCard:
        ConfigureForCreditCards(test::GetCreditCard());
        break;
      case FillingProduct::kIban:
        ConfigureForIbans();
        break;
      case FillingProduct::kLoyaltyCard:
        ConfigureForLoyaltyCards();
        break;
      default:
        NOTREACHED() << "Unsupported filling product: "
                     << FillingProductToString(GetFillingProduct());
    }
  }

  FillingProduct GetFillingProduct() const { return GetParam(); }

  std::string GetTriggerOutcomeHistogramName() {
    switch (GetFillingProduct()) {
      case FillingProduct::kCreditCard:
        return kUmaTouchToFillCreditCardTriggerOutcome;
      case FillingProduct::kIban:
        return kUmaTouchToFillIbanTriggerOutcome;
      case FillingProduct::kLoyaltyCard:
        return kUmaTouchToFillLoyaltyCardTriggerOutcome;
      default:
        NOTREACHED() << "Unsupported filling product: "
                     << FillingProductToString(GetFillingProduct());
    }
  }
};

INSTANTIATE_TEST_SUITE_P(All,
                         TouchToFillPaymentMethodDelegateAndroidImplPaymentMethodUnitTest,
                         testing::ValuesIn({FillingProduct::kCreditCard,
                                            FillingProduct::kIban,
                                            FillingProduct::kLoyaltyCard}));

TEST_P(TouchToFillPaymentMethodDelegateAndroidImplPaymentMethodUnitTest,
       TryToShowTouchToFillFailsForInvalidForm) {
  ASSERT_FALSE(touch_to_fill_delegate_->IsShowingTouchToFill());

  test_api(autofill_manager()).ClearFormStructures();

  EXPECT_EQ(false, touch_to_fill_delegate_->TryToShowTouchToFill(
                       form_, form_.fields()[0]));
}

TEST_P(TouchToFillPaymentMethodDelegateAndroidImplPaymentMethodUnitTest,
       TryToShowTouchToFillFailsIfNotSpecificField) {
  test_api(form_).Insert(
      0, test::CreateTestFormField("Arbitrary", "arbitrary", "",
                                   FormControlType::kInputText));

  ASSERT_FALSE(touch_to_fill_delegate_->IsShowingTouchToFill());

  TryToShowTouchToFill(/*expected_success=*/false);
}

TEST_P(TouchToFillPaymentMethodDelegateAndroidImplPaymentMethodUnitTest,
       HideTouchToFillDoesNothingIfNotShown) {
  ASSERT_FALSE(touch_to_fill_delegate_->IsShowingTouchToFill());

  EXPECT_CALL(payments_autofill_client(), HideTouchToFillPaymentMethod)
      .Times(0);
  touch_to_fill_delegate_->HideTouchToFill();
  EXPECT_FALSE(touch_to_fill_delegate_->IsShowingTouchToFill());
}

TEST_P(TouchToFillPaymentMethodDelegateAndroidImplPaymentMethodUnitTest,
       HideTouchToFillHidesIfShown) {
  TryToShowTouchToFill(/*expected_success=*/true);

  EXPECT_CALL(payments_autofill_client(), HideTouchToFillPaymentMethod);
  touch_to_fill_delegate_->HideTouchToFill();
  EXPECT_FALSE(touch_to_fill_delegate_->IsShowingTouchToFill());
}

TEST_P(TouchToFillPaymentMethodDelegateAndroidImplPaymentMethodUnitTest,
       ResetHidesTouchToFillIfShown) {
  TryToShowTouchToFill(/*expected_success=*/true);

  EXPECT_CALL(payments_autofill_client(), HideTouchToFillPaymentMethod);
  touch_to_fill_delegate_->Reset();
  EXPECT_FALSE(touch_to_fill_delegate_->IsShowingTouchToFill());
}

TEST_P(TouchToFillPaymentMethodDelegateAndroidImplPaymentMethodUnitTest,
       ResetAllowsShowingTouchToFillAgain) {
  TryToShowTouchToFill(/*expected_success=*/true);
  touch_to_fill_delegate_->HideTouchToFill();
  TryToShowTouchToFill(/*expected_success=*/false);

  touch_to_fill_delegate_->Reset();
  TryToShowTouchToFill(/*expected_success=*/true);
}

TEST_P(TouchToFillPaymentMethodDelegateAndroidImplPaymentMethodUnitTest,
       OnDismissSetsTouchToFillToNotShowingState) {
  TryToShowTouchToFill(/*expected_success=*/true);

  EXPECT_TRUE(touch_to_fill_delegate_->IsShowingTouchToFill());

  touch_to_fill_delegate_->OnDismissed(/*dismissed_by_user=*/false,
                                       /*should_reshow=*/false);

  EXPECT_FALSE(touch_to_fill_delegate_->IsShowingTouchToFill());
}

TEST_P(TouchToFillPaymentMethodDelegateAndroidImplPaymentMethodUnitTest,
       OnDismissedRunsCancelCallbackWhenDismissedByUser) {
  TryToShowTouchToFill(/*expected_success=*/true);
  base::MockCallback<base::OnceClosure> mock_cancel_callback;
  touch_to_fill_delegate_->SetCancelCallback(mock_cancel_callback.Get());

  EXPECT_CALL(mock_cancel_callback, Run());
  touch_to_fill_delegate_->OnDismissed(/*dismissed_by_user=*/true,
                                       /*should_reshow=*/false);
}

TEST_P(TouchToFillPaymentMethodDelegateAndroidImplPaymentMethodUnitTest,
       OnDismissedRunsCancelCallbackWhenDismissedBySystem) {
  TryToShowTouchToFill(/*expected_success=*/true);
  base::MockCallback<base::OnceClosure> mock_cancel_callback;
  touch_to_fill_delegate_->SetCancelCallback(mock_cancel_callback.Get());

  EXPECT_CALL(mock_cancel_callback, Run()).WillOnce([&] {
    // Delegate state must already reflect dismissal before the external
    // cancel callback runs.
    EXPECT_FALSE(touch_to_fill_delegate_->IsShowingTouchToFill());
  });
  touch_to_fill_delegate_->OnDismissed(/*dismissed_by_user=*/false,
                                       /*should_reshow=*/false);
  // A repeated dismissal must be a safe no-op.
  touch_to_fill_delegate_->OnDismissed(/*dismissed_by_user=*/false,
                                       /*should_reshow=*/false);
}

TEST_P(TouchToFillPaymentMethodDelegateAndroidImplPaymentMethodUnitTest,
       TryToShowTouchToFillFailsIfShownBeforeAndShouldNotReshow) {
  TryToShowTouchToFill(/*expected_success=*/true);

  ASSERT_TRUE(touch_to_fill_delegate_->IsShowingTouchToFill());

  touch_to_fill_delegate_->OnDismissed(/*dismissed_by_user=*/true,
                                       /*should_reshow=*/false);

  EXPECT_CALL(autofill_client(),
              HideSuggestions(
                  SuggestionHidingReason::kOverlappingWithTouchToFillSurface,
                  testing::Eq(std::nullopt)))
      .Times(0);
  TryToShowTouchToFill(/*expected_success=*/false);

  ASSERT_FALSE(touch_to_fill_delegate_->IsShowingTouchToFill());
}

TEST_P(TouchToFillPaymentMethodDelegateAndroidImplPaymentMethodUnitTest,
       TryToShowTouchToFillShownIfShownBeforeAndShouldReshow) {
  TryToShowTouchToFill(/*expected_success=*/true);

  ASSERT_TRUE(touch_to_fill_delegate_->IsShowingTouchToFill());

  touch_to_fill_delegate_->OnDismissed(/*dismissed_by_user=*/true,
                                       /*should_reshow=*/true);

  TryToShowTouchToFill(/*expected_success=*/true);

  ASSERT_TRUE(touch_to_fill_delegate_->IsShowingTouchToFill());
}

TEST_P(TouchToFillPaymentMethodDelegateAndroidImplPaymentMethodUnitTest,
       TryToShowTouchToFillFailsIfShownCurrently) {
  TryToShowTouchToFill(/*expected_success=*/true);

  EXPECT_CALL(autofill_client(),
              HideSuggestions(
                  SuggestionHidingReason::kOverlappingWithTouchToFillSurface,
                  testing::Eq(std::nullopt)))
      .Times(0);
  EXPECT_FALSE(
      touch_to_fill_delegate_->TryToShowTouchToFill(form_, form_.fields()[0]));
}

TEST_P(TouchToFillPaymentMethodDelegateAndroidImplPaymentMethodUnitTest,
       TryToShowTouchToFillSucceeds) {
  ASSERT_FALSE(touch_to_fill_delegate_->IsShowingTouchToFill());

  MockAutofillManagerObserver observer;
  autofill_manager().AddObserver(&observer);
  EXPECT_CALL(observer, OnSuggestionsShown);
  TryToShowTouchToFill(/*expected_success=*/true);
  histogram_tester_.ExpectUniqueSample(
      GetTriggerOutcomeHistogramName(),
      TouchToFillPaymentMethodTriggerOutcome::kShown, 1);
  autofill_manager().RemoveObserver(&observer);
}

TEST_P(TouchToFillPaymentMethodDelegateAndroidImplPaymentMethodUnitTest,
       TryToShowTouchToFillFailsIfWasShownAndShouldNotBeShownAgain) {
  TryToShowTouchToFill(/*expected_success=*/true);
  touch_to_fill_delegate_->HideTouchToFill();

  TryToShowTouchToFill(/*expected_success=*/false);
  histogram_tester_.ExpectBucketCount(GetTriggerOutcomeHistogramName(),
                                      TouchToFillPaymentMethodTriggerOutcome::
                                          kShownBeforeAndShouldNotBeShownAgain,
                                      1);
}

TEST_P(TouchToFillPaymentMethodDelegateAndroidImplPaymentMethodUnitTest,
       TryToShowTouchToFillFailsIfFieldIsNotFocusable) {
  test_api(form_).field(0).set_is_focusable(false);
  ASSERT_FALSE(touch_to_fill_delegate_->IsShowingTouchToFill());

  TryToShowTouchToFill(/*expected_success=*/false);
  histogram_tester_.ExpectUniqueSample(
      GetTriggerOutcomeHistogramName(),
      TouchToFillPaymentMethodTriggerOutcome::kFieldNotEmptyOrNotFocusable, 1);
}

TEST_P(TouchToFillPaymentMethodDelegateAndroidImplPaymentMethodUnitTest,
       TryToShowTouchToFillFailsIfFieldHasValue) {
  ASSERT_FALSE(touch_to_fill_delegate_->IsShowingTouchToFill());
  test_api(form_).field(0).set_value(u"Initial value");

  TryToShowTouchToFill(/*expected_success=*/false);
  histogram_tester_.ExpectUniqueSample(
      GetTriggerOutcomeHistogramName(),
      TouchToFillPaymentMethodTriggerOutcome::kFieldNotEmptyOrNotFocusable, 1);
}

TEST_P(TouchToFillPaymentMethodDelegateAndroidImplPaymentMethodUnitTest,
       TryToShowTouchToFillFailsIfNoDataOnFile) {
  ASSERT_FALSE(touch_to_fill_delegate_->IsShowingTouchToFill());
  autofill_client()
      .GetPersonalDataManager()
      .test_payments_data_manager()
      .ClearAllLocalData();
  test_api(*autofill_client().GetValuablesDataManager()).ClearLoyaltyCards();

  TryToShowTouchToFill(/*expected_success=*/false);
  histogram_tester_.ExpectUniqueSample(
      GetTriggerOutcomeHistogramName(),
      TouchToFillPaymentMethodTriggerOutcome::kNoValidPaymentMethods, 1);
}

TEST_P(TouchToFillPaymentMethodDelegateAndroidImplPaymentMethodUnitTest,
       TryToShowTouchToFillFailsIfCanNotShowUi) {
  ASSERT_FALSE(touch_to_fill_delegate_->IsShowingTouchToFill());
  EXPECT_CALL(autofill_manager(), CanShowAutofillUi)
      .WillRepeatedly(Return(false));

  TryToShowTouchToFill(/*expected_success=*/false);
  histogram_tester_.ExpectUniqueSample(
      GetTriggerOutcomeHistogramName(),
      TouchToFillPaymentMethodTriggerOutcome::kCannotShowAutofillUi, 1);
}

class TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest
    : public TouchToFillPaymentMethodDelegateAndroidImplUnitTest {
 protected:
  void SetUp() override {
    TouchToFillPaymentMethodDelegateAndroidImplUnitTest::SetUp();
    ConfigureForCreditCards(test::GetCreditCard());
  }
};

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest,
       TryToShowTouchToFillFailsForIncompleteForm) {
  // Erase expiration month and expiration year fields.
  ASSERT_EQ(form_.fields()[2].name(), u"ccmonth");
  test_api(form_).Remove(2);
  ASSERT_EQ(form_.fields()[2].name(), u"ccyear");
  test_api(form_).Remove(2);
  ASSERT_FALSE(touch_to_fill_delegate_->IsShowingTouchToFill());

  TryToShowTouchToFill(/*expected_success=*/false);

  histogram_tester_.ExpectUniqueSample(
      kUmaTouchToFillCreditCardTriggerOutcome,
      TouchToFillPaymentMethodTriggerOutcome::kIncompleteForm, 1);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest,
       TryToShowTouchToFillFailsForPrefilledCardNumber) {
  // Force the form to be parsed here to test the case, when form values are
  // changed after the form is added to the cache.
  autofill_manager().OnFormsSeen({form_}, {},
                                 autofill::AutofillManagerTestApi::pass_key());
  // Set credit card value.
  // TODO(crbug.com/40900766): Retrieve the card number field by name here.
  ASSERT_EQ(form_.fields()[1].name(), u"cardnumber");
  test_api(form_).field(1).set_value(u"411111111111");
  // Force a cache update so it knows about the field edit.
  autofill_manager().OnFormsSeen({form_}, {},
                                 autofill::AutofillManagerTestApi::pass_key());
  ASSERT_FALSE(touch_to_fill_delegate_->IsShowingTouchToFill());

  TryToShowTouchToFill(/*expected_success=*/false);

  histogram_tester_.ExpectUniqueSample(
      kUmaTouchToFillCreditCardTriggerOutcome,
      TouchToFillPaymentMethodTriggerOutcome::kFormAlreadyFilled, 1);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest,
       TryToShowTouchToFillSucceedsForPrefilledYear) {
  // Force the form to be parsed here to test the case, when form values are
  // changed after the form is added to the cache.
  autofill_manager().OnFormsSeen({form_}, {},
                                 autofill::AutofillManagerTestApi::pass_key());
  // Set card expiration year.
  // TODO(crbug.com/40900766): Retrieve the card expiry year field by name here.
  ASSERT_EQ(form_.fields()[3].name(), u"ccyear");
  test_api(form_).field(3).set_value(u"2023");
  ASSERT_FALSE(touch_to_fill_delegate_->IsShowingTouchToFill());

  TryToShowTouchToFill(/*expected_success=*/true);

  histogram_tester_.ExpectUniqueSample(
      kUmaTouchToFillCreditCardTriggerOutcome,
      TouchToFillPaymentMethodTriggerOutcome::kShown, 1);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest,
       TryToShowTouchToFillFailsIfClientIsNotSecure) {
  // Simulate non-secure client.
  set_last_committed_primary_main_frame_url(GURL("http://example.test"));

  ASSERT_FALSE(touch_to_fill_delegate_->IsShowingTouchToFill());

  TryToShowTouchToFill(/*expected_success=*/false);
  histogram_tester_.ExpectUniqueSample(
      kUmaTouchToFillCreditCardTriggerOutcome,
      TouchToFillPaymentMethodTriggerOutcome::kFormOrClientNotSecure, 1);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest,
       TryToShowTouchToFillToleratesFormattingCharacters) {
  test_api(form_).field(0).set_value(u"____-____-____-____");

  TryToShowTouchToFill(/*expected_success=*/true);
  histogram_tester_.ExpectBucketCount(
      kUmaTouchToFillCreditCardTriggerOutcome,
      TouchToFillPaymentMethodTriggerOutcome::kShown, 1);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest,
       TryToShowTouchToFillFailsIfCardIsIncomplete) {
  ASSERT_FALSE(touch_to_fill_delegate_->IsShowingTouchToFill());
  autofill_client()
      .GetPersonalDataManager()
      .test_payments_data_manager()
      .ClearCreditCards();
  CreditCard cc_no_number = test::GetCreditCard();
  cc_no_number.SetNumber(u"");
  autofill_client()
      .GetPersonalDataManager()
      .payments_data_manager()
      .AddCreditCard(cc_no_number);

  TryToShowTouchToFill(/*expected_success=*/false);

  CreditCard cc_no_exp_date = test::GetCreditCard();
  cc_no_exp_date.SetExpirationMonth(0);
  cc_no_exp_date.SetExpirationYear(0);
  autofill_client()
      .GetPersonalDataManager()
      .payments_data_manager()
      .AddCreditCard(cc_no_exp_date);

  TryToShowTouchToFill(/*expected_success=*/false);

  CreditCard cc_no_name = test::GetCreditCard();
  cc_no_name.SetRawInfo(CREDIT_CARD_NAME_FULL, u"");
  autofill_client()
      .GetPersonalDataManager()
      .payments_data_manager()
      .AddCreditCard(cc_no_name);

  TryToShowTouchToFill(/*expected_success=*/false);
  histogram_tester_.ExpectUniqueSample(
      kUmaTouchToFillCreditCardTriggerOutcome,
      TouchToFillPaymentMethodTriggerOutcome::kNoValidPaymentMethods, 3);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest,
       TryToShowTouchToFillFailsIfTheOnlyCardIsExpired) {
  ASSERT_FALSE(touch_to_fill_delegate_->IsShowingTouchToFill());
  autofill_client()
      .GetPersonalDataManager()
      .test_payments_data_manager()
      .ClearCreditCards();
  autofill_client()
      .GetPersonalDataManager()
      .payments_data_manager()
      .AddCreditCard(test::GetExpiredCreditCard());

  TryToShowTouchToFill(/*expected_success=*/false);
  histogram_tester_.ExpectUniqueSample(
      kUmaTouchToFillCreditCardTriggerOutcome,
      TouchToFillPaymentMethodTriggerOutcome::kNoValidPaymentMethods, 1);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest,
       TryToShowTouchToFillFailsIfCardNumberIsInvalid) {
  ASSERT_FALSE(touch_to_fill_delegate_->IsShowingTouchToFill());
  autofill_client()
      .GetPersonalDataManager()
      .test_payments_data_manager()
      .ClearCreditCards();
  CreditCard cc_invalid_number = test::GetCreditCard();
  cc_invalid_number.SetNumber(u"invalid number");
  autofill_client()
      .GetPersonalDataManager()
      .payments_data_manager()
      .AddCreditCard(cc_invalid_number);

  TryToShowTouchToFill(/*expected_success=*/false);
  histogram_tester_.ExpectUniqueSample(
      kUmaTouchToFillCreditCardTriggerOutcome,
      TouchToFillPaymentMethodTriggerOutcome::kNoValidPaymentMethods, 1);

  // But succeeds for existing masked server card with incomplete number.
  autofill_client()
      .GetPersonalDataManager()
      .payments_data_manager()
      .AddCreditCard(test::GetMaskedServerCard());

  TryToShowTouchToFill(/*expected_success=*/true);
  histogram_tester_.ExpectBucketCount(
      kUmaTouchToFillCreditCardTriggerOutcome,
      TouchToFillPaymentMethodTriggerOutcome::kShown, 1);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest,
       TryToShowTouchToFillFailsIfShowFails) {
  ASSERT_FALSE(touch_to_fill_delegate_->IsShowingTouchToFill());
  EXPECT_CALL(payments_autofill_client(), ShowTouchToFillCreditCard)
      .WillOnce(Return(false));

  TryToShowTouchToFill(/*expected_success=*/false);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest,
       TryToShowTouchToFillSucceedsIfAtLestOneCardIsValid) {
  autofill_client()
      .GetPersonalDataManager()
      .test_payments_data_manager()
      .ClearCreditCards();
  CreditCard credit_card = test::GetCreditCard();
  CreditCard expired_card = test::GetExpiredCreditCard();
  autofill_client()
      .GetPersonalDataManager()
      .payments_data_manager()
      .AddCreditCard(credit_card);
  autofill_client()
      .GetPersonalDataManager()
      .payments_data_manager()
      .AddCreditCard(expired_card);
  ASSERT_FALSE(touch_to_fill_delegate_->IsShowingTouchToFill());
  EXPECT_CALL(payments_autofill_client(), ShowTouchToFillCreditCard)
      .WillOnce(Return(true));

  TryToShowTouchToFill(/*expected_success=*/true);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest,
       TryToShowTouchToFillShowsExpiredCards) {
  autofill_client()
      .GetPersonalDataManager()
      .test_payments_data_manager()
      .ClearCreditCards();
  CreditCard credit_card = test::GetCreditCard();
  CreditCard expired_card = test::GetExpiredCreditCard();
  autofill_client()
      .GetPersonalDataManager()
      .payments_data_manager()
      .AddCreditCard(credit_card);
  autofill_client()
      .GetPersonalDataManager()
      .payments_data_manager()
      .AddCreditCard(expired_card);
  std::vector<const CreditCard*> credit_cards = GetCreditCardsToSuggest(
      autofill_client().GetPersonalDataManager().payments_data_manager());

  ASSERT_FALSE(touch_to_fill_delegate_->IsShowingTouchToFill());
  EXPECT_CALL(
      payments_autofill_client(),
      ShowTouchToFillCreditCard(
          _,
          ElementsAre(
              EqualsSuggestionFields(
                  credit_cards[0]->CardNameForAutofillDisplay(
                      credit_cards[0]->nickname()),
                  credit_cards[0]->ObfuscatedNumberWithVisibleLastFourDigits(),
                  /*is_selectable=*/true),
              EqualsSuggestionFields(
                  credit_cards[1]->CardNameForAutofillDisplay(
                      credit_cards[1]->nickname()),
                  credit_cards[1]->ObfuscatedNumberWithVisibleLastFourDigits(),
                  /*is_selectable=*/true))));

  TryToShowTouchToFill(/*expected_success=*/true);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest,
       TryToShowTouchToFillDoesNotShowDisusedExpiredCards) {
  autofill_client()
      .GetPersonalDataManager()
      .test_payments_data_manager()
      .ClearCreditCards();
  CreditCard credit_card = test::GetCreditCard();
  CreditCard disused_expired_card = test::GetExpiredCreditCard();
  credit_card.usage_history().set_use_date(AutofillClock::Now());
  disused_expired_card.usage_history().set_use_date(
      AutofillClock::Now() - kDisusedDataModelTimeDelta * 2);
  autofill_client()
      .GetPersonalDataManager()
      .payments_data_manager()
      .AddCreditCard(credit_card);
  autofill_client()
      .GetPersonalDataManager()
      .payments_data_manager()
      .AddCreditCard(disused_expired_card);
  ASSERT_TRUE(credit_card.IsCompleteValidCard());
  ASSERT_FALSE(disused_expired_card.IsCompleteValidCard());
  ASSERT_FALSE(touch_to_fill_delegate_->IsShowingTouchToFill());
  EXPECT_CALL(
      payments_autofill_client(),
      ShowTouchToFillCreditCard(
          _, ElementsAre(EqualsSuggestionFields(
                 credit_card.CardNameForAutofillDisplay(credit_card.nickname()),
                 credit_card.ObfuscatedNumberWithVisibleLastFourDigits(),
                 /*is_selectable=*/true))));

  TryToShowTouchToFill(/*expected_success=*/true);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest,
       TryToShowTouchToFillShowsVirtualCardSuggestionsForEnrolledCards) {
  autofill_client()
      .GetPersonalDataManager()
      .test_payments_data_manager()
      .ClearCreditCards();
  CreditCard credit_card =
      test::GetMaskedServerCardEnrolledIntoVirtualCardNumber();
  CreditCard virtual_card = CreditCard::CreateVirtualCard(credit_card);
  autofill_client()
      .GetPersonalDataManager()
      .payments_data_manager()
      .AddCreditCard(credit_card);
  ASSERT_FALSE(touch_to_fill_delegate_->IsShowingTouchToFill());
  ON_CALL(*static_cast<MockAutofillOptimizationGuideDecider*>(
              autofill_client().GetAutofillOptimizationGuideDecider()),
          ShouldBlockFormFieldSuggestion)
      .WillByDefault(testing::Return(false));

  // Since the card is enrolled into the virtual cards feature, a virtual card
  // suggestion should be created and added before the real card.
  EXPECT_CALL(
      payments_autofill_client(),
      ShowTouchToFillCreditCard(
          _, ElementsAre(
                 EqualsSuggestionFields(
                     virtual_card.CardNameForAutofillDisplay(
                         virtual_card.nickname()),
                     virtual_card.ObfuscatedNumberWithVisibleLastFourDigits(),
                     /*is_selectable=*/true),
                 EqualsSuggestionFields(
                     credit_card.CardNameForAutofillDisplay(
                         credit_card.nickname()),
                     credit_card.ObfuscatedNumberWithVisibleLastFourDigits(),
                     /*is_selectable=*/true))));

  TryToShowTouchToFill(/*expected_success=*/true);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest,
       SafelyHideTouchToFillInDtor) {
  payments_autofill_client()
      .ExpectDelegateWeakPtrFromShowInvalidatedOnHideForCards();
  TryToShowTouchToFill(/*expected_success=*/true);

  autofill_client().GetAutofillDriverFactory().Delete(autofill_driver());
}

// Add one IBAN to the PDM and verify that IBAN is not shown for the credit
// card form.
TEST_F(TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest,
       PassTheCreditCardsToTheClient) {
  autofill_client()
      .GetPersonalDataManager()
      .test_payments_data_manager()
      .ClearCreditCards();
  Iban iban1;
  iban1.set_value(base::UTF8ToUTF16(std::string(test::kIbanValue_1)));
  autofill_client()
      .GetPersonalDataManager()
      .test_payments_data_manager()
      .AddAsLocalIban(std::move(iban1));
  CreditCard credit_card1 = test::GetCreditCard();
  CreditCard credit_card2 = test::GetCreditCard2();
  autofill_client()
      .GetPersonalDataManager()
      .payments_data_manager()
      .AddCreditCard(credit_card1);
  autofill_client()
      .GetPersonalDataManager()
      .payments_data_manager()
      .AddCreditCard(credit_card2);
  std::vector<const CreditCard*> credit_cards = GetCreditCardsToSuggest(
      autofill_client().GetPersonalDataManager().payments_data_manager());

  EXPECT_CALL(
      payments_autofill_client(),
      ShowTouchToFillCreditCard(
          _,
          ElementsAre(
              EqualsSuggestionFields(
                  credit_cards[0]->CardNameForAutofillDisplay(
                      credit_cards[0]->nickname()),
                  credit_cards[0]->ObfuscatedNumberWithVisibleLastFourDigits(),
                  /*is_selectable=*/true),
              EqualsSuggestionFields(
                  credit_cards[1]->CardNameForAutofillDisplay(
                      credit_cards[1]->nickname()),
                  credit_cards[1]->ObfuscatedNumberWithVisibleLastFourDigits(),
                  /*is_selectable=*/true))));

  TryToShowTouchToFill(/*expected_success=*/true);

  autofill_client().GetAutofillDriverFactory().Delete(autofill_driver());
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest,
       ScanCreditCardIsCalled) {
  TryToShowTouchToFill(/*expected_success=*/true);
  EXPECT_CALL(payments_autofill_client(), ScanCreditCard);
  touch_to_fill_delegate_->ScanCreditCard();

  CreditCard credit_card = test::GetCreditCard();
  EXPECT_CALL(autofill_manager(), FillOrPreviewForm);
  touch_to_fill_delegate_->OnCreditCardScanned(credit_card);
  EXPECT_EQ(touch_to_fill_delegate_->IsShowingTouchToFill(), false);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest,
       ShowCreditCardSettingsIsCalled) {
  TryToShowTouchToFill(/*expected_success=*/true);

  EXPECT_CALL(
      autofill_client(),
      ShowAutofillSettings(testing::Eq(SuggestionType::kManageCreditCard)));
  touch_to_fill_delegate_->ShowPaymentMethodSettings();

  ASSERT_EQ(touch_to_fill_delegate_->IsShowingTouchToFill(), true);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest,
       CardSelectionClosesTheSheet) {
  autofill_client()
      .GetPersonalDataManager()
      .test_payments_data_manager()
      .ClearCreditCards();
  CreditCard credit_card = test::GetCreditCard();
  autofill_client()
      .GetPersonalDataManager()
      .payments_data_manager()
      .AddCreditCard(credit_card);

  TryToShowTouchToFill(/*expected_success=*/true);

  EXPECT_CALL(payments_autofill_client(), HideTouchToFillPaymentMethod);
  touch_to_fill_delegate_->CreditCardSuggestionSelected(credit_card.guid(),
                                                        false);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest,
       CardSelectionFillsCardForm) {
  autofill_client()
      .GetPersonalDataManager()
      .test_payments_data_manager()
      .ClearCreditCards();
  CreditCard credit_card = test::GetCreditCard();
  autofill_client()
      .GetPersonalDataManager()
      .payments_data_manager()
      .AddCreditCard(credit_card);

  TryToShowTouchToFill(/*expected_success=*/true);

  EXPECT_CALL(autofill_manager(), FillOrPreviewForm);
  touch_to_fill_delegate_->CreditCardSuggestionSelected(credit_card.guid(),
                                                        false);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest,
       VirtualCardSelectionFillsCardForm) {
  autofill_client()
      .GetPersonalDataManager()
      .test_payments_data_manager()
      .ClearCreditCards();
  CreditCard credit_card =
      test::GetMaskedServerCardEnrolledIntoVirtualCardNumber();
  autofill_client()
      .GetPersonalDataManager()
      .payments_data_manager()
      .AddCreditCard(credit_card);

  TryToShowTouchToFill(/*expected_success=*/true);

  EXPECT_CALL(autofill_manager(), FillOrPreviewForm);
  touch_to_fill_delegate_->CreditCardSuggestionSelected(credit_card.guid(),
                                                        true);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest,
       AutofillUsedAfterTouchToFillDismissal) {
  TryToShowTouchToFill(/*expected_success=*/true);
  touch_to_fill_delegate_->OnDismissed(/*dismissed_by_user=*/true,
                                       /*should_reshow=*/false);

  // Simulate that the form was autofilled by other means
  FormStructure submitted_form(form_);
  for (const std::unique_ptr<AutofillField>& field : submitted_form) {
    field->AddFieldModifier(FieldModifier::kAutofill);
  }

  touch_to_fill_delegate_->LogMetricsAfterSubmission(submitted_form);
  histogram_tester_.ExpectUniqueSample(
      "Autofill.TouchToFill.CreditCard.AutofillUsedAfterTouchToFillDismissal",
      true, 1);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest,
       OnBnplIssuerSuggestionSelected) {
  TryToShowTouchToFill(/*expected_success=*/true);

  BnplIssuer issuer =
      test::GetTestLinkedBnplIssuer(BnplIssuer::IssuerId::kBnplAffirm);
  autofill_client()
      .GetPersonalDataManager()
      .test_payments_data_manager()
      .AddBnplIssuer(issuer);

  base::MockCallback<base::OnceCallback<void(BnplIssuer)>>
      mock_selected_issuer_callback;
  touch_to_fill_delegate_->SetSelectedIssuerCallback(
      mock_selected_issuer_callback.Get());

  EXPECT_CALL(mock_selected_issuer_callback, Run(issuer)).Times(1);

  touch_to_fill_delegate_->OnBnplIssuerSuggestionSelected(
      /*issuer_id=*/"affirm");
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest,
       OnBnplIssuerSuggestionSelected_NoCallbackSet) {
  TryToShowTouchToFill(/*expected_success=*/true);

  BnplIssuer issuer =
      test::GetTestLinkedBnplIssuer(BnplIssuer::IssuerId::kBnplAffirm);
  autofill_client()
      .GetPersonalDataManager()
      .test_payments_data_manager()
      .AddBnplIssuer(issuer);

  base::MockCallback<base::OnceCallback<void(BnplIssuer)>>
      mock_selected_issuer_callback;

  EXPECT_CALL(mock_selected_issuer_callback, Run(issuer)).Times(0);

  touch_to_fill_delegate_->OnBnplIssuerSuggestionSelected(
      /*issuer_id=*/"affirm");
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest,
       OnBnplIssuerSuggestionSelected_NoMatchingIssuer) {
  TryToShowTouchToFill(/*expected_success=*/true);

  BnplIssuer issuer = test::GetTestLinkedBnplIssuer();
  autofill_client()
      .GetPersonalDataManager()
      .test_payments_data_manager()
      .AddBnplIssuer(issuer);

  base::MockCallback<base::OnceCallback<void(BnplIssuer)>>
      mock_selected_issuer_callback;
  touch_to_fill_delegate_->SetSelectedIssuerCallback(
      mock_selected_issuer_callback.Get());

  EXPECT_CALL(mock_selected_issuer_callback, Run(issuer)).Times(0);

  touch_to_fill_delegate_->OnBnplIssuerSuggestionSelected(
      /*issuer_id=*/"invalidIssuerId");
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest, OnBnplTosAccepted) {
  TryToShowTouchToFill(/*expected_success=*/true);

  base::MockCallback<base::OnceClosure> mock_accept_tos_callback;
  touch_to_fill_delegate_->SetBnplTosAcceptCallback(
      mock_accept_tos_callback.Get());

  EXPECT_CALL(mock_accept_tos_callback, Run);

  touch_to_fill_delegate_->OnBnplTosAccepted();
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest,
       ScanCreditCardCallbackPreservesTargetFieldAcrossSubsequentShowAttempt) {
  TryToShowTouchToFill(/*expected_success=*/true);

  payments::PaymentsAutofillClient::CreditCardScanCallback scan_callback;
  EXPECT_CALL(payments_autofill_client(), ScanCreditCard)
      .WillOnce(MoveArg<0>(&scan_callback));
  touch_to_fill_delegate_->ScanCreditCard();
  ASSERT_TRUE(scan_callback);

  touch_to_fill_delegate_->OnDismissed(/*dismissed_by_user=*/false,
                                       /*should_reshow=*/false);
  FormData other_form = test::CreateTestUnclassifiedFormData();
  autofill_manager().OnFormsSeen({other_form}, {},
                                 autofill::AutofillManagerTestApi::pass_key());
  EXPECT_FALSE(touch_to_fill_delegate_->TryToShowTouchToFill(
      other_form, other_form.fields()[0]));

  CreditCard credit_card = test::GetCreditCard();
  EXPECT_CALL(
      autofill_manager(),
      FillOrPreviewForm(
          mojom::ActionPersistence::kFill, form_.global_id(),
          form_.fields()[0].global_id(), FillingProduct::kCreditCard,
          ::testing::VariantWith<const CreditCard*>(Pointee(credit_card)),
          AutofillTriggerSource::kScanCreditCard,
          /*require_user_confirmation=*/false, _));

  std::move(scan_callback).Run(credit_card);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest,
       ScanCreditCardCallbackDoesNothingAfterReset) {
  TryToShowTouchToFill(/*expected_success=*/true);

  payments::PaymentsAutofillClient::CreditCardScanCallback scan_callback;
  EXPECT_CALL(payments_autofill_client(), ScanCreditCard)
      .WillOnce(MoveArg<0>(&scan_callback));
  touch_to_fill_delegate_->ScanCreditCard();
  ASSERT_TRUE(scan_callback);

  touch_to_fill_delegate_->Reset();
  TryToShowTouchToFill(/*expected_success=*/true);

  EXPECT_CALL(autofill_manager(), FillOrPreviewForm).Times(0);
  std::move(scan_callback).Run(test::GetCreditCard());
  EXPECT_TRUE(touch_to_fill_delegate_->IsShowingTouchToFill());
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest,
       AutofillUsedAfterTouchToFillDismissalPreservesFormAfterRejectedShow) {
  TryToShowTouchToFill(/*expected_success=*/true);
  touch_to_fill_delegate_->OnDismissed(/*dismissed_by_user=*/true,
                                       /*should_reshow=*/false);

  FormData other_form = test::CreateTestUnclassifiedFormData();
  autofill_manager().OnFormsSeen({other_form}, {},
                                 autofill::AutofillManagerTestApi::pass_key());
  EXPECT_FALSE(touch_to_fill_delegate_->TryToShowTouchToFill(
      other_form, other_form.fields()[0]));

  // Simulate that the original form was autofilled by other means.
  FormStructure submitted_form(form_);
  for (const std::unique_ptr<AutofillField>& field : submitted_form) {
    field->AddFieldModifier(FieldModifier::kAutofill);
  }

  touch_to_fill_delegate_->LogMetricsAfterSubmission(submitted_form);
  histogram_tester_.ExpectUniqueSample(
      "Autofill.TouchToFill.CreditCard.AutofillUsedAfterTouchToFillDismissal",
      true, 1);
}

class TouchToFillPaymentMethodDelegateAndroidImplIbanUnitTest
    : public TouchToFillPaymentMethodDelegateAndroidImplUnitTest {
 protected:
  void SetUp() override {
    TouchToFillPaymentMethodDelegateAndroidImplUnitTest::SetUp();
    iban_guid_ = Iban::Guid(ConfigureForIbans());
  }

  Iban::Guid iban_guid_;
};

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplIbanUnitTest,
       TryToShowTouchToFillFailsIfShowFails) {
  ASSERT_FALSE(touch_to_fill_delegate_->IsShowingTouchToFill());
  EXPECT_CALL(payments_autofill_client(), ShowTouchToFillIban)
      .WillOnce(Return(false));

  TryToShowTouchToFill(/*expected_success=*/false);
}

// Add one valid credit card to PDM and verify that credit card is not shown in
// IBAN form.
TEST_F(TouchToFillPaymentMethodDelegateAndroidImplIbanUnitTest, PassTheIbansToTheClient) {
  TestPaymentsDataManager& paydm =
      autofill_client().GetPersonalDataManager().test_payments_data_manager();
  paydm.ClearAllLocalData();
  paydm.AddCreditCard(test::GetCreditCard());
  Iban iban1;
  iban1.set_value(base::UTF8ToUTF16(std::string(test::kIbanValue_1)));
  paydm.AddAsLocalIban(std::move(iban1));
  Iban iban2;
  iban2.set_value(base::UTF8ToUTF16(std::string(test::kIbanValue_2)));
  paydm.AddAsLocalIban(std::move(iban2));
  std::vector<Iban> ibans = paydm.GetOrderedIbansToSuggest();

  EXPECT_CALL(payments_autofill_client(),
              ShowTouchToFillIban(_, ElementsAreArray(ibans)));

  TryToShowTouchToFill(/*expected_success=*/true);

  autofill_client().GetAutofillDriverFactory().Delete(autofill_driver());
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplIbanUnitTest,
       TryToShowTouchToFillSucceeds) {
  ASSERT_FALSE(touch_to_fill_delegate_->IsShowingTouchToFill());
  EXPECT_CALL(payments_autofill_client(), ShowTouchToFillIban)
      .WillOnce(Return(true));

  TryToShowTouchToFill(/*expected_success=*/true);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplIbanUnitTest,
       SafelyHideTouchToFillInDtor) {
  payments_autofill_client()
      .ExpectDelegateWeakPtrFromShowInvalidatedOnHideForIbans();
  TryToShowTouchToFill(/*expected_success=*/true);

  autofill_client().GetAutofillDriverFactory().Delete(autofill_driver());
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplIbanUnitTest,
       IbanSelectionClosesTheSheet) {
  std::string guid = ConfigureForIbans();
  TryToShowTouchToFill(/*expected_success=*/true);

  EXPECT_CALL(payments_autofill_client(), HideTouchToFillPaymentMethod);
  touch_to_fill_delegate_->IbanSuggestionSelected(Iban::Guid(guid));
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplIbanUnitTest,
       LocalIbanSelectionFillsIbanForm) {
  std::string guid = ConfigureForIbans();
  TryToShowTouchToFill(/*expected_success=*/true);

  EXPECT_CALL(*payments_autofill_client().GetIbanAccessManager(), FetchValue);
  touch_to_fill_delegate_->IbanSuggestionSelected(Iban::Guid(guid));
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplIbanUnitTest,
       ServerIbanSelectionFillsIbanForm) {
  autofill_client()
      .GetPersonalDataManager()
      .test_payments_data_manager()
      .SetSyncingForTest(true);
  std::string guid = ConfigureForIbans();
  // Add a server IBAN with a different instrument_id and verify `FetchValue`
  // is not triggered.
  long instrument_id = 123245678L;
  Iban server_iban = test::GetServerIban();
  server_iban.set_identifier(Iban::InstrumentId(instrument_id));
  autofill_client()
      .GetPersonalDataManager()
      .test_payments_data_manager()
      .AddServerIban(server_iban);

  TryToShowTouchToFill(/*expected_success=*/true);

  EXPECT_CALL(*payments_autofill_client().GetIbanAccessManager(), FetchValue);
  touch_to_fill_delegate_->IbanSuggestionSelected(
      Iban::InstrumentId(instrument_id));
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplIbanUnitTest,
       LocalIbanSelectionPreservesTargetFieldAcrossCrossOriginFocusChange) {
  FormFieldData main_frame_field = test::CreateTestFormField(
      "Name", "name", "", FormControlType::kInputText);
  main_frame_field.set_host_frame(test::MakeLocalFrameToken());
  main_frame_field.set_renderer_id(test::MakeFieldRendererId());
  main_frame_field.set_origin(
      url::Origin::Create(GURL("https://top-frame.example")));
  main_frame_field.set_is_focusable(true);
  test_api(form_).Insert(0, std::move(main_frame_field));
  test_api(form_).field(1).set_host_frame(test::MakeLocalFrameToken());
  test_api(form_).field(1).set_renderer_id(test::MakeFieldRendererId());
  test_api(form_).field(1).set_origin(
      url::Origin::Create(GURL("https://iban-provider.example")));
  autofill_manager().OnFormsSeen({form_}, {},
                                 autofill::AutofillManagerTestApi::pass_key());
  const FormFieldData& main_field = form_.fields()[0];
  const FormFieldData& embedded_field = form_.fields()[1];

  EXPECT_TRUE(
      touch_to_fill_delegate_->TryToShowTouchToFill(form_, embedded_field));

  IbanAccessManager::OnIbanFetchedCallback fetch_callback;
  EXPECT_CALL(*payments_autofill_client().GetIbanAccessManager(),
              FetchValue(_, _))
      .WillOnce(MoveArg<1>(&fetch_callback));
  touch_to_fill_delegate_->IbanSuggestionSelected(iban_guid_);
  ASSERT_TRUE(fetch_callback);

  EXPECT_FALSE(
      touch_to_fill_delegate_->TryToShowTouchToFill(form_, main_field));

  EXPECT_CALL(autofill_manager(),
              FillOrPreviewField(_, _, _, main_field.global_id(), _, _, _))
      .Times(0);
  EXPECT_CALL(autofill_manager(),
              FillOrPreviewField(mojom::ActionPersistence::kFill,
                                 mojom::FieldActionType::kReplaceAll,
                                 form_.global_id(), embedded_field.global_id(),
                                 std::u16string(test::kIbanValue16),
                                 FillingProduct::kIban, Optional(IBAN_VALUE)))
      .Times(1);

  std::move(fetch_callback).Run(std::u16string(test::kIbanValue16));
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplIbanUnitTest,
       ServerIbanSelectionPreservesTargetFieldWhenAnotherSheetShown) {
  autofill_client()
      .GetPersonalDataManager()
      .test_payments_data_manager()
      .SetSyncingForTest(true);
  long instrument_id = 123245678L;
  Iban server_iban = test::GetServerIban();
  server_iban.set_identifier(Iban::InstrumentId(instrument_id));
  autofill_client()
      .GetPersonalDataManager()
      .test_payments_data_manager()
      .AddServerIban(server_iban);

  TryToShowTouchToFill(/*expected_success=*/true);

  IbanAccessManager::OnIbanFetchedCallback fetch_callback;
  EXPECT_CALL(*payments_autofill_client().GetIbanAccessManager(),
              FetchValue(_, _))
      .WillOnce(MoveArg<1>(&fetch_callback));
  touch_to_fill_delegate_->IbanSuggestionSelected(
      Iban::InstrumentId(instrument_id));
  ASSERT_TRUE(fetch_callback);

  test_api(*autofill_client().GetValuablesDataManager())
      .AddLoyaltyCard(test::CreateLoyaltyCard());
  FormData loyalty_form = test::CreateTestLoyaltyCardFormData();
  autofill_manager().OnFormsSeen({loyalty_form}, {},
                                 autofill::AutofillManagerTestApi::pass_key());
  EXPECT_CALL(autofill_client(),
              HideSuggestions(
                  SuggestionHidingReason::kOverlappingWithTouchToFillSurface,
                  testing::Eq(std::nullopt)));
  EXPECT_TRUE(touch_to_fill_delegate_->ShowTouchToFillForAllLoyaltyCards(
      loyalty_form, loyalty_form.fields()[0]));

  EXPECT_CALL(
      autofill_manager(),
      FillOrPreviewField(mojom::ActionPersistence::kFill,
                         mojom::FieldActionType::kReplaceAll, form_.global_id(),
                         form_.fields()[0].global_id(),
                         std::u16string(test::kIbanValue16),
                         FillingProduct::kIban, Optional(IBAN_VALUE)));

  std::move(fetch_callback).Run(std::u16string(test::kIbanValue16));
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplIbanUnitTest,
       StaleIbanFetchCallbackDoesNothingAfterReset) {
  TryToShowTouchToFill(/*expected_success=*/true);

  IbanAccessManager::OnIbanFetchedCallback stale_fetch_callback;
  EXPECT_CALL(*payments_autofill_client().GetIbanAccessManager(),
              FetchValue(_, _))
      .WillOnce(MoveArg<1>(&stale_fetch_callback));
  touch_to_fill_delegate_->IbanSuggestionSelected(iban_guid_);
  ASSERT_TRUE(stale_fetch_callback);

  // Resetting the delegate (e.g. on navigation) invalidates in-flight callbacks
  // from the previous page, even after Touch To Fill is shown again.
  touch_to_fill_delegate_->Reset();
  TryToShowTouchToFill(/*expected_success=*/true);

  EXPECT_CALL(autofill_manager(), FillOrPreviewField).Times(0);
  std::move(stale_fetch_callback).Run(std::u16string(test::kIbanValue16));
  testing::Mock::VerifyAndClearExpectations(&autofill_manager());

  // Selecting an IBAN on the reshown sheet still fills as expected.
  IbanAccessManager::OnIbanFetchedCallback new_fetch_callback;
  EXPECT_CALL(*payments_autofill_client().GetIbanAccessManager(),
              FetchValue(_, _))
      .WillOnce(MoveArg<1>(&new_fetch_callback));
  touch_to_fill_delegate_->IbanSuggestionSelected(iban_guid_);
  ASSERT_TRUE(new_fetch_callback);

  EXPECT_CALL(
      autofill_manager(),
      FillOrPreviewField(mojom::ActionPersistence::kFill,
                         mojom::FieldActionType::kReplaceAll, form_.global_id(),
                         form_.fields()[0].global_id(),
                         std::u16string(test::kIbanValue16),
                         FillingProduct::kIban, Optional(IBAN_VALUE)));
  std::move(new_fetch_callback).Run(std::u16string(test::kIbanValue16));
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplIbanUnitTest,
       IbanSelectionDoesNotFillOnFetchFailure) {
  TryToShowTouchToFill(/*expected_success=*/true);

  IbanAccessManager::OnIbanFetchedCallback fetch_callback;
  EXPECT_CALL(*payments_autofill_client().GetIbanAccessManager(),
              FetchValue(_, _))
      .WillOnce(MoveArg<1>(&fetch_callback));
  touch_to_fill_delegate_->IbanSuggestionSelected(iban_guid_);
  ASSERT_TRUE(fetch_callback);

  EXPECT_CALL(autofill_manager(), FillOrPreviewField).Times(0);
  std::move(fetch_callback)
      .Run(base::unexpected(IbanAccessManager::FailureReason::kFetchFailed));
}

class TouchToFillPaymentMethodDelegateAndroidImplLoyaltyCardUnitTest
    : public TouchToFillPaymentMethodDelegateAndroidImplUnitTest {
 protected:
  void SetUp() override {
    TouchToFillPaymentMethodDelegateAndroidImplUnitTest::SetUp();
    ConfigureForLoyaltyCards();
  }
};

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplLoyaltyCardUnitTest,
       TryToShowTouchToFillFailsIfShowLoyaltyCardsFails) {
  ASSERT_FALSE(touch_to_fill_delegate_->IsShowingTouchToFill());
  EXPECT_CALL(payments_autofill_client(), ShowTouchToFillAffiliatedLoyaltyCard)
      .WillOnce(Return(false));

  TryToShowTouchToFill(/*expected_success=*/false);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplLoyaltyCardUnitTest,
       PassTheLoyaltyCardsToTheClient) {
  LoyaltyCard card1 = test::CreateLoyaltyCard();
  LoyaltyCard card2 = test::CreateLoyaltyCard2();
  std::vector<LoyaltyCard> loyalty_cards{card2, card1};
  // Makes sure there is at least one affiliated card available.
  set_last_committed_primary_main_frame_url(card1.merchant_domains()[0]);
  test_api(*autofill_client().GetValuablesDataManager())
      .SetLoyaltyCards(loyalty_cards);

  // Cards must be sorted by merchant name.
  EXPECT_CALL(payments_autofill_client(), ShowTouchToFillAffiliatedLoyaltyCard(
                                              _, ElementsAre(card1, card2)));

  TryToShowTouchToFill(/*expected_success=*/true);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplLoyaltyCardUnitTest,
       TryToShowTouchToFillFailsIfNoMatchingDomains) {
  set_last_committed_primary_main_frame_url(
      GURL("https://non-matching.domain"));
  std::vector<LoyaltyCard> loyalty_cards{test::CreateLoyaltyCard()};
  test_api(*autofill_client().GetValuablesDataManager())
      .SetLoyaltyCards(loyalty_cards);

  EXPECT_CALL(payments_autofill_client(), ShowTouchToFillAffiliatedLoyaltyCard)
      .Times(0);

  TryToShowTouchToFill(/*expected_success=*/false);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplLoyaltyCardUnitTest,
       SafelyHideTouchToFillInDtor) {
  payments_autofill_client()
      .ExpectDelegateWeakPtrFromShowInvalidatedOnHideForAffiliatedLoyaltyCards();
  TryToShowTouchToFill(/*expected_success=*/true);

  autofill_client().GetAutofillDriverFactory().Delete(autofill_driver());
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplLoyaltyCardUnitTest,
       LoyaltyCardSelectionFillsFormAndHidesSheet) {
  const LoyaltyCard kLoyaltyCard = test::CreateLoyaltyCard();
  TryToShowTouchToFill(/*expected_success=*/true);

  EXPECT_CALL(payments_autofill_client(), HideTouchToFillPaymentMethod);
  EXPECT_CALL(
      autofill_manager(),
      FillOrPreviewField(
          mojom::ActionPersistence::kFill, mojom::FieldActionType::kReplaceAll,
          _, _, base::UTF8ToUTF16(kLoyaltyCard.loyalty_card_number()),
          FillingProduct::kLoyaltyCard, Optional(LOYALTY_MEMBERSHIP_ID)));
  EXPECT_CALL(autofill_manager(),
              LogAndRecordLoyaltyCardFill(kLoyaltyCard, _, _));
  touch_to_fill_delegate_->LoyaltyCardSuggestionSelected(kLoyaltyCard);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplLoyaltyCardUnitTest,
       ShowTouchToFillForAllLoyaltyCards_FailsIfShowLoyaltyCardsFails) {
  ASSERT_FALSE(touch_to_fill_delegate_->IsShowingTouchToFill());
  EXPECT_CALL(payments_autofill_client(), ShowTouchToFillForAllLoyaltyCards)
      .WillOnce(Return(false));

  TryShowTouchToFillForAllLoyaltyCards(/*expected_success=*/false);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplLoyaltyCardUnitTest,
       ShowTouchToFillForAllLoyaltyCards_PassTheLoyaltyCardsToTheClient) {
  LoyaltyCard card1 = test::CreateLoyaltyCard();
  LoyaltyCard card2 = test::CreateLoyaltyCard2();
  std::vector<LoyaltyCard> loyalty_cards{card1, card2};
  test_api(*autofill_client().GetValuablesDataManager())
      .SetLoyaltyCards(loyalty_cards);

  EXPECT_CALL(
      payments_autofill_client(),
      ShowTouchToFillForAllLoyaltyCards(_, UnorderedElementsAre(card1, card2)));

  TryShowTouchToFillForAllLoyaltyCards(/*expected_success=*/true);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplLoyaltyCardUnitTest,
       ShowTouchToFillForAllLoyaltyCards_SafelyHideTouchToFillInDtor) {
  payments_autofill_client()
      .ExpectDelegateWeakPtrFromShowInvalidatedOnHideForAllLoyaltyCards();
  TryShowTouchToFillForAllLoyaltyCards(/*expected_success=*/true);

  autofill_client().GetAutofillDriverFactory().Delete(autofill_driver());
}

TEST_F(
    TouchToFillPaymentMethodDelegateAndroidImplLoyaltyCardUnitTest,
    ShowTouchToFillForAllLoyaltyCards_LoyaltyCardSelectionFillsFormAndHidesSheet) {
  const LoyaltyCard kLoyaltyCard = test::CreateLoyaltyCard();
  TryShowTouchToFillForAllLoyaltyCards(/*expected_success=*/true);

  EXPECT_CALL(payments_autofill_client(), HideTouchToFillPaymentMethod);
  EXPECT_CALL(
      autofill_manager(),
      FillOrPreviewField(
          mojom::ActionPersistence::kFill, mojom::FieldActionType::kReplaceAll,
          _, _, base::UTF8ToUTF16(kLoyaltyCard.loyalty_card_number()),
          FillingProduct::kLoyaltyCard, Optional(LOYALTY_MEMBERSHIP_ID)));
  EXPECT_CALL(autofill_manager(),
              LogAndRecordLoyaltyCardFill(kLoyaltyCard, _, _));
  touch_to_fill_delegate_->LoyaltyCardSuggestionSelected(kLoyaltyCard);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplLoyaltyCardUnitTest,
       IntendsToShowTouchToFillChecksTargetFieldOrigin) {
  IntendsToShowTouchToFill(/*expected_success=*/true);

  test_api(form_).field(0).set_origin(
      url::Origin::Create(GURL("https://embedded-subframe.example")));
  autofill_manager().OnFormsSeen({form_}, {},
                                 autofill::AutofillManagerTestApi::pass_key());

  EXPECT_FALSE(touch_to_fill_delegate_->IntendsToShowTouchToFill(
      form_.global_id(), form_.fields()[0].global_id()));
  EXPECT_FALSE(
      touch_to_fill_delegate_->TryToShowTouchToFill(form_, form_.fields()[0]));
}

class TouchToFillPaymentMethodDelegateAndroidImplEmailOrLoyaltyCardUnitTest
    : public TouchToFillPaymentMethodDelegateAndroidImplUnitTest {
 protected:
  void SetUp() override {
    TouchToFillPaymentMethodDelegateAndroidImplUnitTest::SetUp();
    ConfigureForEmailOrLoyaltyCards();
  }

  void ConfigureForEmailOrLoyaltyCards() {
    LoyaltyCard loyalty_card = test::CreateLoyaltyCard();
    // The touch-to-fill bottom sheet is shown only if the user has at least
    // 1 saved loyalty card.
    test_api(*autofill_client().GetValuablesDataManager())
        .AddLoyaltyCard(loyalty_card);
    form_ = test::CreateTestEmailOrLoyaltyCardFormData();
    test_api(form_).field(0).set_is_focusable(true);
    // The current URL matches the loyalty card merchant domain.
    set_last_committed_primary_main_frame_url(GURL("https://domain.example"));
  }
};

// Make sure the TTF bottom sheet if offered on EMAIL_OR_LOYALTY_MEMBERSHIP_ID
// fields.
TEST_F(TouchToFillPaymentMethodDelegateAndroidImplEmailOrLoyaltyCardUnitTest,
       PassTheLoyaltyCardsToTheClient) {
  LoyaltyCard card1 = test::CreateLoyaltyCard();
  LoyaltyCard card2 = test::CreateLoyaltyCard2();
  std::vector<LoyaltyCard> loyalty_cards{card2, card1};
  // Makes sure there is at least one affiliated card available.
  set_last_committed_primary_main_frame_url(card1.merchant_domains()[0]);
  test_api(*autofill_client().GetValuablesDataManager())
      .SetLoyaltyCards(loyalty_cards);

  // Cards must be sorted by merchant name.
  EXPECT_CALL(payments_autofill_client(), ShowTouchToFillAffiliatedLoyaltyCard(
                                              _, ElementsAre(card1, card2)));

  TryToShowTouchToFill(/*expected_success=*/true);
}

class TouchToFillPaymentMethodDelegateAndroidImplVcnGrayOutForMerchantOptOutUnitTest
    : public TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest {
 public:
  void SetUp() override {
    TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest::SetUp();
    ON_CALL(*static_cast<MockAutofillOptimizationGuideDecider*>(
                autofill_client().GetAutofillOptimizationGuideDecider()),
            ShouldBlockFormFieldSuggestion)
        .WillByDefault(testing::Return(true));
  }
};

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplVcnGrayOutForMerchantOptOutUnitTest,
       TryToShowTouchToFillWithVirtualCardSuggestionsForOptedOutMerchants) {
  CreditCard credit_card =
      test::GetMaskedServerCardEnrolledIntoVirtualCardNumber();
  credit_card.set_record_type(CreditCard::RecordType::kMaskedServerCard);
  autofill_client()
      .GetPersonalDataManager()
      .test_payments_data_manager()
      .ClearCreditCards();
  autofill_client()
      .GetPersonalDataManager()
      .payments_data_manager()
      .AddCreditCard(credit_card);
  CreditCard virtual_card = CreditCard::CreateVirtualCard(credit_card);

  ASSERT_FALSE(touch_to_fill_delegate_->IsShowingTouchToFill());

  // Since VCN gray-out feature is active, the `IsSelectable()`
  // should return false for the virtual card suggestion. However,
  // `IsSelectable()` should return true for the associated real credit
  // card suggestion.
  EXPECT_CALL(
      payments_autofill_client(),
      ShowTouchToFillCreditCard(
          _, ElementsAre(
                 EqualsSuggestionFields(
                     virtual_card.CardNameForAutofillDisplay(
                         virtual_card.nickname()),
                     virtual_card.ObfuscatedNumberWithVisibleLastFourDigits(),
                     /*is_selectable=*/false),
                 EqualsSuggestionFields(
                     credit_card.CardNameForAutofillDisplay(
                         credit_card.nickname()),
                     credit_card.ObfuscatedNumberWithVisibleLastFourDigits(),
                     /*is_selectable=*/true))));

  TryToShowTouchToFill(/*expected_success=*/true);
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest,
       ShouldShowGPayLogo_LocalCardOnly) {
  ASSERT_FALSE(touch_to_fill_delegate_->ShouldShowGPayLogo());

  autofill_client()
      .GetPersonalDataManager()
      .payments_data_manager()
      .AddCreditCard(test::GetCreditCard());

  EXPECT_FALSE(touch_to_fill_delegate_->ShouldShowGPayLogo());
}

TEST_F(TouchToFillPaymentMethodDelegateAndroidImplCreditCardUnitTest,
       ShouldShowGPayLogo_WithServerCard) {
  ASSERT_FALSE(touch_to_fill_delegate_->ShouldShowGPayLogo());

  autofill_client()
      .GetPersonalDataManager()
      .payments_data_manager()
      .AddServerCreditCardForTest(
          std::make_unique<CreditCard>(test::GetMaskedServerCard()));

  EXPECT_TRUE(touch_to_fill_delegate_->ShouldShowGPayLogo());
}

}  // namespace
}  // namespace autofill
