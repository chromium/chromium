// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/ui/payments/card_expiration_date_fix_flow_controller_impl.h"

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
#include "components/autofill/core/browser/data_model/payments/credit_card.h"
#include "components/autofill/core/browser/metrics/autofill_metrics.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/browser/ui/payments/card_expiration_date_fix_flow_view.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace autofill {
namespace {

class TestCardExpirationDateFixFlowView : public CardExpirationDateFixFlowView {
 public:
  explicit TestCardExpirationDateFixFlowView(
      base::OnceClosure on_controller_gone = {})
      : on_controller_gone_(std::move(on_controller_gone)) {}

  // CardExpirationDateFixFlowView:
  void Show() override {}
  void ControllerGone() override {
    if (on_controller_gone_) {
      std::move(on_controller_gone_).Run();
    }
  }

 private:
  base::OnceClosure on_controller_gone_;
};

class CardExpirationDateFixFlowControllerImplGenericTest {
 public:
  CardExpirationDateFixFlowControllerImplGenericTest() = default;

  CardExpirationDateFixFlowControllerImplGenericTest(
      const CardExpirationDateFixFlowControllerImplGenericTest&) = delete;
  CardExpirationDateFixFlowControllerImplGenericTest& operator=(
      const CardExpirationDateFixFlowControllerImplGenericTest&) = delete;

  void ShowPrompt(CreditCard credit_card = CreditCard()) {
    auto new_view = std::make_unique<TestCardExpirationDateFixFlowView>();
    controller_->Show(
        new_view.get(), credit_card,
        base::BindOnce(
            &CardExpirationDateFixFlowControllerImplGenericTest::OnAccepted,
            weak_ptr_factory_.GetWeakPtr()));
    test_card_expiration_date_fix_flow_view_ = std::move(new_view);
  }

  void OnDialogClosed() { controller_->OnDialogClosed(); }

 protected:
  void ExpectClosedWithoutInteractionCount(
      const base::HistogramTester& histogram_tester,
      int expected_count,
      const base::Location& location = FROM_HERE) const {
    histogram_tester.ExpectBucketCount(
        "Autofill.ExpirationDateFixFlowPrompt.Events",
        AutofillMetrics::ExpirationDateFixFlowPromptEvent::
            EXPIRATION_DATE_FIX_FLOW_PROMPT_CLOSED_WITHOUT_INTERACTION,
        expected_count, location);
  }

  std::unique_ptr<TestCardExpirationDateFixFlowView>
      test_card_expiration_date_fix_flow_view_;
  std::unique_ptr<CardExpirationDateFixFlowControllerImpl> controller_;
  std::u16string accepted_month_;
  std::u16string accepted_year_;
  base::WeakPtrFactory<CardExpirationDateFixFlowControllerImplGenericTest>
      weak_ptr_factory_{this};

