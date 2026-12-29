// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/touch_to_fill/autofill/android/touch_to_fill_payment_method_controller_impl.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/language_tag.h"
#include "base/test/mock_callback.h"
#include "chrome/browser/touch_to_fill/autofill/android/touch_to_fill_payment_method_delegate_android_impl.h"
#include "chrome/browser/touch_to_fill/autofill/android/touch_to_fill_payment_method_view.h"
#include "chrome/browser/touch_to_fill/autofill/android/touch_to_fill_payment_method_view_controller.h"
#include "chrome/browser/ui/android/tab_model/tab_model_list.h"
#include "chrome/browser/ui/android/tab_model/tab_model_test_helper.h"
#include "chrome/browser/ui/autofill/payments/android_bnpl_ui_delegate.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/autofill/content/browser/test_autofill_client_injector.h"
#include "components/autofill/content/browser/test_autofill_manager_injector.h"
#include "components/autofill/content/browser/test_content_autofill_client.h"
#include "components/autofill/core/browser/data_manager/payments/payments_data_manager.h"
#include "components/autofill/core/browser/data_manager/personal_data_manager.h"
#include "components/autofill/core/browser/data_model/payments/bnpl_issuer.h"
#include "components/autofill/core/browser/data_model/valuables/loyalty_card.h"
#include "components/autofill/core/browser/foundations/test_autofill_client.h"
#include "components/autofill/core/browser/foundations/test_browser_autofill_manager.h"
#include "components/autofill/core/browser/integrators/touch_to_fill/touch_to_fill_payment_method_delegate.h"
#include "components/autofill/core/browser/metrics/autofill_metrics.h"
#include "components/autofill/core/browser/payments/bnpl_util.h"
#include "components/autofill/core/browser/payments/payments_util.h"
#include "components/autofill/core/browser/payments/test_legal_message_line.h"
#include "components/autofill/core/browser/suggestions/suggestion.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/browser/test_utils/valuables_data_test_util.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/grit/components_scaled_resources.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/range/range.h"

