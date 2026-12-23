// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/autofill/payments/chrome_payments_autofill_client.h"

#include <optional>
#include <utility>

#include "base/auto_reset.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/test/gmock_move_support.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/signin/cross_device_signin_promo_manager.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/mock_signin_ui_delegate.h"
#include "chrome/browser/signin/signin_ui_util.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/autofill/bubble_controller_base.h"
#include "chrome/browser/ui/autofill/bubble_manager.h"
#include "chrome/browser/ui/autofill/payments/save_card_bubble_controller_impl.h"
#include "chrome/browser/ui/autofill/payments/save_card_ui.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/autofill/content/browser/content_autofill_client.h"
#include "components/autofill/core/browser/payments/payments_autofill_client.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_user_settings.h"
#include "content/public/test/browser_test.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace autofill::payments {

namespace {

using ::testing::_;
using ::testing::NotNull;
using ::testing::StrictMock;
using PaymentsRpcResult = PaymentsAutofillClient::PaymentsRpcResult;

class FakeBubbleController : public BubbleControllerBase {
 public:
  explicit FakeBubbleController(BubbleType bubble_type)
      : bubble_type_(bubble_type) {}
  FakeBubbleController(const FakeBubbleController&) = delete;
  FakeBubbleController& operator=(const FakeBubbleController&) = delete;
  ~FakeBubbleController() override = default;

