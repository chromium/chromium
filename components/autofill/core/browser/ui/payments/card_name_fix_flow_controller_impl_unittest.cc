// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/ui/payments/card_name_fix_flow_controller_impl.h"

#include <stddef.h>

#include <memory>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "components/autofill/core/browser/metrics/autofill_metrics.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/browser/ui/payments/card_name_fix_flow_view.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace autofill {
namespace {

class TestCardNameFixFlowView : public CardNameFixFlowView {
 public:
  explicit TestCardNameFixFlowView(base::OnceClosure on_controller_gone = {})
      : on_controller_gone_(std::move(on_controller_gone)) {}

  // CardNameFixFlowView:
  void Show() override {}
  void ControllerGone() override {
    if (on_controller_gone_) {
      std::move(on_controller_gone_).Run();
    }
  }

 private:
  base::OnceClosure on_controller_gone_;
};

class CardNameFixFlowControllerImplGenericTest {
 public:
  CardNameFixFlowControllerImplGenericTest() = default;

  CardNameFixFlowControllerImplGenericTest(
      const CardNameFixFlowControllerImplGenericTest&) = delete;
  CardNameFixFlowControllerImplGenericTest& operator=(
      const CardNameFixFlowControllerImplGenericTest&) = delete;

  void ShowPromptWithInferredName() {
    inferred_name_ = u"John Doe";
    ShowPrompt();
  }

  void ShowPromptWithoutInferredName() {
    inferred_name_ = u"";
    ShowPrompt();
  }

  void AcceptWithInferredName() { controller_->OnNameAccepted(inferred_name_); }

  void AcceptWithEditedName() { controller_->OnNameAccepted(u"Edited Name"); }

  void OnDialogClosed() { controller_->OnConfirmNameDialogClosed(); }

 protected:
  void ExpectClosedWithoutInteractionCount(
      const base::HistogramTester& histogram_tester,
      int expected_count,
      const base::Location& location = FROM_HERE) const {
    histogram_tester.ExpectBucketCount(
        "Autofill.CardholderNameFixFlowPrompt.Events",
        AutofillMetrics::
            CARDHOLDER_NAME_FIX_FLOW_PROMPT_CLOSED_WITHOUT_INTERACTION,
        expected_count, location);
  }

  std::unique_ptr<TestCardNameFixFlowView> test_card_name_fix_flow_view_;
  std::unique_ptr<CardNameFixFlowControllerImpl> controller_;
  std::u16string inferred_name_;
  std::u16string accepted_name_;
  base::WeakPtrFactory<CardNameFixFlowControllerImplGenericTest>
      weak_ptr_factory_{this};

 private:
  void OnNameAccepted(const std::u16string& name) { accepted_name_ = name; }