namespace autofill {
namespace {

using ::testing::_;
using ::testing::ElementsAreArray;
using ::testing::Field;
using ::testing::FieldsAre;
using ::testing::Matcher;
using ::testing::Mock;
using ::testing::Ref;
using ::testing::Return;

Matcher<const payments::BnplIssuerContext&> EqualBnplIssuerContext(
    const payments::BnplIssuerContext& bnpl_issuer_context) {
  return AllOf(
      Field(&payments::BnplIssuerContext::issuer, bnpl_issuer_context.issuer),
      Field(&payments::BnplIssuerContext::eligibility,
            bnpl_issuer_context.eligibility));
}

class MockTouchToFillPaymentMethodViewImpl
    : public TouchToFillPaymentMethodView {
 public:
  MockTouchToFillPaymentMethodViewImpl() {
    ON_CALL(*this, ShowPaymentMethods).WillByDefault(Return(true));
    ON_CALL(*this, ShowIbans).WillByDefault(Return(true));
    ON_CALL(*this, ShowBnplIssuerTos).WillByDefault(Return(true));
    ON_CALL(*this, ShowBnplIssuers).WillByDefault(Return(true));
  }
  ~MockTouchToFillPaymentMethodViewImpl() override = default;

  MOCK_METHOD(bool,
              ShowPaymentMethods,
              ((TouchToFillPaymentMethodViewController * controller),
               (base::span<const Suggestion> suggestions),
               (const payments::TouchToFillDisplayOptions& options)));
  MOCK_METHOD(bool,
              ShowIbans,
              (TouchToFillPaymentMethodViewController * controller,
               base::span<const Iban> ibans_to_suggest));
  MOCK_METHOD(bool,
              ShowAffiliatedLoyaltyCards,
              (TouchToFillPaymentMethodViewController * controller,
               base::span<const LoyaltyCard> affiliated_loyalty_cards,
               base::span<const LoyaltyCard> all_loyalty_cards,
               bool first_time_usage));
  MOCK_METHOD(bool,
              ShowAllLoyaltyCards,
              (TouchToFillPaymentMethodViewController * controller,
               base::span<const LoyaltyCard> all_loyalty_cards));
  MOCK_METHOD(
      bool,
      OnPurchaseAmountExtracted,
      (base::span<const payments::BnplIssuerContext> bnpl_issuer_contexts,
       std::optional<int64_t> extracted_amount,
       bool is_amount_supported_by_any_issuer,
       const std::optional<base::i18n::LanguageTag>& app_locale));
  MOCK_METHOD(bool,
              ShowProgressScreen,
              (TouchToFillPaymentMethodViewController * controller));
  MOCK_METHOD(
      bool,
      ShowBnplIssuers,
      (base::span<const payments::BnplIssuerContext> bnpl_issuer_contexts,
       const base::i18n::LanguageTag& app_locale));
  MOCK_METHOD(bool,
              ShowErrorScreen,
              (TouchToFillPaymentMethodViewController * controller,
               const std::u16string& title,
               const std::u16string& description));
  MOCK_METHOD(bool,
              ShowBnplIssuerTos,
              (const payments::BnplIssuerTosDetail& bnpl_issuer_tos_detail));
  MOCK_METHOD(void, Hide, ());
  MOCK_METHOD(void, SetVisible, (bool visible));
};

class MockTouchToFillPaymentMethodDelegateAndroidImpl
    : public TouchToFillPaymentMethodDelegateAndroidImpl {
 public:
  explicit MockTouchToFillPaymentMethodDelegateAndroidImpl(
      TestBrowserAutofillManager* autofill_manager)
      : TouchToFillPaymentMethodDelegateAndroidImpl(autofill_manager) {
    ON_CALL(*this, ShouldShowScanCreditCard).WillByDefault(Return(true));
    ON_CALL(*this, ShouldShowGPayLogo).WillByDefault(Return(true));
  }
  ~MockTouchToFillPaymentMethodDelegateAndroidImpl() override = default;

  base::WeakPtr<MockTouchToFillPaymentMethodDelegateAndroidImpl>
  GetWeakPointer() {
    return weak_factory_.GetWeakPtr();
  }

  MOCK_METHOD(bool, IsShowingTouchToFill, (), (override));
  MOCK_METHOD(bool,
              IntendsToShowTouchToFill,
              (FormGlobalId, FieldGlobalId),
              (override));
  MOCK_METHOD(bool, ShouldShowScanCreditCard, (), (override));
  MOCK_METHOD(bool, ShouldShowGPayLogo, (), (const, override));
  MOCK_METHOD(void, ScanCreditCard, (), (override));
  MOCK_METHOD(void, OnCreditCardScanned, (const CreditCard& card), (override));
  MOCK_METHOD(void, ShowPaymentMethodSettings, (), (override));
  MOCK_METHOD(void,
              CreditCardSuggestionSelected,
              (std::string unique_id, bool is_virtual),
              (override));
  MOCK_METHOD(void,
              BnplSuggestionSelected,
              (std::optional<int64_t> extracted_amount),
              (override));
  MOCK_METHOD(void,
              IbanSuggestionSelected,
              ((std::variant<Iban::Guid, Iban::InstrumentId> backend_id)),
              (override));
  MOCK_METHOD(void,
              OnDismissed,
              (bool dismissed_by_user, bool should_reshow),
              (override));
  MOCK_METHOD(void,
              SetCancelCallback,
              (base::OnceClosure cancel_callback),
              (override));
  MOCK_METHOD(void,
              SetSelectedIssuerCallback,
              (base::OnceCallback<void(BnplIssuer)> selected_issuer_callback),
              (override));
  MOCK_METHOD(void, SetBnplTosAcceptCallback, (base::OnceClosure), (override));
  MOCK_METHOD(void,
              OnBnplIssuerSuggestionSelected,
              (const std::string& issuer_id),
              (override));
  MOCK_METHOD(void, OnBnplTosAccepted, (), (override));
  MOCK_METHOD(void, OnUserDecisionToUseSavedCards, (), (override));

 private:
  std::unique_ptr<TouchToFillKeyboardSuppressor> suppressor_;
  base::WeakPtrFactory<MockTouchToFillPaymentMethodDelegateAndroidImpl>
      weak_factory_{this};
};

class TestContentAutofillClientWithTouchToFillPaymentMethodController
    : public TestContentAutofillClient {
 public:
  using TestContentAutofillClient::TestContentAutofillClient;

  TouchToFillPaymentMethodControllerImpl& payment_method_controller() {
    return payment_method_controller_;
  }

 private:
  TouchToFillPaymentMethodControllerImpl payment_method_controller_{this};
};

class TouchToFillPaymentMethodControllerImplTest
    : public ChromeRenderViewHostTestHarness {
 protected:
  TouchToFillPaymentMethodControllerImplTest() = default;
  ~TouchToFillPaymentMethodControllerImplTest() override = default;

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    tab_model_.emplace(profile());
    TabModelList::AddTabModel(&*tab_model_);
    tab_model_->SetWebContentsList({web_contents()});
    tab_model_->SetIsActiveModel(true);

    NavigateAndCommit(GURL("about:blank"));
    FocusWebContentsOnMainFrame();
    ASSERT_TRUE(web_contents()->GetFocusedFrame());
    autofill_manager().set_touch_to_fill_payment_method_delegate(
        std::make_unique<MockTouchToFillPaymentMethodDelegateAndroidImpl>(
            &autofill_manager()));
    mock_view_ = std::make_unique<MockTouchToFillPaymentMethodViewImpl>();
  }

  void AddSecondWebContents() {
    CHECK(!second_web_contents_);
    second_web_contents_ = content::WebContents::Create(
        content::WebContents::CreateParams(profile()));
    tab_model_->SetWebContentsList(
        {second_web_contents_.get(), web_contents()});
  }

  void SetUpIbanFormField() {
    some_form_data_ = test::CreateTestIbanFormData();
    some_form_ = some_form_data_.global_id();
    some_field_ = test::MakeFieldGlobalId();
  }

  void SetUpLoyaltyCardFormField() {
    some_form_data_ = test::CreateTestLoyaltyCardFormData();
    some_form_ = some_form_data_.global_id();
    some_field_ = test::MakeFieldGlobalId();
  }

  void TearDown() override {
    mock_view_.reset();
    second_web_contents_.reset();
    TabModelList::RemoveTabModel(&*tab_model_);
    ChromeRenderViewHostTestHarness::TearDown();
  }

  TestContentAutofillClientWithTouchToFillPaymentMethodController&
  autofill_client() {
    return *autofill_client_injector_[web_contents()];
  }

  TestBrowserAutofillManager& autofill_manager() {
    return *autofill_manager_injector_[web_contents()];
  }

  TouchToFillPaymentMethodControllerImpl& payment_method_controller() {
    return autofill_client().payment_method_controller();
  }

  MockTouchToFillPaymentMethodDelegateAndroidImpl& ttf_delegate() {
    return *static_cast<MockTouchToFillPaymentMethodDelegateAndroidImpl*>(
        autofill_manager().touch_to_fill_payment_method_delegate());
  }

