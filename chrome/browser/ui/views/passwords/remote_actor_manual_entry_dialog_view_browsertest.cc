// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/passwords/remote_actor_manual_entry_dialog_view.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/test/test_future.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/passwords/remote_actor_manual_entry_dialog_controller.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/test/test_browser_dialog.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_capabilities.h"
#include "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/page_transition_types.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/test/widget_test.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace {

class RemoteActorManualEntryDialogBrowserTest : public DialogBrowserTest {
 public:
  RemoteActorManualEntryDialogBrowserTest() = default;
  RemoteActorManualEntryDialogBrowserTest(
      const RemoteActorManualEntryDialogBrowserTest&) = delete;
  RemoteActorManualEntryDialogBrowserTest& operator=(
      const RemoteActorManualEntryDialogBrowserTest&) = delete;
  ~RemoteActorManualEntryDialogBrowserTest() override = default;

  // DialogBrowserTest:
  void TearDownOnMainThread() override {
    dialog_.reset();
    DialogBrowserTest::TearDownOnMainThread();
  }

  void ShowUi(const std::string& name) override {
    RemoteActorManualEntryDialogView::Params params;
    params.target_origin = url::Origin::Create(GURL("https://instacart.com/"));
    params.account_email = u"camille.c.walsh@gmail.com";
    if (name == "save_hidden") {
      params.default_save_to_gpm = std::nullopt;
    } else {
      params.default_save_to_gpm = (name != "save_off");
    }

    dialog_ = RemoteActorManualEntryDialogView::Show(
        browser()->GetTabStripModel()->GetActiveWebContents(),
        std::move(params), base::DoNothing());
  }

 private:
  std::unique_ptr<RemoteActorManualEntryDialogView> dialog_;
};

IN_PROC_BROWSER_TEST_F(RemoteActorManualEntryDialogBrowserTest,
                       InvokeUi_default) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(RemoteActorManualEntryDialogBrowserTest,
                       InvokeUi_save_off) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(RemoteActorManualEntryDialogBrowserTest,
                       InvokeUi_save_hidden) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(RemoteActorManualEntryDialogBrowserTest,
                       ControllerExtractsPrimaryAccountEmailAndSubmits) {
  signin::MakePrimaryAccountAvailable(
      IdentityManagerFactory::GetForProfile(browser()->GetProfile()),
      "camille.c.walsh@gmail.com", signin::ConsentLevel::kSignin);

  base::test::TestFuture<
      password_manager::RemoteActorManualEntryDialogController::DialogOutcome>
      result_future;
  auto controller = std::make_unique<
      password_manager::RemoteActorManualEntryDialogController>(
      browser()->GetTabStripModel()->GetActiveWebContents(),
      url::Origin::Create(GURL("https://instacart.com")),
      /*default_save_to_gpm=*/true, result_future.GetCallback());
  controller->Show();

  RemoteActorManualEntryDialogView* view = controller->view_for_testing();
  ASSERT_NE(view, nullptr);
  EXPECT_EQ(view->site_domain_label_for_testing()->GetText(), u"instacart.com");
  EXPECT_EQ(view->GetAccessibleWindowTitle(),
            l10n_util::GetStringFUTF16(
                IDS_REMOTE_ACTOR_MANUAL_ENTRY_DIALOG_ACCESSIBLE_TITLE,
                u"instacart.com"));
  EXPECT_EQ(view->footer_label_for_testing()->GetText(),
            l10n_util::GetStringFUTF16(
                IDS_REMOTE_ACTOR_MANUAL_ENTRY_DIALOG_SAVE_TO_GPM_LABEL,
                u"camille.c.walsh@gmail.com"));

  view->username_textfield_for_testing()->SetText(u"alexpark@gmail.com");
  view->password_textfield_for_testing()->SetText(u"secret_pw");
  view->AcceptDialog();

  const password_manager::RemoteActorManualEntryDialogController::DialogOutcome&
      result = result_future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->username, u"alexpark@gmail.com");
  EXPECT_EQ(result->password, password_manager::PasswordString(u"secret_pw"));
  EXPECT_TRUE(result->save_to_gpm);
  EXPECT_EQ(controller->view_for_testing(), nullptr);
}

