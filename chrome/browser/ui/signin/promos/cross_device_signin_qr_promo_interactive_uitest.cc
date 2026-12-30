// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>

#include "base/auto_reset.h"
#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/autofill/address_bubbles_controller.h"
#include "chrome/browser/ui/autofill/payments/save_card_bubble_controller_impl.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/page_action/test_support/page_action_test_accessor.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "components/autofill/content/browser/content_autofill_client.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_profile.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/payments/payments_autofill_client.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_user_settings.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/actions/actions.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"

namespace {

constexpr char kQrBubbleWidgetName[] = "CrossDeviceSigninQrBubbleViews";

// Post-save surfaces whose QR promo is anchored to an ephemeral omnibox page
// action. The password promo's persistent page action is covered by
// manage_passwords_ui_controller_browsertest.cc.
enum class SaveSurface { kAddress, kPayment };

// End-to-end Views coverage of the post-save cross-device sign-in QR promo:
// the handoff from a real Autofill save bubble to the QR bubble, and its
// preemption by the Autofill bubble through `autofill::BubbleManager`.
class CrossDeviceSigninQrPromoInteractiveUiTest
    : public InProcessBrowserTest,
      public testing::WithParamInterface<SaveSurface> {
 public:
  CrossDeviceSigninQrPromoInteractiveUiTest() {
    feature_list_.InitWithFeatures(
        {switches::kCrossDeviceSigninFromDesktop,
         switches::kCrossDeviceSigninFromDesktopFollowup},
        /*disabled_features=*/{});
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    // Move the mouse away from the top-right bubble area, so that a visible QR
    // bubble is never hovered, which would keep `autofill::BubbleManager` from
    // preempting it.
    BrowserView* const browser_view =
        BrowserView::GetBrowserViewForBrowser(browser());
    ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(
        browser_view->GetBoundsInScreen().bottom_left() +
            gfx::Vector2d(10, -10),
        browser_view->GetNativeWindow()));

    signin::MakePrimaryAccountAvailable(
        IdentityManagerFactory::GetForProfile(browser()->GetProfile()),
        "user@gmail.com", signin::ConsentLevel::kSignin);
    syncer::SyncUserSettings* const sync_settings =
        SyncServiceFactory::GetForProfile(browser()->GetProfile())
            ->GetUserSettings();
    sync_settings->SetSelectedType(syncer::UserSelectableType::kAutofill, true);
    sync_settings->SetSelectedType(syncer::UserSelectableType::kPayments, true);

    if (GetParam() == SaveSurface::kAddress) {
      account_profile_ =
          autofill::test::GetFullProfile().ConvertToAccountProfile();
      autofill::AddressBubblesController::CreateForWebContents(web_contents());
    }

    qr_widget_observer_.set_initialized_callback(
        base::BindLambdaForTesting([this](views::Widget* widget) {
          if (widget->GetName() == kQrBubbleWidgetName) {
            qr_widget_shown_ = false;
            // Keep the QR bubble open if the test window loses activation.
            qr_close_on_deactivate_pin_ = widget->widget_delegate()
                                              ->AsBubbleDialogDelegate()
                                              ->PreventCloseOnDeactivate();
          }
        }));
    qr_widget_observer_.set_shown_callback(
        base::BindLambdaForTesting([this](views::Widget* widget) {
          if (widget->GetName() == kQrBubbleWidgetName) {
            qr_widget_shown_ = true;
          }
        }));
  }

 protected:
  content::WebContents* web_contents() {
    return browser()->GetActiveTabInterface()->GetContents();
  }

  actions::ActionId action_id() const {
    switch (GetParam()) {
      case SaveSurface::kAddress:
        return kActionShowAddressesBubbleOrPage;
      case SaveSurface::kPayment:
        return kActionShowPaymentsBubbleOrPage;
    }
  }

  actions::ActionItem* action_item() {
    return actions::ActionManager::Get().FindAction(
        action_id(), BrowserActions::From(browser())->root_action_item());
  }

  page_actions::PageActionTestAccessor page_action() {
    return page_actions::PageActionTestAccessor(browser(), action_id());
  }

  autofill::AddressBubblesController* address_controller() {
    return autofill::AddressBubblesController::FromWebContents(web_contents());
  }