  const std::vector<CreditCard> credit_cards_ = {test::GetCreditCard(),
                                                 test::GetCreditCard2()};
  const std::vector<Iban> ibans_ = {test::GetLocalIban(),
                                    test::GetServerIban()};
  const std::vector<LoyaltyCard> all_loyalty_cards_ = {
      test::CreateLoyaltyCard(), test::CreateLoyaltyCard2()};
  const std::vector<LoyaltyCard> affiliated_loyalty_cards_ = {
      test::CreateLoyaltyCard()};
  const std::vector<Suggestion> suggestions_{
      test::CreateAutofillSuggestion(
          SuggestionType::kCreditCardEntry,
          credit_cards_[0].CardNameForAutofillDisplay(),
          credit_cards_[0].ObfuscatedNumberWithVisibleLastFourDigits(),
          /*has_deactivated_style=*/false),
      test::CreateAutofillSuggestion(
          SuggestionType::kCreditCardEntry,
          credit_cards_[1].CardNameForAutofillDisplay(),
          credit_cards_[1].ObfuscatedNumberWithVisibleLastFourDigits(),
          /*has_deactivated_style=*/false)};
  const std::vector<payments::BnplIssuerContext> bnpl_issuer_contexts_ = {
      payments::BnplIssuerContext(test::GetTestLinkedBnplIssuer(),
                                  payments::BnplIssuerEligibilityForPage::
                                      kNotEligibleIssuerDoesNotSupportMerchant),
      payments::BnplIssuerContext(
          test::GetTestLinkedBnplIssuer(BnplIssuer::IssuerId::kBnplZip),
          payments::BnplIssuerEligibilityForPage::
              kNotEligibleCheckoutAmountTooLow),
      payments::BnplIssuerContext(
          test::GetTestLinkedBnplIssuer(BnplIssuer::IssuerId::kBnplAfterpay),
          payments::BnplIssuerEligibilityForPage::
              kNotEligibleCheckoutAmountTooHigh)};
  std::unique_ptr<MockTouchToFillPaymentMethodViewImpl> mock_view_;

  void OnBeforeAskForValuesToFill() {
    EXPECT_CALL(ttf_delegate(), IsShowingTouchToFill).WillOnce(Return(false));
    EXPECT_CALL(ttf_delegate(), IntendsToShowTouchToFill)
        .WillOnce(Return(true));
    payment_method_controller()
        .keyboard_suppressor_for_test()
        .OnBeforeAskForValuesToFill(autofill_manager(), some_form_, some_field_,
                                    some_form_data_);
    EXPECT_TRUE(payment_method_controller()
                    .keyboard_suppressor_for_test()
                    .is_suppressing());
  }

  void OnAfterAskForValuesToFill() {
    EXPECT_TRUE(payment_method_controller()
                    .keyboard_suppressor_for_test()
                    .is_suppressing());
    EXPECT_CALL(ttf_delegate(), IsShowingTouchToFill).WillOnce(Return(true));
    payment_method_controller()
        .keyboard_suppressor_for_test()
        .OnAfterAskForValuesToFill(autofill_manager(), some_form_, some_field_);
    EXPECT_TRUE(payment_method_controller()
                    .keyboard_suppressor_for_test()
                    .is_suppressing());
  }

  void ForwardDelegateBnplCallbacks() {
    ON_CALL(ttf_delegate(), SetCancelCallback)
        .WillByDefault([this](base::OnceClosure cancel_callback) {
          ttf_delegate()
              .TouchToFillPaymentMethodDelegateAndroidImpl::SetCancelCallback(
                  std::move(cancel_callback));
        });
    ON_CALL(ttf_delegate(), OnDismissed)
        .WillByDefault([this](bool dismissed_by_user, bool should_reshow) {
          ttf_delegate()
              .TouchToFillPaymentMethodDelegateAndroidImpl::OnDismissed(
                  dismissed_by_user, should_reshow);
        });
  }

 private:
  test::AutofillUnitTestEnvironment autofill_test_environment_;
  TestAutofillClientInjector<
      TestContentAutofillClientWithTouchToFillPaymentMethodController>
      autofill_client_injector_;
  TestAutofillManagerInjector<TestBrowserAutofillManager>
      autofill_manager_injector_;

  std::optional<TestTabModel> tab_model_;
  std::unique_ptr<content::WebContents> second_web_contents_;