 private:
  void OnAccepted(const std::u16string& month, const std::u16string& year) {
    accepted_month_ = month;
    accepted_year_ = year;
  }
};

class CardExpirationDateFixFlowControllerImplTest
    : public CardExpirationDateFixFlowControllerImplGenericTest,
      public testing::Test {
 public:
  CardExpirationDateFixFlowControllerImplTest() = default;

  CardExpirationDateFixFlowControllerImplTest(
      const CardExpirationDateFixFlowControllerImplTest&) = delete;
  CardExpirationDateFixFlowControllerImplTest& operator=(
      const CardExpirationDateFixFlowControllerImplTest&) = delete;

  ~CardExpirationDateFixFlowControllerImplTest() override {}

  void SetUp() override {
    controller_ = std::make_unique<CardExpirationDateFixFlowControllerImpl>();
  }
};

TEST_F(CardExpirationDateFixFlowControllerImplTest, LogShown) {
  base::HistogramTester histogram_tester;
  ShowPrompt();

  histogram_tester.ExpectBucketCount(
      "Autofill.ExpirationDateFixFlowPromptShown", true, 1);
}

TEST_F(CardExpirationDateFixFlowControllerImplTest, LogAccepted) {
  base::HistogramTester histogram_tester;
  ShowPrompt();
  controller_->OnAccepted(u"11", u"30");

  ASSERT_EQ(accepted_month_, u"11");
  ASSERT_EQ(accepted_year_, u"30");
  histogram_tester.ExpectBucketCount(
      "Autofill.ExpirationDateFixFlowPrompt.Events",
      AutofillMetrics::ExpirationDateFixFlowPromptEvent::
          EXPIRATION_DATE_FIX_FLOW_PROMPT_ACCEPTED,
      1);
}

TEST_F(CardExpirationDateFixFlowControllerImplTest, LogDismissed) {
  base::HistogramTester histogram_tester;
  ShowPrompt();
  controller_->OnDismissed();

  histogram_tester.ExpectBucketCount(
      "Autofill.ExpirationDateFixFlowPrompt.Events",
      AutofillMetrics::ExpirationDateFixFlowPromptEvent::
          EXPIRATION_DATE_FIX_FLOW_PROMPT_DISMISSED,
      1);
}

TEST_F(CardExpirationDateFixFlowControllerImplTest, LogIgnored) {
  base::HistogramTester histogram_tester;
  ShowPrompt();
  ShowPrompt();

  histogram_tester.ExpectBucketCount(
      "Autofill.ExpirationDateFixFlowPrompt.Events",
      AutofillMetrics::ExpirationDateFixFlowPromptEvent::
          EXPIRATION_DATE_FIX_FLOW_PROMPT_CLOSED_WITHOUT_INTERACTION,
      1);
  OnDialogClosed();
  histogram_tester.ExpectBucketCount(
      "Autofill.ExpirationDateFixFlowPrompt.Events",
      AutofillMetrics::ExpirationDateFixFlowPromptEvent::
          EXPIRATION_DATE_FIX_FLOW_PROMPT_CLOSED_WITHOUT_INTERACTION,
      2);
}

TEST_F(CardExpirationDateFixFlowControllerImplTest, CardIdentifierString) {
  CreditCard card = test::GetCreditCard();
  card.SetNickname(u"nickname");
  ShowPrompt(card);

  EXPECT_EQ(controller_->GetCardLabel(),
            card.NicknameAndLastFourDigitsForTesting());
}

TEST_F(CardExpirationDateFixFlowControllerImplTest,
       DestroyControllerNotifiesActiveView) {
  base::HistogramTester histogram_tester;
  std::unique_ptr<TestCardExpirationDateFixFlowView> view;
  auto controller = std::make_unique<CardExpirationDateFixFlowControllerImpl>();
  view = std::make_unique<TestCardExpirationDateFixFlowView>(
      base::BindLambdaForTesting([&] {
        ExpectClosedWithoutInteractionCount(histogram_tester, 1);
        view.reset();
      }));
  controller->Show(view.get(), CreditCard(), base::DoNothing());

  controller.reset();
  EXPECT_EQ(view, nullptr);
  ExpectClosedWithoutInteractionCount(histogram_tester, 1);
}

TEST_F(CardExpirationDateFixFlowControllerImplTest, ShowReplacesExistingView) {
  base::HistogramTester histogram_tester;
  const CreditCard first_card = test::GetCreditCard();
  const CreditCard second_card = test::GetCreditCard2();
  std::unique_ptr<TestCardExpirationDateFixFlowView> first_view;
  std::unique_ptr<TestCardExpirationDateFixFlowView> second_view;
  auto controller = std::make_unique<CardExpirationDateFixFlowControllerImpl>();
  first_view = std::make_unique<TestCardExpirationDateFixFlowView>(
      base::BindLambdaForTesting([&] {
        ExpectClosedWithoutInteractionCount(histogram_tester, 1);
        EXPECT_EQ(controller->GetCardLabel(),
                  first_card.CardNameAndLastFourDigits());
        first_view.reset();
      }));
  controller->Show(first_view.get(), first_card, base::DoNothing());

  second_view = std::make_unique<TestCardExpirationDateFixFlowView>(
      base::BindLambdaForTesting([&] {
        ExpectClosedWithoutInteractionCount(histogram_tester, 2);
        second_view.reset();
      }));
  controller->Show(second_view.get(), second_card, base::DoNothing());

  ASSERT_EQ(first_view, nullptr);
  EXPECT_NE(second_view, nullptr);
  EXPECT_EQ(controller->GetCardLabel(),
            second_card.CardNameAndLastFourDigits());
  ExpectClosedWithoutInteractionCount(histogram_tester, 1);

  controller.reset();
  EXPECT_EQ(second_view, nullptr);
  ExpectClosedWithoutInteractionCount(histogram_tester, 2);
}

TEST_F(CardExpirationDateFixFlowControllerImplTest,
       OnDialogClosedDoesNotNotifyView) {
  base::HistogramTester histogram_tester;
  bool controller_gone_called = false;
  auto view = std::make_unique<TestCardExpirationDateFixFlowView>(
      base::BindLambdaForTesting([&] { controller_gone_called = true; }));
  auto controller = std::make_unique<CardExpirationDateFixFlowControllerImpl>();
  controller->Show(view.get(), CreditCard(), base::DoNothing());

  controller->OnDialogClosed();
  EXPECT_FALSE(controller_gone_called);
  ExpectClosedWithoutInteractionCount(histogram_tester, 1);

  controller.reset();
  EXPECT_FALSE(controller_gone_called);
  ExpectClosedWithoutInteractionCount(histogram_tester, 1);
}

TEST_F(CardExpirationDateFixFlowControllerImplTest,
       ShowReplacesDismissedViewNotifiesWithoutLoggingIgnored) {
  base::HistogramTester histogram_tester;
  std::unique_ptr<TestCardExpirationDateFixFlowView> first_view;
  std::unique_ptr<TestCardExpirationDateFixFlowView> second_view;
  auto controller = std::make_unique<CardExpirationDateFixFlowControllerImpl>();
  first_view = std::make_unique<TestCardExpirationDateFixFlowView>(
      base::BindLambdaForTesting([&] { first_view.reset(); }));
  controller->Show(first_view.get(), CreditCard(), base::DoNothing());
  controller->OnDismissed();

  second_view = std::make_unique<TestCardExpirationDateFixFlowView>(
      base::BindLambdaForTesting([&] { second_view.reset(); }));
  controller->Show(second_view.get(), CreditCard(), base::DoNothing());

  EXPECT_EQ(first_view, nullptr);
  EXPECT_NE(second_view, nullptr);
  ExpectClosedWithoutInteractionCount(histogram_tester, 0);

  controller.reset();
  EXPECT_EQ(second_view, nullptr);
  ExpectClosedWithoutInteractionCount(histogram_tester, 1);
}

}  // namespace
}  // namespace autofill
