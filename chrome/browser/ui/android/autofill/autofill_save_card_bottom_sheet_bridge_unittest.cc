// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/autofill/autofill_save_card_bottom_sheet_bridge.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/strcat.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "chrome/browser/ui/android/autofill/autofill_save_card_delegate_android.h"
#include "chrome/browser/ui/android/tab_model/tab_model_list.h"
#include "chrome/browser/ui/android/tab_model/tab_model_test_helper.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/autofill/core/browser/metrics/payments/credit_card_save_metrics.h"
#include "components/autofill/core/browser/payments/autofill_save_card_ui_info.h"
#include "components/autofill/core/browser/payments/legal_message_line.h"
#include "components/autofill/core/browser/payments/payments_autofill_client.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/browser_ui/device_lock/android/test_device_lock_bridge.h"
#include "components/grit/components_scaled_resources.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "content/public/browser/web_contents.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/android/window_android.h"

namespace autofill {

using CardSaveType = payments::PaymentsAutofillClient::CardSaveType;
using SaveCreditCardOptions =
    payments::PaymentsAutofillClient::SaveCreditCardOptions;
using SaveCardOfferUserDecision =
    payments::PaymentsAutofillClient::SaveCardOfferUserDecision;

class AutofillSaveCardBottomSheetBridgeTest
    : public ChromeRenderViewHostTestHarness,
      public ::testing::WithParamInterface</*is_upload_save*/ bool> {
 protected:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    window_ = ui::WindowAndroid::CreateForTesting();
    window_->get()->AddChild(web_contents()->GetNativeView());
    tab_model_ = std::make_unique<TestTabModel>(profile());
    autofill_save_card_bottom_sheet_bridge_ =
        std::make_unique<AutofillSaveCardBottomSheetBridge>(
            window_.get()->get(), tab_model_.get());
  }