  FormData some_form_data_ =
      test::CreateTestCreditCardFormData(/*is_https=*/true,
                                         /*use_month_type=*/false);
  FormGlobalId some_form_ = some_form_data_.global_id();
  FieldGlobalId some_field_ = test::MakeFieldGlobalId();
};

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       ShowPaymentMethodsPassesCreditCardsToTheView_NewUser) {
  base::HistogramTester histogram_tester;
  // Test that the cards have propagated to the view.
  EXPECT_CALL(*mock_view_,
              ShowPaymentMethods(
                  &payment_method_controller(), ElementsAreArray(suggestions_),
                  payments::TouchToFillDisplayOptions{
                      .show_scan_credit_card = true, .show_gpay_logo = true}));
  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowPaymentMethods(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(), suggestions_);
  OnAfterAskForValuesToFill();

  histogram_tester.ExpectUniqueSample(
      "Autofill.ScanCreditCardPrompt.NewUser.Shown.EntryPoint",
      AutofillMetrics::ScanCreditCardPromptEntryPoint::kBottomsheet, 1);
}

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       ShowPaymentMethodsPassesCreditCardsToTheView_ExistingUser) {
  autofill_client()
      .GetPersonalDataManager()
      .payments_data_manager()
      .AddCreditCard(test::GetCreditCard());
  base::HistogramTester histogram_tester;
  EXPECT_CALL(*mock_view_,
              ShowPaymentMethods(
                  &payment_method_controller(), ElementsAreArray(suggestions_),
                  payments::TouchToFillDisplayOptions{
                      .show_scan_credit_card = true, .show_gpay_logo = true}));
  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowPaymentMethods(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(), suggestions_);
  OnAfterAskForValuesToFill();

  histogram_tester.ExpectUniqueSample(
      "Autofill.ScanCreditCardPrompt.ExistingUser.Shown.EntryPoint",
      AutofillMetrics::ScanCreditCardPromptEntryPoint::kBottomsheet, 1);
}

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       ShowIbansPassesIbansToTheView) {
  SetUpIbanFormField();
  // Test that the IBANs have propagated to the view.
  EXPECT_CALL(*mock_view_, ShowIbans(&payment_method_controller(),
                                     ElementsAreArray(ibans_)));
  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowIbans(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(), ibans_);
  OnAfterAskForValuesToFill();
}

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       ShowAffiliatedLoyaltyCardsPassesLoyaltyCardsToTheView) {
  SetUpLoyaltyCardFormField();
  // Test that the loyalty cards have propagated to the view.
  EXPECT_CALL(*mock_view_, ShowAffiliatedLoyaltyCards(
                               &payment_method_controller(),
                               ElementsAreArray(affiliated_loyalty_cards_),
                               ElementsAreArray(all_loyalty_cards_),
                               /*first_time_usage*/ true));
  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowAffiliatedLoyaltyCards(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(),
      affiliated_loyalty_cards_, all_loyalty_cards_, /*first_time_usage*/ true);
  OnAfterAskForValuesToFill();
}

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       ScanCreditCardIsCalled_NewUser) {
  base::HistogramTester histogram_tester;
  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowPaymentMethods(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(), suggestions_);
  OnAfterAskForValuesToFill();
  EXPECT_CALL(ttf_delegate(), ScanCreditCard);
  payment_method_controller().ScanCreditCard();

  histogram_tester.ExpectUniqueSample(
      "Autofill.ScanCreditCardPrompt.NewUser.Selected.EntryPoint",
      AutofillMetrics::ScanCreditCardPromptEntryPoint::kBottomsheet, 1);
}

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       ScanCreditCardIsCalled_ExistingUser) {
  autofill_client()
      .GetPersonalDataManager()
      .payments_data_manager()
      .AddCreditCard(test::GetCreditCard());
  base::HistogramTester histogram_tester;
  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowPaymentMethods(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(), suggestions_);
  OnAfterAskForValuesToFill();
  EXPECT_CALL(ttf_delegate(), ScanCreditCard);
  payment_method_controller().ScanCreditCard();

  histogram_tester.ExpectUniqueSample(
      "Autofill.ScanCreditCardPrompt.ExistingUser.Selected.EntryPoint",
      AutofillMetrics::ScanCreditCardPromptEntryPoint::kBottomsheet, 1);
}

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       ShowPaymentMethodSettingsIsCalledForCards) {
  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowPaymentMethods(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(), suggestions_);
  OnAfterAskForValuesToFill();
  EXPECT_CALL(ttf_delegate(), ShowPaymentMethodSettings);
  payment_method_controller().ShowPaymentMethodSettings();
}

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       ShowPaymentMethodSettingsIsCalledForIbans) {
  SetUpIbanFormField();
  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowIbans(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(), ibans_);
  OnAfterAskForValuesToFill();
  EXPECT_CALL(ttf_delegate(), ShowPaymentMethodSettings);
  payment_method_controller().ShowPaymentMethodSettings();
}

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       ServerIbanSuggestionSelectedPreserves64BitInstrumentId) {
  // Exceeds INT32_MAX to catch 32-bit `long` truncation on ILP32 targets.
  constexpr int64_t kInstrumentId = int64_t{1} << 40;
  SetUpIbanFormField();
  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowIbans(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(), ibans_);
  OnAfterAskForValuesToFill();

  EXPECT_CALL(ttf_delegate(), IbanSuggestionSelected(
                                  std::variant<Iban::Guid, Iban::InstrumentId>(
                                      Iban::InstrumentId(kInstrumentId))));
  payment_method_controller().ServerIbanSuggestionSelected(kInstrumentId);
}

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       OnPurchaseAmountExtractedOnPreexistingView) {
  std::optional<int64_t> extracted_amount = 12345;
  std::optional<base::i18n::LanguageTag> app_locale =
      base::i18n::GetKnownLanguageTag("en-US");
  EXPECT_CALL(*mock_view_,
              ShowPaymentMethods(
                  &payment_method_controller(), ElementsAreArray(suggestions_),
                  payments::TouchToFillDisplayOptions{
                      .show_scan_credit_card = true, .show_gpay_logo = true}));
  EXPECT_CALL(*mock_view_,
              OnPurchaseAmountExtracted(
                  testing::ElementsAre(
                      EqualBnplIssuerContext(bnpl_issuer_contexts_[0]),
                      EqualBnplIssuerContext(bnpl_issuer_contexts_[1]),
                      EqualBnplIssuerContext(bnpl_issuer_contexts_[2])),
                  extracted_amount,
                  /*is_amount_supported_by_any_issuer=*/true, app_locale));

  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowPaymentMethods(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(), suggestions_);
  payment_method_controller().OnPurchaseAmountExtracted(
      bnpl_issuer_contexts_, extracted_amount,
      /*is_amount_supported_by_any_issuer=*/true, app_locale,
      /*selected_issuer_callback=*/base::DoNothing(),
      /*cancel_callback=*/base::DoNothing());
  OnAfterAskForValuesToFill();
}

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       OnPurchaseAmountExtractedAbortsIfNoViewAvailable) {
  EXPECT_CALL(*mock_view_, OnPurchaseAmountExtracted).Times(0);

  OnBeforeAskForValuesToFill();
  payment_method_controller().OnPurchaseAmountExtracted(
      bnpl_issuer_contexts_, /*extracted_amount=*/12345,
      /*is_amount_supported_by_any_issuer=*/true,
      /*app_locale=*/base::i18n::GetKnownLanguageTag("en-US"),
      /*selected_issuer_callback=*/base::DoNothing(),
      /*cancel_callback=*/base::DoNothing());
  OnAfterAskForValuesToFill();
}

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       ShowProgressScreenOnPreexistingView) {
  EXPECT_CALL(*mock_view_,
              ShowPaymentMethods(
                  &payment_method_controller(), ElementsAreArray(suggestions_),
                  payments::TouchToFillDisplayOptions{
                      .show_scan_credit_card = true, .show_gpay_logo = true}));
  EXPECT_CALL(*mock_view_, ShowProgressScreen(&payment_method_controller()))
      .WillOnce(Return(true));

  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowPaymentMethods(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(), suggestions_);
  payment_method_controller().ShowProgressScreen(
      /*view=*/nullptr, /*cancel_callback=*/base::DoNothing());
  OnAfterAskForValuesToFill();
}

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       ShowProgressScreenOnNewView) {
  EXPECT_CALL(*mock_view_, ShowProgressScreen(&payment_method_controller()))
      .WillOnce(Return(true));

  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowProgressScreen(
      std::move(mock_view_), /*cancel_callback=*/base::DoNothing());
  OnAfterAskForValuesToFill();
}

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       ShowProgressScreenAbortsIfNoViewAvailable) {
  EXPECT_CALL(*mock_view_, ShowProgressScreen).Times(0);

  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowProgressScreen(
      /*view=*/nullptr, /*cancel_callback=*/base::DoNothing());
  OnAfterAskForValuesToFill();
}

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       ShowProgressScreenPrefersUsingNewViewOverPreexistingView) {
  std::unique_ptr<MockTouchToFillPaymentMethodViewImpl> new_mock_view =
      std::make_unique<MockTouchToFillPaymentMethodViewImpl>();

  EXPECT_CALL(*mock_view_,
              ShowPaymentMethods(
                  &payment_method_controller(), ElementsAreArray(suggestions_),
                  payments::TouchToFillDisplayOptions{
                      .show_scan_credit_card = true, .show_gpay_logo = true}));
  EXPECT_CALL(*mock_view_, ShowProgressScreen).Times(0);
  EXPECT_CALL(*new_mock_view, ShowProgressScreen(&payment_method_controller()))
      .WillOnce(Return(true));

  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowPaymentMethods(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(), suggestions_);
  payment_method_controller().ShowProgressScreen(
      std::move(new_mock_view), /*cancel_callback=*/base::DoNothing());
  OnAfterAskForValuesToFill();
}

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       ShowBnplIssuersPassesContextsToTheView) {
  // Test that the BNPL issuer contexts have propagated to the view.
  ASSERT_EQ(3U, bnpl_issuer_contexts_.size());
  EXPECT_CALL(
      *mock_view_,
      ShowBnplIssuers(testing::ElementsAre(
                          EqualBnplIssuerContext(bnpl_issuer_contexts_[0]),
                          EqualBnplIssuerContext(bnpl_issuer_contexts_[1]),
                          EqualBnplIssuerContext(bnpl_issuer_contexts_[2])),
                      base::i18n::GetKnownLanguageTag("en-US")));

  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowPaymentMethods(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(), suggestions_);
  payment_method_controller().ShowBnplIssuers(
      bnpl_issuer_contexts_,
      /*app_locale=*/base::i18n::GetKnownLanguageTag("en-US"),
      /*selected_issuer_callback=*/base::DoNothing(),
      /*cancel_callback=*/base::DoNothing());
  OnAfterAskForValuesToFill();
}

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       ShowBnplIssuersOnPreexistingView) {
  base::MockOnceClosure mock_cancel_callback;
  base::MockOnceCallback<void(BnplIssuer)> mock_selected_issuer_callback;
  EXPECT_CALL(*mock_view_,
              ShowPaymentMethods(
                  &payment_method_controller(), ElementsAreArray(suggestions_),
                  payments::TouchToFillDisplayOptions{
                      .show_scan_credit_card = true, .show_gpay_logo = true}));
  EXPECT_CALL(*mock_view_,
              ShowBnplIssuers(ElementsAreArray(bnpl_issuer_contexts_),
                              base::i18n::GetKnownLanguageTag("en-US")))
      .WillOnce(Return(true));
  EXPECT_CALL(ttf_delegate(), SetCancelCallback);
  EXPECT_CALL(ttf_delegate(), SetSelectedIssuerCallback);

  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowPaymentMethods(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(), suggestions_);
  payment_method_controller().ShowBnplIssuers(
      bnpl_issuer_contexts_,
      /*app_locale=*/base::i18n::GetKnownLanguageTag("en-US"),
      mock_selected_issuer_callback.Get(), mock_cancel_callback.Get());
  OnAfterAskForValuesToFill();
}

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       ShowBnplIssuersAbortsIfNoViewAvailable) {
  base::MockOnceClosure mock_cancel_callback;
  base::MockOnceCallback<void(BnplIssuer)> mock_selected_issuer_callback;
  EXPECT_CALL(*mock_view_, ShowBnplIssuers).Times(0);
  EXPECT_CALL(ttf_delegate(), SetCancelCallback).Times(0);
  EXPECT_CALL(ttf_delegate(), SetSelectedIssuerCallback).Times(0);

  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowBnplIssuers(
      bnpl_issuer_contexts_,
      /*app_locale=*/base::i18n::GetKnownLanguageTag("en-US"),
      mock_selected_issuer_callback.Get(), mock_cancel_callback.Get());
  OnAfterAskForValuesToFill();
}

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       ShowBnplIssuerTosPassesTextsAndIconsToTheView_LinkedIssuer) {
  payments::BnplTosModel bnpl_tos_model;
  bnpl_tos_model.issuer =
      test::GetTestLinkedBnplIssuer(BnplIssuer::IssuerId::kBnplAffirm);
  bnpl_tos_model.legal_message_lines = {
      TestLegalMessageLine("This is the entire message.")};

  // Test that the BNPL issuer ToS info have propagated to the view.
  EXPECT_CALL(*mock_view_, ShowBnplIssuerTos(FieldsAre(
                               BnplIssuer::IssuerId::kBnplAffirm, true,
                               u"Affirm", bnpl_tos_model.legal_message_lines)));
  EXPECT_CALL(ttf_delegate(), SetCancelCallback);
  EXPECT_CALL(ttf_delegate(), SetBnplTosAcceptCallback);

  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowPaymentMethods(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(), suggestions_);
  OnAfterAskForValuesToFill();
  payment_method_controller().ShowBnplIssuerTos(
      bnpl_tos_model, /*accept_callback=*/base::DoNothing(),
      /*cancel_callback=*/base::DoNothing());
  OnAfterAskForValuesToFill();
}

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       ShowBnplIssuerTosPassesTextsAndIconsToTheView_UnlinkedIssuer) {
  payments::BnplTosModel bnpl_tos_model;
  bnpl_tos_model.issuer = test::GetTestUnlinkedBnplIssuer();
  bnpl_tos_model.legal_message_lines = {
      TestLegalMessageLine("This is the entire message.")};
  bnpl_tos_model.issuer.set_issuer_id(BnplIssuer::IssuerId::kBnplZip);

  // Test that the BNPL issuer ToS info have propagated to the view.
  EXPECT_CALL(*mock_view_, ShowBnplIssuerTos(FieldsAre(
                               BnplIssuer::IssuerId::kBnplZip, false, u"Zip",
                               bnpl_tos_model.legal_message_lines)));
  EXPECT_CALL(ttf_delegate(), SetCancelCallback);
  EXPECT_CALL(ttf_delegate(), SetBnplTosAcceptCallback);

  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowPaymentMethods(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(), suggestions_);
  OnAfterAskForValuesToFill();
  payment_method_controller().ShowBnplIssuerTos(
      bnpl_tos_model, /*accept_callback=*/base::DoNothing(),
      /*cancel_callback=*/base::DoNothing());
  OnAfterAskForValuesToFill();
}