  void ShowPrompt() {
    auto new_view = std::make_unique<TestCardNameFixFlowView>();
    controller_->Show(
        new_view.get(), inferred_name_,
        base::BindOnce(
            &CardNameFixFlowControllerImplGenericTest::OnNameAccepted,
            weak_ptr_factory_.GetWeakPtr()));
    test_card_name_fix_flow_view_ = std::move(new_view);
  }
};

class CardNameFixFlowControllerImplTest
    : public CardNameFixFlowControllerImplGenericTest,
      public testing::Test {
 public:
  CardNameFixFlowControllerImplTest() = default;

  CardNameFixFlowControllerImplTest(const CardNameFixFlowControllerImplTest&) =
      delete;
  CardNameFixFlowControllerImplTest& operator=(
      const CardNameFixFlowControllerImplTest&) = delete;

  ~CardNameFixFlowControllerImplTest() override {}

  void SetUp() override {
    controller_ = std::make_unique<CardNameFixFlowControllerImpl>();
  }
};

TEST_F(CardNameFixFlowControllerImplTest, LogShown) {
  base::HistogramTester histogram_tester;
  ShowPromptWithInferredName();

  histogram_tester.ExpectUniqueSample(
      "Autofill.CardholderNameFixFlowPrompt.Events",
      AutofillMetrics::CARDHOLDER_NAME_FIX_FLOW_PROMPT_SHOWN, 1);
}

TEST_F(CardNameFixFlowControllerImplTest, LogAccepted) {
  base::HistogramTester histogram_tester;
  ShowPromptWithInferredName();
  AcceptWithInferredName();

  histogram_tester.ExpectBucketCount(
      "Autofill.CardholderNameFixFlowPrompt.Events",
      AutofillMetrics::CARDHOLDER_NAME_FIX_FLOW_PROMPT_ACCEPTED, 1);
}

TEST_F(CardNameFixFlowControllerImplTest, LogUserAcceptedInferredName) {
  base::HistogramTester histogram_tester;
  ShowPromptWithInferredName();
  AcceptWithInferredName();

  histogram_tester.ExpectBucketCount("Autofill.SaveCardCardholderNameWasEdited",
                                     false, 1);
}

TEST_F(CardNameFixFlowControllerImplTest, LogUserAcceptedEditedName) {
  base::HistogramTester histogram_tester;
  ShowPromptWithInferredName();
  AcceptWithEditedName();

  histogram_tester.ExpectBucketCount("Autofill.SaveCardCardholderNameWasEdited",
                                     true, 1);
}

TEST_F(CardNameFixFlowControllerImplTest, LogIgnored) {
  base::HistogramTester histogram_tester;
  ShowPromptWithInferredName();
  ShowPromptWithInferredName();

  histogram_tester.ExpectBucketCount(
      "Autofill.CardholderNameFixFlowPrompt.Events",
      AutofillMetrics::
          CARDHOLDER_NAME_FIX_FLOW_PROMPT_CLOSED_WITHOUT_INTERACTION,
      1);

  OnDialogClosed();

  histogram_tester.ExpectBucketCount(
      "Autofill.CardholderNameFixFlowPrompt.Events",
      AutofillMetrics::
          CARDHOLDER_NAME_FIX_FLOW_PROMPT_CLOSED_WITHOUT_INTERACTION,
      2);
}

TEST_F(CardNameFixFlowControllerImplTest, LogDismissed) {
  base::HistogramTester histogram_tester;
  controller_->OnDismissed();

  histogram_tester.ExpectBucketCount(
      "Autofill.CardholderNameFixFlowPrompt.Events",
      AutofillMetrics::CARDHOLDER_NAME_FIX_FLOW_PROMPT_DISMISSED, 1);
}

TEST_F(CardNameFixFlowControllerImplTest, DestroyControllerNotifiesActiveView) {
  base::HistogramTester histogram_tester;
  std::unique_ptr<TestCardNameFixFlowView> view;
  auto controller = std::make_unique<CardNameFixFlowControllerImpl>();
  view =
      std::make_unique<TestCardNameFixFlowView>(base::BindLambdaForTesting([&] {
        ExpectClosedWithoutInteractionCount(histogram_tester, 1);
        view.reset();
      }));
  controller->Show(view.get(), u"John Doe", base::DoNothing());

  controller.reset();
  EXPECT_EQ(view, nullptr);
  ExpectClosedWithoutInteractionCount(histogram_tester, 1);
}

TEST_F(CardNameFixFlowControllerImplTest, ShowReplacesExistingView) {
  base::HistogramTester histogram_tester;
  std::unique_ptr<TestCardNameFixFlowView> first_view;
  std::unique_ptr<TestCardNameFixFlowView> second_view;
  auto controller = std::make_unique<CardNameFixFlowControllerImpl>();
  first_view =
      std::make_unique<TestCardNameFixFlowView>(base::BindLambdaForTesting([&] {
        ExpectClosedWithoutInteractionCount(histogram_tester, 1);
        EXPECT_EQ(controller->GetInferredCardholderName(), u"John Doe");
        first_view.reset();
      }));
  controller->Show(first_view.get(), u"John Doe", base::DoNothing());

  second_view =
      std::make_unique<TestCardNameFixFlowView>(base::BindLambdaForTesting([&] {
        ExpectClosedWithoutInteractionCount(histogram_tester, 2);
        second_view.reset();
      }));
  controller->Show(second_view.get(), u"Jane Doe", base::DoNothing());

  ASSERT_EQ(first_view, nullptr);
  EXPECT_NE(second_view, nullptr);
  EXPECT_EQ(controller->GetInferredCardholderName(), u"Jane Doe");
  ExpectClosedWithoutInteractionCount(histogram_tester, 1);

  controller.reset();
  EXPECT_EQ(second_view, nullptr);
  ExpectClosedWithoutInteractionCount(histogram_tester, 2);
}

TEST_F(CardNameFixFlowControllerImplTest,
       OnConfirmNameDialogClosedDoesNotNotifyView) {
  base::HistogramTester histogram_tester;
  bool controller_gone_called = false;
  auto view = std::make_unique<TestCardNameFixFlowView>(
      base::BindLambdaForTesting([&] { controller_gone_called = true; }));
  auto controller = std::make_unique<CardNameFixFlowControllerImpl>();
  controller->Show(view.get(), u"John Doe", base::DoNothing());

  controller->OnConfirmNameDialogClosed();
  EXPECT_FALSE(controller_gone_called);
  ExpectClosedWithoutInteractionCount(histogram_tester, 1);

  controller.reset();
  EXPECT_FALSE(controller_gone_called);
  ExpectClosedWithoutInteractionCount(histogram_tester, 1);
}

TEST_F(CardNameFixFlowControllerImplTest,
       ShowReplacesDismissedViewNotifiesWithoutLoggingIgnored) {
  base::HistogramTester histogram_tester;
  std::unique_ptr<TestCardNameFixFlowView> first_view;
  std::unique_ptr<TestCardNameFixFlowView> second_view;
  auto controller = std::make_unique<CardNameFixFlowControllerImpl>();
  first_view = std::make_unique<TestCardNameFixFlowView>(
      base::BindLambdaForTesting([&] { first_view.reset(); }));
  controller->Show(first_view.get(), u"John Doe", base::DoNothing());
  controller->OnDismissed();

  second_view = std::make_unique<TestCardNameFixFlowView>(
      base::BindLambdaForTesting([&] { second_view.reset(); }));
  controller->Show(second_view.get(), u"Jane Doe", base::DoNothing());

  EXPECT_EQ(first_view, nullptr);
  EXPECT_NE(second_view, nullptr);
  ExpectClosedWithoutInteractionCount(histogram_tester, 0);

  controller.reset();
  EXPECT_EQ(second_view, nullptr);
  ExpectClosedWithoutInteractionCount(histogram_tester, 1);
}

}  // namespace
}  // namespace autofill
