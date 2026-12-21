// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/autofill/payments/chrome_payments_autofill_client_desktop.h"

#include <memory>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/autofill/chrome_autofill_client.h"
#include "chrome/browser/ui/autofill/payments/filled_card_information_bubble_controller_impl.h"
#include "chrome/browser/ui/autofill/payments/payments_churned_users_bubble_controller.h"
#include "chrome/browser/ui/autofill/payments/wallet_reminder_notice_bubble_controller.h"
#include "chrome/browser/ui/autofill/payments/wallet_reminder_notice_page_action_controller.h"
#include "chrome/browser/ui/page_action/test_support/mock_page_action_controller.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/autofill/content/browser/content_autofill_client.h"
#include "components/autofill/core/browser/data_model/payments/credit_card.h"
#include "components/autofill/core/browser/payments/test_legal_message_line.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/browser/ui/payments/bubble_show_options.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "url/origin.h"

namespace autofill::payments {
namespace {

class MockPaymentsChurnedUsersBubbleController
    : public PaymentsChurnedUsersBubbleController {
 public:
  explicit MockPaymentsChurnedUsersBubbleController(
      tabs::TabInterface* tab_interface)
      : PaymentsChurnedUsersBubbleController(tab_interface) {}
  ~MockPaymentsChurnedUsersBubbleController() override = default;

  MOCK_METHOD(void,
              Show,
              (base::OnceCallback<void(PaymentsUiClosedReason)> closed_callback,
               AccountInfo account_info),
              (override));
};

}  // namespace

class ChromePaymentsAutofillClientDesktopTest
    : public ChromeRenderViewHostTestHarness {
 public:
  ChromePaymentsAutofillClientDesktopTest() = default;
  ~ChromePaymentsAutofillClientDesktopTest() override = default;

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    NavigateAndCommit(GURL("about:blank"));

    // Set up the mock tab interface so MaybeGetFromContents can find it.
    tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(),
                                                         &mock_tab_interface_);

    // The controllers attach themselves to the TabInterface via
    // UnownedUserData.
    ON_CALL(mock_tab_interface_, GetContents())
        .WillByDefault(testing::Return(web_contents()));
    ON_CALL(mock_tab_interface_, GetUnownedUserDataHost())
        .WillByDefault(testing::ReturnRef(tab_unowned_user_data_host_));

    // Instantiate controllers. In production these are owned by TabFeatures.
    payments_churned_users_bubble_controller_ =
        std::make_unique<MockPaymentsChurnedUsersBubbleController>(
            &mock_tab_interface_);
    wallet_reminder_notice_bubble_controller_ =
        std::make_unique<WalletReminderNoticeBubbleController>(
            &mock_tab_interface_);
    mock_page_action_controller_ =
        std::make_unique<page_actions::MockPageActionController>();
    page_action_controller_ =
        std::make_unique<WalletReminderNoticePageActionController>(
            mock_tab_interface_, *mock_page_action_controller_);

    ChromeAutofillClient::CreateForWebContents(web_contents());
  }

  void TearDown() override {
    payments_churned_users_bubble_controller_.reset();
    page_action_controller_.reset();
    mock_page_action_controller_.reset();
    wallet_reminder_notice_bubble_controller_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  ContentAutofillClient* client() {
    return ContentAutofillClient::FromWebContents(web_contents());
  }

  ChromePaymentsAutofillClientDesktop* chrome_payments_client_desktop() {
    return static_cast<ChromePaymentsAutofillClientDesktop*>(
        client()->GetPaymentsAutofillClient());
  }

  tabs::MockTabInterface& tab_interface() { return mock_tab_interface_; }

  MockPaymentsChurnedUsersBubbleController&
  payments_churned_users_bubble_controller() {
    return *payments_churned_users_bubble_controller_;
  }

 protected:
  ui::UnownedUserDataHost tab_unowned_user_data_host_;
  tabs::MockTabInterface mock_tab_interface_;

  std::unique_ptr<MockPaymentsChurnedUsersBubbleController>
      payments_churned_users_bubble_controller_;
  std::unique_ptr<WalletReminderNoticeBubbleController>
      wallet_reminder_notice_bubble_controller_;
  std::unique_ptr<page_actions::MockPageActionController>
      mock_page_action_controller_;
  std::unique_ptr<WalletReminderNoticePageActionController>
      page_action_controller_;
};

TEST_F(ChromePaymentsAutofillClientDesktopTest, ShowPaymentsChurnedUsersUI) {
  AccountInfo account_info =
      AccountInfo::Builder(GaiaId("test_id"), "test@example.com").Build();

  EXPECT_CALL(payments_churned_users_bubble_controller(),
              Show(testing::_, testing::Property(&AccountInfo::GetEmail,
                                                 "test@example.com")));

  chrome_payments_client_desktop()->ShowPaymentsChurnedUsersUI(
      account_info,
      /*closed_callback=*/base::DoNothing());
}

TEST_F(ChromePaymentsAutofillClientDesktopTest, ShowWalletReminderNotice) {
  LegalMessageLines legal_message_lines = {TestLegalMessageLine("Line 1.")};

  auto* bubble_controller =
      WalletReminderNoticeBubbleController::From(tab_interface());
  ASSERT_TRUE(bubble_controller);
  EXPECT_TRUE(bubble_controller->GetLegalMessageLines().empty());

  EXPECT_CALL(*mock_page_action_controller_, Show(kActionWalletReminderNotice));

  chrome_payments_client_desktop()->ShowWalletReminderNotice(
      legal_message_lines);

  // Verify that the legal message lines are forwarded to the bubble controller.
  EXPECT_EQ(bubble_controller->GetLegalMessageLines(), legal_message_lines);
}

TEST_F(ChromePaymentsAutofillClientDesktopTest, OnCardDataAvailable) {
  FilledCardInformationBubbleOptions options;
  options.masked_card_name = u"Mastercard";
  options.masked_card_number_last_four = u"•••• 4444";
  options.filled_card = test::GetVirtualCard();
  options.cvc = u"123";
  options.card_image = gfx::test::CreateImage(32, 20);

  chrome_payments_client_desktop()->OnCardDataAvailable(options, url::Origin());

  auto* bubble_controller =
      FilledCardInformationBubbleControllerImpl::FromWebContents(
          web_contents());
  ASSERT_TRUE(bubble_controller);
  EXPECT_TRUE(bubble_controller->ShouldIconBeVisible());
  EXPECT_EQ(bubble_controller->GetBubbleOptions().filled_card,
            options.filled_card);
  EXPECT_EQ(bubble_controller->GetBubbleOptions().cvc, options.cvc);
}

}  // namespace autofill::payments