TEST_F(TouchToFillPaymentMethodControllerImplTest, BnplSuggestionSelected) {
  std::optional<int64_t> extracted_amount = 12345;
  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowPaymentMethods(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(), suggestions_);
  OnAfterAskForValuesToFill();

  EXPECT_CALL(ttf_delegate(), BnplSuggestionSelected(extracted_amount));
  payment_method_controller().BnplSuggestionSelected(extracted_amount);
}

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       OnUserDecisionToUseSavedCards) {
  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowPaymentMethods(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(), suggestions_);
  OnAfterAskForValuesToFill();

  EXPECT_CALL(ttf_delegate(), OnUserDecisionToUseSavedCards());
  payment_method_controller().OnUserDecisionToUseSavedCards();
}

// Tests that accepting a (credit card) suggestion on TTF from an inactive tab
// is a no-op.
TEST_F(TouchToFillPaymentMethodControllerImplTest,
       CreditCardSuggestionSelected_AbortsIfInactiveWebContents) {
  MockTouchToFillPaymentMethodViewImpl* raw_mock_view = mock_view_.get();

  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowPaymentMethods(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(), suggestions_);
  OnAfterAskForValuesToFill();

  AddSecondWebContents();

  // Expect that Hide() is called on the view, and the delegate is NOT called.
  EXPECT_CALL(*raw_mock_view, Hide());
  EXPECT_CALL(ttf_delegate(), CreditCardSuggestionSelected).Times(0);

  payment_method_controller().CreditCardSuggestionSelected(
      "some_guid", /*is_virtual=*/false);

  testing::Mock::VerifyAndClearExpectations(raw_mock_view);
  testing::Mock::VerifyAndClearExpectations(&ttf_delegate());
}