  autofill::SaveCardBubbleControllerImpl* save_card_controller() {
    return autofill::SaveCardBubbleControllerImpl::GetOrCreateForWebContents(
        web_contents());
  }

  void ShowAutofillSaveBubble() {
    switch (GetParam()) {
      case SaveSurface::kAddress:
        autofill::AddressBubblesController::
            SetUpAndShowSaveOrUpdateAddressBubble(
                web_contents(), *account_profile_,
                /*original_profile=*/nullptr,
                autofill::AutofillClient::SaveAddressBubbleType::kSave,
                /*user_has_any_profile_saved=*/true, base::DoNothing());
        return;
      case SaveSurface::kPayment:
        save_card_controller()->OfferUploadSave(
            autofill::test::GetMaskedServerCard(), /*legal_message_lines=*/{},
            autofill::payments::PaymentsAutofillClient::SaveCreditCardOptions()
                .with_show_prompt(true),
            base::DoNothing());
        return;
    }
  }

  // Accepts the open Autofill save bubble, which hands off to the QR promo.
  void TriggerSaveHandoff() {
    switch (GetParam()) {
      case SaveSurface::kAddress:
        address_controller()->OnUserDecision(
            autofill::AutofillClient::AddressPromptUserDecision::kAccepted,
            *account_profile_);
        return;
      case SaveSurface::kPayment:
        save_card_controller()->OnSaveButton({});
        autofill::ContentAutofillClient::FromWebContents(web_contents())
            ->GetPaymentsAutofillClient()
            ->CreditCardUploadCompleted(
                autofill::payments::PaymentsAutofillClient::PaymentsRpcResult::
                    kSuccess,
                std::nullopt);
        return;
    }
  }

  bool IsAutofillBubbleShowing() {
    switch (GetParam()) {
      case SaveSurface::kAddress:
        return address_controller()->IsShowingBubble();
      case SaveSurface::kPayment:
        return save_card_controller()->IsShowingBubble();
    }
  }

  void CleanUpAutofillBubble() {
    switch (GetParam()) {
      case SaveSurface::kAddress:
        address_controller()->OnUserDecision(
            autofill::AutofillClient::AddressPromptUserDecision::kDeclined,
            std::nullopt);
        address_controller()->HideBubble(/*initiated_by_bubble_manager=*/false);
        return;
      case SaveSurface::kPayment:
        save_card_controller()->HideSaveCardBubble();
        return;
    }
  }

  // Hands off from the open Autofill save bubble to the QR bubble, and waits
  // for the QR WebUI to load and show the QR widget.
  views::Widget* ShowQrWidget() {
    views::NamedWidgetShownWaiter shown_waiter(
        views::test::AnyWidgetTestPasskey{}, kQrBubbleWidgetName);
    TriggerSaveHandoff();
    return shown_waiter.WaitIfNeededAndGet();
  }

  // Expects the Autofill save bubble to be showing with its ephemeral omnibox
  // page action, which the QR bubble no longer claims.
  void ExpectAutofillBubbleShowing() {
    EXPECT_TRUE(IsAutofillBubbleShowing());
    EXPECT_TRUE(page_action().GetVisible());
    // Autofill bubbles don't set `should_sync_bubble_showing_state` yet
    // (crbug.com/582209796), so this checks that the QR bubble released it.
    EXPECT_FALSE(action_item()->GetIsShowingBubble());
  }

  bool qr_widget_shown() const { return qr_widget_shown_; }

 private:
  autofill::test::AutofillBrowserTestEnvironment autofill_test_environment_;
  base::test::ScopedFeatureList feature_list_;
  base::AutoReset<bool> ignore_window_activation_{
      autofill::SaveCardBubbleControllerImpl::
          IgnoreWindowActivationForTesting()};
  gfx::ScopedAnimationDurationScaleMode zero_duration_{
      gfx::ScopedAnimationDurationScaleMode::ZERO_DURATION};
  std::optional<autofill::AutofillProfile> account_profile_;
  views::AnyWidgetObserver qr_widget_observer_{
      views::test::AnyWidgetTestPasskey{}};
  std::unique_ptr<views::BubbleDialogDelegate::CloseOnDeactivatePin>
      qr_close_on_deactivate_pin_;
  bool qr_widget_shown_ = false;
};