  // BubbleControllerBase:
  void ShowBubble() override { is_showing_ = true; }
  void HideBubble(bool /*initiated_by_bubble_manager*/) override {
    is_showing_ = false;
  }
  void OnBubbleDiscarded() override {}
  BubbleType GetBubbleType() const override { return bubble_type_; }
  bool IsShowingBubble() const override { return is_showing_; }
  bool IsMouseHovered() const override { return false; }
  bool CanBeReshown() const override { return true; }
  bool ShouldReshowOnTabVisible() const override { return false; }
  base::WeakPtr<BubbleControllerBase> GetBubbleControllerBaseWeakPtr()
      override {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  const BubbleType bubble_type_;
  bool is_showing_ = false;
  base::WeakPtrFactory<FakeBubbleController> weak_ptr_factory_{this};
};

class ChromePaymentsAutofillClientCrossDeviceSigninPromoBrowserTest
    : public InProcessBrowserTest {
 public:
  explicit ChromePaymentsAutofillClientCrossDeviceSigninPromoBrowserTest(
      bool enable_payment_save = true) {
    feature_list_.InitWithFeaturesAndParameters(
        {{switches::kCrossDeviceSigninFromDesktop, {}},
         {switches::kCrossDeviceSigninFromDesktopFollowup,
          {{switches::kCrossDeviceSigninFromDesktopPaymentSave.name,
            enable_payment_save ? "true" : "false"}}}},
        /*disabled_features=*/{});
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    signin::MakePrimaryAccountAvailable(
        IdentityManagerFactory::GetForProfile(browser()->GetProfile()),
        "user@gmail.com", signin::ConsentLevel::kSignin);
    SetPaymentsSyncing(true);
  }

 protected:
  void SetPaymentsSyncing(bool is_syncing) {
    SyncServiceFactory::GetForProfile(browser()->GetProfile())
        ->GetUserSettings()
        ->SetSelectedType(syncer::UserSelectableType::kPayments, is_syncing);
  }

  PaymentsAutofillClient* client() {
    return ContentAutofillClient::FromWebContents(
               browser()->GetTabStripModel()->GetActiveWebContents())
        ->GetPaymentsAutofillClient();
  }

  SaveCardBubbleControllerImpl* controller() {
    return SaveCardBubbleControllerImpl::GetOrCreateForWebContents(
        browser()->GetTabStripModel()->GetActiveWebContents());
  }

  BubbleManager* bubble_manager() {
    return BubbleManager::GetForTab(browser()->GetActiveTabInterface());
  }

  // Completes a successful card upload, expects the QR promo to replace the
  // confirmation bubble and returns the promo's close callback.
  base::OnceClosure CompleteUploadAndExpectQrPromo() {
    base::OnceClosure close_callback;
    EXPECT_CALL(
        mock_signin_ui_delegate_,
        ShowCrossDeviceSigninQrBubble(
            NotNull(), _, _, CrossDeviceSigninPromoEntryPoint::kPaymentSave, _))
        .WillOnce(MoveArg<2>(&close_callback));
    client()->CreditCardUploadCompleted(PaymentsRpcResult::kSuccess,
                                        std::nullopt);
    return close_callback;
  }

  StrictMock<signin_ui_util::MockSigninUiDelegate> mock_signin_ui_delegate_;

 private:
  test::AutofillBrowserTestEnvironment autofill_test_environment_;
  base::test::ScopedFeatureList feature_list_;
  base::AutoReset<signin_ui_util::SigninUiDelegate*> delegate_auto_reset_{
      signin_ui_util::SetSigninUiDelegateForTesting(&mock_signin_ui_delegate_)};
  base::AutoReset<bool> ignore_window_activation_{
      SaveCardBubbleControllerImpl::IgnoreWindowActivationForTesting()};
};

class ChromePaymentsAutofillClientCrossDeviceSigninPromoDisabledBrowserTest
    : public ChromePaymentsAutofillClientCrossDeviceSigninPromoBrowserTest {
 public:
  ChromePaymentsAutofillClientCrossDeviceSigninPromoDisabledBrowserTest()
      : ChromePaymentsAutofillClientCrossDeviceSigninPromoBrowserTest(
            /*enable_payment_save=*/false) {}
};

IN_PROC_BROWSER_TEST_F(
    ChromePaymentsAutofillClientCrossDeviceSigninPromoBrowserTest,
    QrPromoReplacesConfirmationBubbleAfterCardUpload) {
  base::OnceClosure close_callback = CompleteUploadAndExpectQrPromo();
  EXPECT_EQ(controller()->GetPaymentsBubbleType(),
            PaymentsBubbleType::kInactive);
  ASSERT_TRUE(close_callback);
  std::move(close_callback).Run();
}

IN_PROC_BROWSER_TEST_F(
    ChromePaymentsAutofillClientCrossDeviceSigninPromoDisabledBrowserTest,
    ShowsConfirmationBubbleWithoutQrPromoWhenDisabled) {
  ASSERT_FALSE(IsCrossDeviceSigninPromoEntryPointEnabled(
      CrossDeviceSigninPromoEntryPoint::kPaymentSave));
  client()->CreditCardUploadCompleted(PaymentsRpcResult::kSuccess,
                                      std::nullopt);
  EXPECT_TRUE(controller()->IsShowingBubble());
  EXPECT_EQ(controller()->GetPaymentsBubbleType(),
            PaymentsBubbleType::kUploadComplete);
  controller()->HideSaveCardBubble();
}

IN_PROC_BROWSER_TEST_F(
    ChromePaymentsAutofillClientCrossDeviceSigninPromoBrowserTest,
    FallsBackToConfirmationBubbleWhenVcnCallbackPresent) {
  client()->CreditCardUploadCompleted(PaymentsRpcResult::kSuccess,
                                      base::DoNothing());
  EXPECT_TRUE(controller()->IsShowingBubble());
  EXPECT_EQ(controller()->GetPaymentsBubbleType(),
            PaymentsBubbleType::kUploadComplete);
  controller()->HideSaveCardBubble();
}

IN_PROC_BROWSER_TEST_F(
    ChromePaymentsAutofillClientCrossDeviceSigninPromoBrowserTest,
    FallsBackToConfirmationBubbleWhenPaymentsNotSyncing) {
  SetPaymentsSyncing(false);
  client()->CreditCardUploadCompleted(PaymentsRpcResult::kSuccess,
                                      std::nullopt);
  EXPECT_TRUE(controller()->IsShowingBubble());
  EXPECT_EQ(controller()->GetPaymentsBubbleType(),
            PaymentsBubbleType::kUploadComplete);
  controller()->HideSaveCardBubble();
}

IN_PROC_BROWSER_TEST_F(
    ChromePaymentsAutofillClientCrossDeviceSigninPromoBrowserTest,
    QueuesConfirmationBubbleWhenOtherBubbleActive) {
  FakeBubbleController other_bubble(BubbleType::kPassword);
  bubble_manager()->RequestShowController(other_bubble, /*force_show=*/false);
  ASSERT_TRUE(other_bubble.IsShowingBubble());

  client()->CreditCardUploadCompleted(PaymentsRpcResult::kSuccess,
                                      std::nullopt);
  EXPECT_TRUE(other_bubble.IsShowingBubble());
  EXPECT_FALSE(controller()->IsShowingBubble());
  EXPECT_EQ(controller()->GetPaymentsBubbleType(),
            PaymentsBubbleType::kUploadComplete);

  other_bubble.HideBubble(/*initiated_by_bubble_manager=*/false);
  bubble_manager()->OnBubbleHiddenByController(other_bubble,
                                               /*show_next_bubble=*/true);
  EXPECT_TRUE(controller()->IsShowingBubble());
  controller()->HideSaveCardBubble();
}

IN_PROC_BROWSER_TEST_F(
    ChromePaymentsAutofillClientCrossDeviceSigninPromoBrowserTest,
    HandOffHidesUploadInProgressAndPreservesQueuedBubble) {
  controller()->OfferUploadSave(
      test::GetMaskedServerCard(), /*legal_message_lines=*/{},
      PaymentsAutofillClient::SaveCreditCardOptions().with_show_prompt(true),
      base::DoNothing());
  controller()->OnSaveButton({});
  ASSERT_EQ(controller()->GetPaymentsBubbleType(),
            PaymentsBubbleType::kUploadInProgress);
  FakeBubbleController queued_bubble(BubbleType::kWalletReminderNotice);
  bubble_manager()->RequestShowController(queued_bubble, /*force_show=*/false);

  // The QR promo hides the upload-in-progress bubble without showing the queued
  // bubble while it is open.
  base::OnceClosure close_callback = CompleteUploadAndExpectQrPromo();
  EXPECT_FALSE(controller()->IsShowingBubble());
  EXPECT_EQ(controller()->GetPaymentsBubbleType(),
            PaymentsBubbleType::kInactive);
  EXPECT_FALSE(queued_bubble.IsShowingBubble());

  // Closing the QR promo shows the queued bubble.
  ASSERT_TRUE(close_callback);
  std::move(close_callback).Run();
  EXPECT_TRUE(queued_bubble.IsShowingBubble());

  queued_bubble.HideBubble(/*initiated_by_bubble_manager=*/false);
  bubble_manager()->OnBubbleHiddenByController(queued_bubble,
                                               /*show_next_bubble=*/false);
}

}  // namespace

}  // namespace autofill::payments