TEST_F(TouchToFillPaymentMethodControllerImplTest, ShowErrorScreenOnNewView) {
  const std::u16string title = u"Error Title";
  const std::u16string description = u"Error Description";

  EXPECT_CALL(*mock_view_,
              ShowErrorScreen(&payment_method_controller(), title, description))
      .WillOnce(Return(true));

  OnBeforeAskForValuesToFill();
  EXPECT_TRUE(payment_method_controller().ShowErrorScreen(std::move(mock_view_),
                                                          title, description));
  OnAfterAskForValuesToFill();
}

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       ShowErrorScreenOnPreexistingView) {
  const std::u16string title = u"Error Title";
  const std::u16string description = u"Error Description";

  EXPECT_CALL(*mock_view_,
              ShowPaymentMethods(
                  &payment_method_controller(), ElementsAreArray(suggestions_),
                  payments::TouchToFillDisplayOptions{
                      .show_scan_credit_card = true, .show_gpay_logo = true}))
      .WillOnce(Return(true));
  EXPECT_CALL(*mock_view_,
              ShowErrorScreen(&payment_method_controller(), title, description))
      .WillOnce(Return(true));

  OnBeforeAskForValuesToFill();
  EXPECT_TRUE(payment_method_controller().ShowPaymentMethods(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(), suggestions_));
  EXPECT_TRUE(payment_method_controller().ShowErrorScreen(
      /*view=*/nullptr, title, description));
  OnAfterAskForValuesToFill();
}

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       ShowErrorScreenAbortsIfNoViewAvailable) {
  EXPECT_CALL(*mock_view_, ShowErrorScreen).Times(0);

  OnBeforeAskForValuesToFill();
  EXPECT_FALSE(payment_method_controller().ShowErrorScreen(
      /*view=*/nullptr, u"Error Title", u"Error Description"));
  OnAfterAskForValuesToFill();
  OnAfterAskForValuesToFill();
}

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       ShowErrorScreenPrefersUsingNewViewOverPreexistingView) {
  std::unique_ptr<MockTouchToFillPaymentMethodViewImpl> new_mock_view =
      std::make_unique<MockTouchToFillPaymentMethodViewImpl>();
  const std::u16string title = u"Error Title";
  const std::u16string description = u"Error Description";

  EXPECT_CALL(*mock_view_,
              ShowPaymentMethods(
                  &payment_method_controller(), ElementsAreArray(suggestions_),
                  payments::TouchToFillDisplayOptions{
                      .show_scan_credit_card = true, .show_gpay_logo = true}))
      .WillOnce(Return(true));
  EXPECT_CALL(*mock_view_, ShowErrorScreen).Times(0);
  EXPECT_CALL(*new_mock_view,
              ShowErrorScreen(&payment_method_controller(), title, description))
      .WillOnce(Return(true));

  OnBeforeAskForValuesToFill();
  EXPECT_TRUE(payment_method_controller().ShowPaymentMethods(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(), suggestions_));
  EXPECT_TRUE(payment_method_controller().ShowErrorScreen(
      std::move(new_mock_view), title, description));
  OnAfterAskForValuesToFill();
}

