// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/ui/payments/autofill_progress_dialog_controller_impl.h"

#include <memory>

#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "build/build_config.h"
#include "components/autofill/core/browser/ui/payments/autofill_progress_dialog_view.h"
#include "components/autofill/core/browser/ui/payments/autofill_progress_ui_type.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace autofill {

class TestAutofillProgressDialogView : public AutofillProgressDialogView {
 public:
  TestAutofillProgressDialogView() = default;
  TestAutofillProgressDialogView(const TestAutofillProgressDialogView&) =
      delete;
  TestAutofillProgressDialogView& operator=(
      const TestAutofillProgressDialogView&) = delete;
  ~TestAutofillProgressDialogView() override = default;

  void Dismiss(bool show_confirmation_before_closing,
               bool is_canceled_by_user) override {}
  void InvalidateControllerForCallbacks() override {}
  base::WeakPtr<AutofillProgressDialogView> GetWeakPtr() override {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  base::WeakPtrFactory<TestAutofillProgressDialogView> weak_ptr_factory_{this};
};

class AutofillProgressDialogControllerImplTest : public testing::Test {
 public:
  base::WeakPtr<AutofillProgressDialogView> CreateDialogView() {
    if (!view_) {
      view_ = std::make_unique<TestAutofillProgressDialogView>();
    }
    return view_->GetWeakPtr();
  }

  AutofillProgressDialogControllerImpl* controller() {
    return controller_.get();
  }

 private:
  std::unique_ptr<AutofillProgressDialogView> view_;
  std::unique_ptr<AutofillProgressDialogControllerImpl> controller_;
};

// Test that destroying the controller synchronously inside
// `create_and_show_view_callback` does not use-after-free.
TEST_F(AutofillProgressDialogControllerImplTest,
       ShowDialog_ControllerDestroyedDuringCreateView) {
  base::HistogramTester histogram_tester;
  auto controller = std::make_unique<AutofillProgressDialogControllerImpl>(
      AutofillProgressUiType::kVirtualCardUnmaskProgressUi, base::DoNothing());

  controller->ShowDialog(base::BindLambdaForTesting([&]() {
    controller.reset();
#if BUILDFLAG(IS_IOS)
    return CreateDialogView();
#else
    return std::unique_ptr<AutofillProgressDialogView>(
        std::make_unique<TestAutofillProgressDialogView>());
#endif
  }));

  EXPECT_EQ(controller, nullptr);
  histogram_tester.ExpectTotalCount(
      "Autofill.ProgressDialog.VirtualCardUnmask.Shown", 0);
}

// Test that destroying the controller synchronously inside `cancel_callback`
// during `OnDismissed()` does not use-after-free.
TEST_F(AutofillProgressDialogControllerImplTest,
       OnDismissed_ControllerDestroyedDuringCancelCallback) {
  base::HistogramTester histogram_tester;
  std::unique_ptr<AutofillProgressDialogControllerImpl> controller;
  controller = std::make_unique<AutofillProgressDialogControllerImpl>(
      AutofillProgressUiType::kVirtualCardUnmaskProgressUi,
      base::BindLambdaForTesting([&]() { controller.reset(); }));

  controller->ShowDialog(base::BindLambdaForTesting([&]() {
#if BUILDFLAG(IS_IOS)
    return CreateDialogView();
#else
    return std::unique_ptr<AutofillProgressDialogView>(
        std::make_unique<TestAutofillProgressDialogView>());
#endif
  }));

  controller->OnDismissed(/*is_canceled_by_user=*/true);

  EXPECT_EQ(controller, nullptr);
  histogram_tester.ExpectUniqueSample(
      "Autofill.ProgressDialog.VirtualCardUnmask.Result", true, 1);
}

}  // namespace autofill