IN_PROC_BROWSER_TEST_F(RemoteActorManualEntryDialogBrowserTest,
                       ControllerOmitsEmailWhenAccountCannotDisplayEmail) {
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(browser()->GetProfile());
  AccountInfo account_info = signin::MakePrimaryAccountAvailable(
      identity_manager, "restricted@example.com",
      signin::ConsentLevel::kSignin);
  AccountCapabilities capabilities;
  AccountCapabilitiesTestMutator(&capabilities)
      .set_can_have_email_address_displayed(false);
  signin::UpdateAccountInfoForAccount(identity_manager,
                                      AccountInfo::Builder(account_info)
                                          .SetAccountCapabilities(capabilities)
                                          .Build());

  base::test::TestFuture<
      password_manager::RemoteActorManualEntryDialogController::DialogOutcome>
      result_future;
  auto controller = std::make_unique<
      password_manager::RemoteActorManualEntryDialogController>(
      browser()->GetTabStripModel()->GetActiveWebContents(),
      url::Origin::Create(GURL("https://instacart.com")),
      /*default_save_to_gpm=*/true, result_future.GetCallback());
  controller->Show();

  RemoteActorManualEntryDialogView* view = controller->view_for_testing();
  ASSERT_NE(view, nullptr);
  EXPECT_EQ(
      view->footer_label_for_testing()->GetText(),
      l10n_util::GetStringUTF16(
          IDS_REMOTE_ACTOR_MANUAL_ENTRY_DIALOG_SAVE_TO_GPM_LABEL_NO_EMAIL));
  view->CancelDialog();
  ASSERT_FALSE(result_future.Get().has_value());
  EXPECT_EQ(
      result_future.Get().error(),
      password_manager::RemoteActorManualEntryDialogDismissReason::kCancelled);
}

IN_PROC_BROWSER_TEST_F(RemoteActorManualEntryDialogBrowserTest,
                       ControllerDestroyWhileOpenCancelsCleanly) {
  base::test::TestFuture<
      password_manager::RemoteActorManualEntryDialogController::DialogOutcome>
      result_future;
  auto controller = std::make_unique<
      password_manager::RemoteActorManualEntryDialogController>(
      browser()->GetTabStripModel()->GetActiveWebContents(),
      url::Origin::Create(GURL("https://instacart.com")),
      /*default_save_to_gpm=*/false, result_future.GetCallback());
  controller->Show();
  ASSERT_NE(controller->view_for_testing(), nullptr);
  ASSERT_NE(controller->view_for_testing()->widget_for_testing(), nullptr);

  views::test::WidgetDestroyedWaiter destroyed_waiter(
      controller->view_for_testing()->widget_for_testing());
  controller.reset();
  destroyed_waiter.Wait();
  ASSERT_TRUE(result_future.IsReady());
  ASSERT_FALSE(result_future.Get().has_value());
  EXPECT_EQ(
      result_future.Get().error(),
      password_manager::RemoteActorManualEntryDialogDismissReason::kCancelled);
}

IN_PROC_BROWSER_TEST_F(RemoteActorManualEntryDialogBrowserTest,
                       TabCloseWhileDialogOpenCancelsCleanly) {
  // Open a second tab so closing the dialog's tab exercises tab-close teardown
  // without emptying the tab strip and racing browser window shutdown.
  ASSERT_TRUE(AddTabAtIndex(1, GURL("about:blank"), ui::PAGE_TRANSITION_TYPED));

  base::test::TestFuture<
      password_manager::RemoteActorManualEntryDialogController::DialogOutcome>
      result_future;
  auto controller = std::make_unique<
      password_manager::RemoteActorManualEntryDialogController>(
      browser()->GetTabStripModel()->GetActiveWebContents(),
      url::Origin::Create(GURL("https://instacart.com")),
      /*default_save_to_gpm=*/true, result_future.GetCallback());
  controller->Show();
  ASSERT_NE(controller->view_for_testing(), nullptr);

  // Closing the tab triggers `TabDialogManager` -> `MakeCloseSynchronous()` ->
  // `NotifyResult(kCancelled)` and verifies `web_contents_` does not dangle.
  browser()->GetTabStripModel()->CloseWebContentsAt(
      browser()->GetTabStripModel()->active_index(), TabCloseTypes::CLOSE_NONE);
  ASSERT_FALSE(result_future.Get().has_value());
  EXPECT_EQ(
      result_future.Get().error(),
      password_manager::RemoteActorManualEntryDialogDismissReason::kCancelled);
  EXPECT_EQ(controller->view_for_testing(), nullptr);
}

}  // namespace