TEST_F(TouchToFillPaymentMethodControllerImplTest, OnDismissedIsCalled) {
  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowPaymentMethods(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(), suggestions_);
  OnAfterAskForValuesToFill();

  EXPECT_CALL(ttf_delegate(), OnDismissed);
  payment_method_controller().OnDismissed(/*dismissed_by_user=*/true,
                                          /*should_reshow=*/false);
}

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       OnDismissedPassesDismissedByUserToDelegate) {
  EXPECT_CALL(*mock_view_, ShowProgressScreen(&payment_method_controller()))
      .WillOnce(Return(true));
  EXPECT_CALL(ttf_delegate(), OnDismissed(/*dismissed_by_user=*/true,
                                          /*should_reshow=*/true));

  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowPaymentMethods(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(), suggestions_);
  payment_method_controller().ShowProgressScreen(
      /*view=*/nullptr,
      /*cancel_callback=*/base::DoNothing());
  OnAfterAskForValuesToFill();

  payment_method_controller().OnDismissed(/*dismissed_by_user=*/true,
                                          /*should_reshow=*/true);
}

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       OnDismissedPassesNotDismissedByUserToDelegate) {
  EXPECT_CALL(*mock_view_, ShowProgressScreen(&payment_method_controller()))
      .WillOnce(Return(true));
  EXPECT_CALL(ttf_delegate(), OnDismissed(/*dismissed_by_user=*/false,
                                          /*should_reshow=*/false));

  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowPaymentMethods(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(), suggestions_);
  payment_method_controller().ShowProgressScreen(
      /*view=*/nullptr,
      /*cancel_callback=*/base::DoNothing());
  OnAfterAskForValuesToFill();

  payment_method_controller().OnDismissed(/*dismissed_by_user=*/false,
                                          /*should_reshow=*/false);
}

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       OnBnplIssuerSuggestionSelected_ForwardsCallToDelegate) {
  EXPECT_CALL(*mock_view_,
              ShowBnplIssuers(ElementsAreArray(bnpl_issuer_contexts_),
                              base::i18n::GetKnownLanguageTag("en-US")))
      .WillOnce(Return(true));
  EXPECT_CALL(ttf_delegate(),
              OnBnplIssuerSuggestionSelected(/*issuer_id=*/"affirm"));

  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowPaymentMethods(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(), suggestions_);
  payment_method_controller().ShowBnplIssuers(
      bnpl_issuer_contexts_,
      /*app_locale=*/base::i18n::GetKnownLanguageTag("en-US"),
      /*selected_issuer_callback=*/base::DoNothing(),
      /*cancel_callback=*/base::DoNothing());
  OnAfterAskForValuesToFill();

  payment_method_controller().OnBnplIssuerSuggestionSelected(
      /*issuer_id=*/"affirm");
}

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       OnBnplTosAccepted_ForwardsCallToDelegate) {
  payments::BnplTosModel bnpl_tos_model;
  bnpl_tos_model.issuer = test::GetTestUnlinkedBnplIssuer();
  bnpl_tos_model.legal_message_lines = {
      TestLegalMessageLine("This is the entire message.")};

  // Test that the BNPL issuer ToS info have propagated to the view.
  EXPECT_CALL(*mock_view_, ShowBnplIssuerTos).WillOnce(Return(true));
  EXPECT_CALL(ttf_delegate(), OnBnplTosAccepted());

  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowPaymentMethods(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(), suggestions_);
  OnAfterAskForValuesToFill();
  payment_method_controller().ShowBnplIssuerTos(
      bnpl_tos_model, /*accept_callback=*/base::DoNothing(),
      /*cancel_callback=*/base::DoNothing());
  OnAfterAskForValuesToFill();

  payment_method_controller().OnBnplTosAccepted();
}