// Reopening the Autofill bubble while the QR WebUI is still loading destroys
// the QR widget before it is shown.
IN_PROC_BROWSER_TEST_P(CrossDeviceSigninQrPromoInteractiveUiTest,
                       PreemptedWhileLoading) {
  ShowAutofillSaveBubble();
  ASSERT_TRUE(IsAutofillBubbleShowing());

  views::Widget* qr_widget = nullptr;
  {
    views::AnyWidgetObserver observer(views::test::AnyWidgetTestPasskey{});
    observer.set_initialized_callback(
        base::BindLambdaForTesting([&](views::Widget* widget) {
          if (widget->GetName() == kQrBubbleWidgetName) {
            qr_widget = widget;
          }
        }));
    TriggerSaveHandoff();
  }
  ASSERT_TRUE(qr_widget);
  EXPECT_FALSE(qr_widget->IsVisible());
  EXPECT_FALSE(IsAutofillBubbleShowing());
  EXPECT_TRUE(page_action().GetVisible());
  EXPECT_FALSE(action_item()->GetIsShowingBubble());

  views::test::WidgetDestroyedWaiter qr_destroyed(qr_widget);
  qr_widget = nullptr;
  ShowAutofillSaveBubble();
  ExpectAutofillBubbleShowing();
  qr_destroyed.Wait();
  EXPECT_FALSE(qr_widget_shown());
  ExpectAutofillBubbleShowing();

  CleanUpAutofillBubble();
}

// Accepting the Autofill bubble hands off to the QR bubble anchored to the
// omnibox page action, and reopening the Autofill bubble while the QR bubble is
// visible destroys it.
IN_PROC_BROWSER_TEST_P(CrossDeviceSigninQrPromoInteractiveUiTest,
                       HandoffAndPreemptedWhileVisible) {
  ShowAutofillSaveBubble();
  ASSERT_TRUE(IsAutofillBubbleShowing());

  views::Widget* const qr_widget = ShowQrWidget();
  ASSERT_TRUE(qr_widget);
  EXPECT_FALSE(IsAutofillBubbleShowing());
  EXPECT_TRUE(page_action().GetVisible());
  EXPECT_TRUE(action_item()->GetIsShowingBubble());
  // Anchored to the page action, rather than floating in the browser window.
  EXPECT_EQ(qr_widget->widget_delegate()->AsBubbleDialogDelegate()->arrow(),
            views::BubbleBorder::TOP_RIGHT);

  views::test::WidgetDestroyedWaiter qr_destroyed(qr_widget);
  ShowAutofillSaveBubble();
  ExpectAutofillBubbleShowing();
  qr_destroyed.Wait();
  ExpectAutofillBubbleShowing();

  CleanUpAutofillBubble();
}

// Reopening the Autofill bubble between a focus-loss close, which defers the QR
// anchor cleanup, and the QR widget's `DeleteSoon()` flushes that cleanup
// synchronously, so destroying the widget later does not hide the Autofill
// bubble's page action.
IN_PROC_BROWSER_TEST_P(CrossDeviceSigninQrPromoInteractiveUiTest,
                       ReopenBeforeDeferredDeleteSoonKeepsPageActionVisible) {
  ShowAutofillSaveBubble();
  ASSERT_TRUE(IsAutofillBubbleShowing());
  views::Widget* const qr_widget = ShowQrWidget();
  ASSERT_TRUE(qr_widget);

  views::test::WidgetDestroyedWaiter qr_destroyed(qr_widget);
  qr_widget->CloseWithReason(views::Widget::ClosedReason::kLostFocus);
  EXPECT_TRUE(action_item()->GetIsShowingBubble());
  EXPECT_TRUE(page_action().GetVisible());

  ShowAutofillSaveBubble();
  ExpectAutofillBubbleShowing();
  qr_destroyed.Wait();
  ExpectAutofillBubbleShowing();

  CleanUpAutofillBubble();
}

INSTANTIATE_TEST_SUITE_P(All,
                         CrossDeviceSigninQrPromoInteractiveUiTest,
                         testing::Values(SaveSurface::kAddress,
                                         SaveSurface::kPayment),
                         [](const testing::TestParamInfo<SaveSurface>& info) {
                           switch (info.param) {
                             case SaveSurface::kAddress:
                               return std::string("Address");
                             case SaveSurface::kPayment:
                               return std::string("Payment");
                           }
                         });

}  // namespace