  void TearDown() override {
    // A delegate still held by the bridge points at `web_contents()`, which
    // the harness destroys below.
    autofill_save_card_bottom_sheet_bridge_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  static SaveCreditCardOptions DefaultOptions() {
    return SaveCreditCardOptions().with_show_prompt(true).with_card_save_type(
        CardSaveType::kCardSaveOnly);
  }

  // Creates a delegate with `options` that runs `on_decision` once its prompt
  // is resolved.
  std::unique_ptr<AutofillSaveCardDelegateAndroid> CreateDelegate(
      SaveCreditCardOptions options = DefaultOptions(),
      base::OnceCallback<void(SaveCardOfferUserDecision)> on_decision =
          base::DoNothing()) {
    if (IsUploadSave()) {
      payments::PaymentsAutofillClient::UploadSaveCardPromptCallback callback =
          base::BindOnce(
              [](base::OnceCallback<void(SaveCardOfferUserDecision)>
                     on_decision,
                 SaveCardOfferUserDecision decision,
                 const payments::PaymentsAutofillClient::
                     UserProvidedCardDetails& /*user_provided_card_details*/) {
                std::move(on_decision).Run(decision);
              },
              std::move(on_decision));
      return std::make_unique<AutofillSaveCardDelegateAndroid>(
          std::move(callback), options, web_contents());
    }
    payments::PaymentsAutofillClient::LocalSaveCardPromptCallback callback =
        std::move(on_decision);
    return std::make_unique<AutofillSaveCardDelegateAndroid>(
        std::move(callback), options, web_contents());
  }

  // Creates a delegate whose decision is recorded in `*result`.
  std::unique_ptr<AutofillSaveCardDelegateAndroid> CreateDelegate(
      std::optional<SaveCardOfferUserDecision>* result) {
    return CreateDelegate(DefaultOptions(),
                          base::BindLambdaForTesting(
                              [result](SaveCardOfferUserDecision decision) {
                                *result = decision;
                              }));
  }

  // Replaces the device lock bridge of `delegate` with a test double and
  // returns it. The returned reference is owned by `delegate`.
  TestDeviceLockBridge& InjectTestDeviceLockBridge(
      AutofillSaveCardDelegateAndroid& delegate) {
    auto device_lock_bridge = std::make_unique<TestDeviceLockBridge>();
    TestDeviceLockBridge& device_lock_bridge_ref = *device_lock_bridge;
    delegate.SetDeviceLockBridgeForTesting(std::move(device_lock_bridge));
    return device_lock_bridge_ref;
  }

  AutofillSaveCardUiInfo CreateUiInfo() {
    if (IsUploadSave()) {
      return AutofillSaveCardUiInfo::CreateForUploadSave(
          DefaultOptions(), test::GetCreditCard(), LegalMessageLines(),
          AccountInfo());
    }
    return AutofillSaveCardUiInfo::CreateForLocalSave(DefaultOptions(),
                                                      test::GetCreditCard());
  }

  AutofillSaveCardBottomSheetBridge& bridge() {
    return *autofill_save_card_bottom_sheet_bridge_;
  }

  std::string GetBaseHistogramName() {
    return base::StrCat({"Autofill.SaveCreditCardPromptOffer.Android",
                         IsUploadSave() ? ".Server" : ".Local"});
  }

  bool IsUploadSave() { return GetParam(); }

  std::unique_ptr<AutofillSaveCardBottomSheetBridge>
      autofill_save_card_bottom_sheet_bridge_;

 private:
  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window_;
  std::unique_ptr<TestTabModel> tab_model_;
};

INSTANTIATE_TEST_SUITE_P(,
                         AutofillSaveCardBottomSheetBridgeTest,
                         testing::Bool());

TEST_P(AutofillSaveCardBottomSheetBridgeTest, LogsPromptShown) {
  base::HistogramTester histogram_tester;
  autofill_save_card_bottom_sheet_bridge_->SetSaveCardDelegateForTesting(
      CreateDelegate(
          SaveCreditCardOptions().with_show_prompt(true).with_card_save_type(
              CardSaveType::kCardSaveOnly)));
  autofill_save_card_bottom_sheet_bridge_->OnUiShown();
  histogram_tester.ExpectUniqueSample(
      GetBaseHistogramName(), autofill_metrics::SaveCardPromptOffer::kShown, 1);
}

TEST_P(AutofillSaveCardBottomSheetBridgeTest,
       LogsPromptShown_WhenRequestingCardHolderName) {
  base::HistogramTester histogram_tester;
  autofill_save_card_bottom_sheet_bridge_->SetSaveCardDelegateForTesting(
      CreateDelegate(SaveCreditCardOptions()
                         .with_should_request_name_from_user(true)
                         .with_show_prompt(true)
                         .with_card_save_type(CardSaveType::kCardSaveOnly)));
  autofill_save_card_bottom_sheet_bridge_->OnUiShown();
  histogram_tester.ExpectUniqueSample(
      GetBaseHistogramName(), autofill_metrics::SaveCardPromptOffer::kShown, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({GetBaseHistogramName(), ".RequestingCardholderName"}),
      autofill_metrics::SaveCardPromptOffer::kShown, 1);
}

TEST_P(AutofillSaveCardBottomSheetBridgeTest,
       LogsPromptShown_WhenRequestingExpirationDate) {
  base::HistogramTester histogram_tester;
  autofill_save_card_bottom_sheet_bridge_->SetSaveCardDelegateForTesting(
      CreateDelegate(SaveCreditCardOptions()
                         .with_should_request_expiration_date_from_user(true)
                         .with_show_prompt(true)
                         .with_card_save_type(CardSaveType::kCardSaveOnly)));
  autofill_save_card_bottom_sheet_bridge_->OnUiShown();
  histogram_tester.ExpectUniqueSample(
      GetBaseHistogramName(), autofill_metrics::SaveCardPromptOffer::kShown, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({GetBaseHistogramName(), ".RequestingExpirationDate"}),
      autofill_metrics::SaveCardPromptOffer::kShown, 1);
}

TEST_P(AutofillSaveCardBottomSheetBridgeTest,
       LogsPromptShown_WhenSavingWithCvc) {
  base::HistogramTester histogram_tester;
  autofill_save_card_bottom_sheet_bridge_->SetSaveCardDelegateForTesting(
      CreateDelegate(
          SaveCreditCardOptions().with_show_prompt(true).with_card_save_type(
              CardSaveType::kCardSaveWithCvc)));
  autofill_save_card_bottom_sheet_bridge_->OnUiShown();
  histogram_tester.ExpectUniqueSample(
      GetBaseHistogramName(), autofill_metrics::SaveCardPromptOffer::kShown, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({GetBaseHistogramName(), ".SavingWithCvc"}),
      autofill_metrics::SaveCardPromptOffer::kShown, 1);
}

TEST_P(AutofillSaveCardBottomSheetBridgeTest,
       LogsPromptShown_WithMultipleLegalLines) {
  if (!IsUploadSave()) {
    GTEST_SKIP() << "Not applicable for local save, as legal lines are "
                    "present only in server save scenarios";
  }

  base::HistogramTester histogram_tester;
  autofill_save_card_bottom_sheet_bridge_->SetSaveCardDelegateForTesting(
      CreateDelegate(SaveCreditCardOptions()
                         .with_has_multiple_legal_lines(true)
                         .with_show_prompt(true)
                         .with_card_save_type(CardSaveType::kCardSaveOnly)));
  autofill_save_card_bottom_sheet_bridge_->OnUiShown();
  histogram_tester.ExpectUniqueSample(
      GetBaseHistogramName(), autofill_metrics::SaveCardPromptOffer::kShown, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({GetBaseHistogramName(), ".WithMultipleLegalLines"}),
      autofill_metrics::SaveCardPromptOffer::kShown, 1);
}

TEST_P(AutofillSaveCardBottomSheetBridgeTest,
       LogsPromptShown_ForCardWithSameLastFourButDifferentExpiration) {
  if (!IsUploadSave()) {
    GTEST_SKIP() << "Not applicable for local save, as the condition (same "
                    "last four digits, different expiration date) is only "
                    "possible for server save scenarios.";
  }

  base::HistogramTester histogram_tester;
  autofill_save_card_bottom_sheet_bridge_->SetSaveCardDelegateForTesting(
      CreateDelegate(
          SaveCreditCardOptions()
              .with_same_last_four_as_server_card_but_different_expiration_date(
                  true)
              .with_show_prompt(true)
              .with_card_save_type(CardSaveType::kCardSaveOnly)));
  autofill_save_card_bottom_sheet_bridge_->OnUiShown();
  histogram_tester.ExpectUniqueSample(
      GetBaseHistogramName(), autofill_metrics::SaveCardPromptOffer::kShown, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat(
          {GetBaseHistogramName(), ".WithSameLastFourButDifferentExpiration"}),
      autofill_metrics::SaveCardPromptOffer::kShown, 1);
}

TEST_P(AutofillSaveCardBottomSheetBridgeTest,
       LogsPromptShown_ForAllRelevantSubHistograms) {
  if (!IsUploadSave()) {
    GTEST_SKIP() << "Not applicable for local save, as legal lines are "
                    "present only in server save scenarios.";
  }

  base::HistogramTester histogram_tester;
  autofill_save_card_bottom_sheet_bridge_->SetSaveCardDelegateForTesting(
      CreateDelegate(SaveCreditCardOptions()
                         .with_should_request_name_from_user(true)
                         .with_has_multiple_legal_lines(true)
                         .with_show_prompt(true)
                         .with_card_save_type(CardSaveType::kCardSaveOnly)));
  autofill_save_card_bottom_sheet_bridge_->OnUiShown();
  histogram_tester.ExpectUniqueSample(
      GetBaseHistogramName(), autofill_metrics::SaveCardPromptOffer::kShown, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({GetBaseHistogramName(), ".RequestingCardholderName"}),
      autofill_metrics::SaveCardPromptOffer::kShown, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({GetBaseHistogramName(), ".WithMultipleLegalLines"}),
      autofill_metrics::SaveCardPromptOffer::kShown, 1);
}

// Regression test for crbug.com/595039169: a second save card request that
// arrives while a first prompt is still pending must not replace the pending
// delegate. Otherwise the sheet showing the first card would run the callbacks
// of the second request.
TEST_P(AutofillSaveCardBottomSheetBridgeTest,
       RequestShowContent_WhilePending_DropsNewRequest) {
  std::optional<SaveCardOfferUserDecision> first_result;
  std::optional<SaveCardOfferUserDecision> second_result;
  std::unique_ptr<AutofillSaveCardDelegateAndroid> first_delegate =
      CreateDelegate(&first_result);
  // Owned by `first_delegate`, which the bridge keeps alive until the first
  // prompt is resolved below.
  TestDeviceLockBridge& first_device_lock_bridge =
      InjectTestDeviceLockBridge(*first_delegate);
  bridge().SetSaveCardDelegateForTesting(std::move(first_delegate));

  bridge().RequestShowContent(CreateUiInfo(), CreateDelegate(&second_result));

  // The second request is dropped without running its callback: the user
  // never saw a prompt for it, so it must not count as ignored (strike).
  EXPECT_FALSE(second_result.has_value());
  EXPECT_FALSE(first_result.has_value());

  // Accepting the sheet still runs the delegate of the first (displayed) card.
  bridge().OnUiAccepted();
  first_device_lock_bridge.SimulateFinishedCheckingDeviceLockRequirements(
      /*are_device_lock_requirements_met=*/true);
  EXPECT_EQ(first_result, SaveCardOfferUserDecision::kAccepted);
  EXPECT_FALSE(second_result.has_value());
}

TEST_P(AutofillSaveCardBottomSheetBridgeTest,
       RequestShowContent_WhilePending_FirstPromptCanStillBeCanceled) {
  std::optional<SaveCardOfferUserDecision> first_result;
  std::optional<SaveCardOfferUserDecision> second_result;
  bridge().SetSaveCardDelegateForTesting(CreateDelegate(&first_result));

  bridge().RequestShowContent(CreateUiInfo(), CreateDelegate(&second_result));
  bridge().OnUiCanceled();

  EXPECT_EQ(first_result, SaveCardOfferUserDecision::kDeclined);
  EXPECT_FALSE(second_result.has_value());
}

// The delegate stays pending while the device lock UI runs after the user
// accepted. A request arriving in that window must be dropped as well.
TEST_P(AutofillSaveCardBottomSheetBridgeTest,
       RequestShowContent_WhileGatheringConsent_DropsNewRequest) {
  std::optional<SaveCardOfferUserDecision> first_result;
  std::optional<SaveCardOfferUserDecision> second_result;
  std::unique_ptr<AutofillSaveCardDelegateAndroid> first_delegate =
      CreateDelegate(&first_result);
  TestDeviceLockBridge& first_device_lock_bridge =
      InjectTestDeviceLockBridge(*first_delegate);
  bridge().SetSaveCardDelegateForTesting(std::move(first_delegate));

  bridge().OnUiAccepted();
  bridge().RequestShowContent(CreateUiInfo(), CreateDelegate(&second_result));
  EXPECT_FALSE(first_result.has_value());
  EXPECT_FALSE(second_result.has_value());

  first_device_lock_bridge.SimulateFinishedCheckingDeviceLockRequirements(
      /*are_device_lock_requirements_met=*/true);
  EXPECT_EQ(first_result, SaveCardOfferUserDecision::kAccepted);
  EXPECT_FALSE(second_result.has_value());
}

// The test window has no BottomSheetController attached, so the Java bridge
// cannot create a sheet and reports that back. Native must then drop the
// delegate (without running its callback) instead of keeping it pending,
// which would block all later prompts.
TEST_P(AutofillSaveCardBottomSheetBridgeTest,
       RequestShowContent_JavaCannotShowSheet_DropsDelegate) {
  std::optional<SaveCardOfferUserDecision> result;
  bridge().RequestShowContent(CreateUiInfo(), CreateDelegate(&result));
  EXPECT_FALSE(result.has_value());

  // Had the delegate been kept, this would run its callback with kDeclined.
  bridge().OnUiCanceled();
  EXPECT_FALSE(result.has_value());
}

// Hide() dismisses the current prompt without a user decision; the pending
// delegate must not survive it.
TEST_P(AutofillSaveCardBottomSheetBridgeTest, Hide_DropsPendingDelegate) {
  std::optional<SaveCardOfferUserDecision> result;
  bridge().SetSaveCardDelegateForTesting(CreateDelegate(&result));

  bridge().Hide();
  EXPECT_FALSE(result.has_value());

  bridge().OnUiCanceled();
  EXPECT_FALSE(result.has_value());
}

// The save callback runs inside
// AutofillSaveCardDelegate::OnFinishedGatheringConsent() and may re-enter the
// bridge, e.g. CreditCardUploadCompleted() -> Hide(), which destroys the very
// delegate that is running the callback. The delegate must not touch its
// members afterwards (ASan bots catch a regression here).
TEST_P(AutofillSaveCardBottomSheetBridgeTest,
       OnUiAccepted_SaveCallbackHidesBridge_DoesNotUseDestroyedDelegate) {
  bool callback_run = false;
  std::unique_ptr<AutofillSaveCardDelegateAndroid> delegate = CreateDelegate(
      DefaultOptions(),
      base::BindLambdaForTesting([&](SaveCardOfferUserDecision decision) {
        EXPECT_EQ(decision, SaveCardOfferUserDecision::kAccepted);
        callback_run = true;
        bridge().Hide();
      }));
  TestDeviceLockBridge& device_lock_bridge =
      InjectTestDeviceLockBridge(*delegate);
  bridge().SetSaveCardDelegateForTesting(std::move(delegate));

  bridge().OnUiAccepted();
  device_lock_bridge.SimulateFinishedCheckingDeviceLockRequirements(
      /*are_device_lock_requirements_met=*/true);
  EXPECT_TRUE(callback_run);

  // The delegate is gone; a late UI event must be a no-op.
  bridge().OnUiCanceled();
}

}  // namespace autofill