TEST_F(TouchToFillPaymentMethodControllerImplTest, SetVisibleHidesSheet) {
  EXPECT_CALL(*mock_view_, SetVisible(false));

  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowPaymentMethods(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(), suggestions_);
  OnAfterAskForValuesToFill();

  payment_method_controller().SetVisible(false);
}

TEST_F(TouchToFillPaymentMethodControllerImplTest, SetVisibleShowsSheet) {
  EXPECT_CALL(*mock_view_, SetVisible(true));

  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowPaymentMethods(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(), suggestions_);
  OnAfterAskForValuesToFill();

  payment_method_controller().SetVisible(true);
}

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       HideHelperTriggersCancelCallbackWhenSheetIsVisible) {
  ForwardDelegateBnplCallbacks();
  EXPECT_CALL(*mock_view_, ShowProgressScreen(&payment_method_controller()))
      .WillOnce(Return(true));
  EXPECT_CALL(*mock_view_, Hide()).WillOnce([this] {
    payment_method_controller().OnDismissed(/*dismissed_by_user=*/false,
                                            /*should_reshow=*/false);
  });

  base::MockOnceClosure cancel_callback;
  EXPECT_CALL(cancel_callback, Run());

  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowPaymentMethods(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(), suggestions_);
  payment_method_controller().ShowProgressScreen(/*view=*/nullptr,
                                                 cancel_callback.Get());
  OnAfterAskForValuesToFill();

  EXPECT_CALL(ttf_delegate(), IsShowingTouchToFill).WillOnce(Return(true));
  // Simulate backgrounding Chrome while the TouchToFill sheet is visible.
  web_contents()->WasHidden();
}

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       HideHelperDoesNotCancelOrHideWhenHiddenViaSetVisibleFalse) {
  ForwardDelegateBnplCallbacks();
  MockTouchToFillPaymentMethodViewImpl* raw_view = mock_view_.get();
  EXPECT_CALL(*raw_view, ShowProgressScreen(&payment_method_controller()))
      .WillOnce(Return(true));
  EXPECT_CALL(*raw_view, SetVisible(false));
  EXPECT_CALL(*raw_view, Hide()).Times(0);

  base::MockOnceClosure cancel_callback;
  EXPECT_CALL(cancel_callback, Run()).Times(0);

  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowPaymentMethods(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(), suggestions_);
  payment_method_controller().ShowProgressScreen(/*view=*/nullptr,
                                                 cancel_callback.Get());
  OnAfterAskForValuesToFill();

  // Hide the sheet temporarily (e.g. while an Ephemeral Tab is open) and then
  // background Chrome (e.g. switching to a 2FA app).
  payment_method_controller().SetVisible(false);
  web_contents()->WasHidden();

  // Verify Hide() and cancel_callback were not invoked during WasHidden(),
  // before TearDown() destroys WebContents (which is allowed to call Hide()).
  Mock::VerifyAndClearExpectations(raw_view);
  Mock::VerifyAndClearExpectations(&cancel_callback);
}

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       ShowProgressScreenAfterSetVisibleFalseReenablesHideHelper) {
  ForwardDelegateBnplCallbacks();
  EXPECT_CALL(*mock_view_, ShowProgressScreen(&payment_method_controller()))
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*mock_view_, SetVisible(false));
  EXPECT_CALL(*mock_view_, Hide()).WillOnce([this] {
    payment_method_controller().OnDismissed(/*dismissed_by_user=*/false,
                                            /*should_reshow=*/false);
  });

  base::MockOnceClosure cancel_callback;
  EXPECT_CALL(cancel_callback, Run());

  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowPaymentMethods(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(), suggestions_);
  payment_method_controller().ShowProgressScreen(/*view=*/nullptr,
                                                 base::DoNothing());
  OnAfterAskForValuesToFill();

  // Hide via SetVisible(false) for Ephemeral Tab, then re-show progress screen
  // after Ephemeral Tab finishes.
  payment_method_controller().SetVisible(false);
  payment_method_controller().ShowProgressScreen(/*view=*/nullptr,
                                                 cancel_callback.Get());

  EXPECT_CALL(ttf_delegate(), IsShowingTouchToFill).WillOnce(Return(true));
  // Now that the sheet is visible again, backgrounding Chrome should hide and
  // cancel the flow.
  web_contents()->WasHidden();
}

TEST_F(TouchToFillPaymentMethodControllerImplTest,
       CloseProgressScreenClearsCancelCallbackAndHidesSheet) {
  ForwardDelegateBnplCallbacks();
  EXPECT_CALL(*mock_view_, ShowProgressScreen(&payment_method_controller()))
      .WillOnce(Return(true));
  EXPECT_CALL(*mock_view_, Hide()).WillOnce([this] {
    payment_method_controller().OnDismissed(/*dismissed_by_user=*/false,
                                            /*should_reshow=*/false);
  });

  base::MockOnceClosure cancel_callback;
  EXPECT_CALL(cancel_callback, Run()).Times(0);

  OnBeforeAskForValuesToFill();
  payment_method_controller().ShowPaymentMethods(
      std::move(mock_view_), ttf_delegate().GetWeakPointer(), suggestions_);
  payment_method_controller().ShowProgressScreen(/*view=*/nullptr,
                                                 cancel_callback.Get());
  OnAfterAskForValuesToFill();

  EXPECT_CALL(ttf_delegate(), IsShowingTouchToFill).WillOnce(Return(true));
  payment_method_controller().CloseProgressScreen();
}

}  // namespace
}  // namespace autofill
