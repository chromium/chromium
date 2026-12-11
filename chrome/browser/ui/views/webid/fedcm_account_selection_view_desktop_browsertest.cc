// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/webid/fedcm_account_selection_view_desktop.h"

#include "base/command_line.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_occlusion_tracker.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_window_manager.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/test/popup_test_base.h"
#include "chrome/browser/ui/test/test_browser_dialog.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/webid/account_selection_view_test_base.h"
#include "chrome/browser/ui/views/webid/fake_delegate.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_id.h"
#include "components/permissions/permission_request_manager.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/events/event.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/views_switches.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

namespace webid {

using LoginState = content::IdentityRequestAccount::LoginState;

// TODO(https://crbug.com/378939142): This is a misuse of DialogBrowserTest.
// DialogBrowserTest exists to test the visual properties of dialogs. Instead
// use FedCmBrowserTest below.
class FedCmAccountSelectionViewBrowserTest : public DialogBrowserTest {
 public:
  FedCmAccountSelectionViewBrowserTest() {
    feature_list_.InitAndEnableFeature(features::kFedCm);
  }

  void PreShow() override {
    delegate_ = std::make_unique<FakeDelegate>(
        browser()->GetTabStripModel()->GetActiveWebContents());
    account_selection_view_ = std::make_unique<FedCmAccountSelectionView>(
        delegate(), browser()->GetActiveTabInterface());
  }

  void ShowUi(const std::string& name) override { ShowAccounts(); }

  void Initialize() {
    idps_ = {base::MakeRefCounted<content::IdentityProviderData>(
        "idp-example.com", content::IdentityProviderMetadata(),
        content::ClientMetadata(GURL(), GURL(), GURL(), gfx::Image()),
        blink::mojom::RpContext::kSignIn, /*format=*/std::nullopt,
        kDefaultDisclosureFields,
        /*has_login_status_mismatch=*/false)};
    accounts_ = {base::MakeRefCounted<Account>(
        "id", "display_identifier", "display_name", "email", "name",
        "given_name", GURL(), "tel", "username",
        /*potentially_approved_origin_hashes=*/std::vector<std::string>(),
        /*login_hints=*/std::vector<std::string>(),
        /*domain_hints=*/std::vector<std::string>(),
        /*labels=*/std::vector<std::string>())};
    accounts_[0]->identity_provider = idps_[0];
  }

  void ShowAccounts() {
    Initialize();
    account_selection_view()->Show(
        content::RelyingPartyData(u"rp-example.com",
                                  /*iframe_for_display=*/u""),
        idps_, accounts_, blink::mojom::RpMode::kPassive,
        /*new_accounts=*/std::vector<IdentityRequestAccountPtr>());
  }

  void ShowVerifyingDialog(Account::SignInMode sign_in_mode) {
    Initialize();
    account_selection_view()->ShowVerifyingDialog(
        content::RelyingPartyData(u"rp-example.com",
                                  /*iframe_for_display=*/u""),
        idps_[0], accounts_[0], sign_in_mode, blink::mojom::RpMode::kPassive);
  }

  void Show() {
    PreShow();
    ShowUi("");
  }

  views::Widget* GetDialog() {
    return account_selection_view_->GetDialogWidget();
  }

  bool IsDialogVisible() { return GetDialog() && GetDialog()->IsVisible(); }

  bool HasDialogContentsView() {
    return account_selection_view_->HasDialogContentsViewForTesting();
  }

  FakeDelegate* delegate() { return delegate_.get(); }

  FedCmAccountSelectionView* account_selection_view() {
    return account_selection_view_.get();
  }

  void ResetAccountSelectionView() { account_selection_view_ = nullptr; }

 protected:
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<FakeDelegate> delegate_;
  std::vector<IdentityProviderDataPtr> idps_;
  std::vector<IdentityRequestAccountPtr> accounts_;
  std::unique_ptr<FedCmAccountSelectionView> account_selection_view_;
};

IN_PROC_BROWSER_TEST_F(FedCmAccountSelectionViewBrowserTest, ShowAndVerifyUi) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(FedCmAccountSelectionViewBrowserTest, CloseAllTabs) {
  Show();
  ASSERT_TRUE(GetDialog());
  EXPECT_TRUE(GetDialog()->IsVisible());

  browser()->GetTabStripModel()->CloseAllTabs();

  // The dialog should be closed after the WebContents is Hidden.
  ASSERT_FALSE(GetDialog());
}

IN_PROC_BROWSER_TEST_F(FedCmAccountSelectionViewBrowserTest, NavigateAway) {
  Show();
  ASSERT_TRUE(GetDialog());
  EXPECT_TRUE(GetDialog()->IsVisible());
  // Navigate away to a real URL, otherwise it does not seem to work.
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("https://www.google.com")));
  // The dialog should be closed after the browser navigates away from the page.
  EXPECT_FALSE(GetDialog());
}

IN_PROC_BROWSER_TEST_F(FedCmAccountSelectionViewBrowserTest, ReShow) {
  Show();

  // The dialog is initially shown on the visible tab.
  tabs::TabInterface* tab_with_dialog =
      browser()->GetTabStripModel()->GetTabAtIndex(0);
  ASSERT_TRUE(tab_with_dialog->IsVisible());

  ASSERT_TRUE(GetDialog());
  EXPECT_TRUE(GetDialog()->IsVisible());

  views::test::PropertyWaiter hide_tab_waiter(
      base::BindRepeating(&tabs::TabInterface::IsVisible,
                          base::Unretained(tab_with_dialog)),
      false);
  EXPECT_TRUE(AddTabAtIndex(1, GURL("about:blank"), ui::PAGE_TRANSITION_TYPED));

  // When the tab is hidden, the dialog is hidden.
  ASSERT_TRUE(hide_tab_waiter.Wait());
  ASSERT_TRUE(GetDialog());
  EXPECT_FALSE(GetDialog()->IsVisible());

  views::test::PropertyWaiter show_tab_waiter(
      base::BindRepeating(&tabs::TabInterface::IsVisible,
                          base::Unretained(tab_with_dialog)),
      true);
  browser()->GetTabStripModel()->ActivateTabAt(0);

  // The dialog should be reshown after the tab is made visible again.
  ASSERT_TRUE(show_tab_waiter.Wait());
  ASSERT_TRUE(GetDialog());
  EXPECT_TRUE(GetDialog()->IsVisible());
}

IN_PROC_BROWSER_TEST_F(FedCmAccountSelectionViewBrowserTest, ShowWhileHidden) {
  // Run preshow to ensure the dialog will be created in the initial tab.
  PreShow();
  // Add a new tab.
  EXPECT_TRUE(AddTabAtIndex(1, GURL("about:blank"), ui::PAGE_TRANSITION_TYPED));
  ShowUi("");

  // Since Show() was called while hidden, the dialog should not be visible but
  // Still has the contents.
  ASSERT_TRUE(GetDialog());
  EXPECT_FALSE(IsDialogVisible());
  EXPECT_TRUE(HasDialogContentsView());

  views::test::PropertyWaiter show_tab_waiter(
      base::BindRepeating(
          &tabs::TabInterface::IsVisible,
          base::Unretained(browser()->GetTabStripModel()->GetTabAtIndex(0))),
      true);
  browser()->GetTabStripModel()->ActivateTabAt(0);
  ASSERT_TRUE(show_tab_waiter.Wait());

  ASSERT_TRUE(GetDialog());
  EXPECT_TRUE(GetDialog()->IsVisible());
}

IN_PROC_BROWSER_TEST_F(FedCmAccountSelectionViewBrowserTest,
                       ShowWhileCannotFitInWebContents) {
  browser()->GetTabStripModel()->GetActiveWebContents()->Resize(
      gfx::Rect(/*x=*/0, /*y=*/0, /*width=*/10, /*height=*/10));

  Show();
  // Since Show() was called while the web contents is too small, the dialog
  // should not be visible, but the contents should still be available.
  ASSERT_TRUE(GetDialog());
  EXPECT_FALSE(IsDialogVisible());
  EXPECT_TRUE(HasDialogContentsView());
}

IN_PROC_BROWSER_TEST_F(FedCmAccountSelectionViewBrowserTest,
                       ModalDialogThenShowThenCloseModalDialog) {
  PreShow();
  delegate_->SetAccountSelectedCallback(base::BindOnce(
      &FedCmAccountSelectionViewBrowserTest::ResetAccountSelectionView,
      base::Unretained(this)));
  account_selection_view_->ShowModalDialog(GURL("https://rp-example.com"),
                                           blink::mojom::RpMode::kPassive,
                                           base::DoNothing());
  // Because a modal dialog is up, this should save the accounts for later.
  ShowVerifyingDialog(Account::SignInMode::kAuto);
  // This should trigger auto re-authn without crashing or UAF.
  account_selection_view_->CloseModalDialog();
  EXPECT_EQ(account_selection_view_->state_,
            FedCmAccountSelectionView::State::AUTO_REAUTHN);
}

IN_PROC_BROWSER_TEST_F(FedCmAccountSelectionViewBrowserTest, DetachAndDelete) {
  Show();
  browser()->GetTabStripModel()->DetachAndDeleteWebContentsAt(0);
  EXPECT_FALSE(GetDialog());
}

IN_PROC_BROWSER_TEST_F(FedCmAccountSelectionViewBrowserTest,
                       DetachForInsertion) {
  Show();
  browser()->GetTabStripModel()->DetachAndDeleteWebContentsAt(0);
  // TODO(crbug.com/567569639): it would be better if the dialog actually moves
  // with the corresponding tab, instead of being altogether deleted.
  EXPECT_FALSE(GetDialog());
}

// Tests crash scenario from crbug.com/40069834.
IN_PROC_BROWSER_TEST_F(FedCmAccountSelectionViewBrowserTest, ClosedBrowser) {
  PreShow();
  ui_test_utils::BrowserDestroyedObserver observer(browser());
  browser()->GetWindow()->Close();
  observer.Wait();

  // Invoking this after browser is closed should not cause a crash.
  ShowUi("");
  EXPECT_FALSE(GetDialog());
}

// Tests that adding a new tab hides the FedCM UI, and closing tabs until the
// original tab is shown causes the UI to be reshown.
IN_PROC_BROWSER_TEST_F(FedCmAccountSelectionViewBrowserTest, AddTabHidesUI) {
  Show();
  ASSERT_TRUE(GetDialog());
  EXPECT_TRUE(GetDialog()->IsVisible());

  ASSERT_TRUE(AddTabAtIndex(1, GURL("about:blank"), ui::PAGE_TRANSITION_TYPED));

  // The dialog should be hidden since the new tab is appended foregrounded.
  ASSERT_TRUE(GetDialog());
  EXPECT_FALSE(GetDialog()->IsVisible());

  ASSERT_TRUE(AddTabAtIndex(2, GURL("about:blank"), ui::PAGE_TRANSITION_TYPED));
  ASSERT_TRUE(GetDialog());
  EXPECT_FALSE(GetDialog()->IsVisible());

  browser()->GetTabStripModel()->CloseWebContentsAt(
      2, TabCloseTypes::CLOSE_USER_GESTURE);
  ASSERT_TRUE(GetDialog());
  EXPECT_FALSE(GetDialog()->IsVisible());

  browser()->GetTabStripModel()->CloseWebContentsAt(
      1, TabCloseTypes::CLOSE_USER_GESTURE);

  // FedCM UI becomes visible again.
  ASSERT_TRUE(GetDialog());
  EXPECT_TRUE(GetDialog()->IsVisible());
}

// Tests that detaching a tab with FedCM UI does not trigger a crash.
IN_PROC_BROWSER_TEST_F(FedCmAccountSelectionViewBrowserTest,
                       DetachTabForInsertion) {
  Show();
  ASSERT_TRUE(GetDialog());
  EXPECT_TRUE(GetDialog()->IsVisible());

  // Add a new tab and detach the FedCM tab without closing it.
  ASSERT_TRUE(AddTabAtIndex(1, GURL("about:blank"), ui::PAGE_TRANSITION_TYPED));
  std::unique_ptr<tabs::TabModel> tab =
      browser()->GetTabStripModel()->DetachTabAtForInsertion(0);

  ASSERT_FALSE(GetDialog());

  // Add the the FedCM tab back in to the tabstrip to complete the transfer so
  // we can tear down cleanly.
  browser()->GetTabStripModel()->AppendTab(std::move(tab), true);
}

// Test that the dialog is disabled when occluded by a PiP window.
IN_PROC_BROWSER_TEST_F(FedCmAccountSelectionViewBrowserTest,
                       DisabledWhenOccluded) {
#if BUILDFLAG(IS_OZONE)
  if (!ui::OzonePlatform::GetInstance()
           ->GetPlatformProperties()
           .supports_global_screen_coordinates) {
    GTEST_SKIP() << "Occlusion between top-level windows requires global "
                    "screen coordinates.";
  }
#endif
  Show();
  ASSERT_TRUE(GetDialog());
  EXPECT_TRUE(GetDialog()->IsVisible());

  views::View* dialog_view = GetDialog()->GetContentsView();
  ASSERT_NE(dialog_view, nullptr);

  // Create a picture-in-picture widget that does not occlude the prompt.
  gfx::Rect prompt_widget_bounds =
      dialog_view->GetWidget()->GetWindowBoundsInScreen();
  gfx::Rect non_occluding_bounds =
      gfx::Rect(prompt_widget_bounds.right() + 1, 0, 100, 100);
  views::Widget::InitParams init_params(
      views::Widget::InitParams::NATIVE_WIDGET_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW);
  init_params.ownership = views::Widget::InitParams::CLIENT_OWNS_WIDGET;
  init_params.bounds = non_occluding_bounds;
  auto pip_widget = std::make_unique<views::Widget>(std::move(init_params));
  pip_widget->Show();
  PictureInPictureWindowManager::GetInstance()
      ->GetOcclusionTracker()
      ->OnPictureInPictureWidgetOpened(pip_widget.get());

  // The prompt should be enabled, as it's not occluded.
  EXPECT_TRUE(dialog_view->GetEnabled());

  // Move the picture-in-picture window to occlude the prompt.
  pip_widget->SetBounds(prompt_widget_bounds);

  // The prompt should be disabled. We may need to wait for that to happen.
  if (dialog_view->GetEnabled()) {
    base::RunLoop wait_loop;
    auto subscription =
        dialog_view->AddEnabledChangedCallback(wait_loop.QuitClosure());
    wait_loop.Run();
  }
  EXPECT_FALSE(dialog_view->GetEnabled());

  // Move the picture-in-picture window to no longer occlude the prompt.
  pip_widget->SetBounds(non_occluding_bounds);

  // The prompt should be enabled again. We may need to wait for that to happen.
  if (!dialog_view->GetEnabled()) {
    base::RunLoop wait_loop;
    auto subscription =
        dialog_view->AddEnabledChangedCallback(wait_loop.QuitClosure());
    wait_loop.Run();
  }
  EXPECT_TRUE(dialog_view->GetEnabled());
}

// Helper methods shared by FedCmBrowserTest and
// FedCmAccountSelectionViewPopupTest.
class FedCmMixin {
 public:
  // In a bubble view. If `requires_disclosure` is true, the account requires
  // disclosure text, e.g. because it is a new account. `login_state` is the
  // login state that the browser trusts, e.g. `LoginState::kSignIn` for a
  // returning account. `iframe_for_display` is the iframe's origin that the
  // FedCM UI shows, if any.
  void ShowAccounts(BrowserWindowInterface* browser,
                    bool requires_disclosure = false,
                    LoginState login_state = LoginState::kSignUp,
                    const std::u16string& iframe_for_display = u"") {
    delegate_ = std::make_unique<FakeDelegate>(
        browser->GetActiveTabInterface()->GetContents());
    account_selection_view_ = std::make_unique<FedCmAccountSelectionView>(
        delegate_.get(), browser->GetActiveTabInterface());

    idps_ = {base::MakeRefCounted<content::IdentityProviderData>(
        "idp-example.com", content::IdentityProviderMetadata(),
        content::ClientMetadata(GURL(), GURL(), GURL(), gfx::Image()),
        blink::mojom::RpContext::kSignIn, /*format=*/std::nullopt,
        kDefaultDisclosureFields,
        /*has_login_status_mismatch=*/false)};
    accounts_ = {base::MakeRefCounted<Account>(
        "id", "display_identifier", "display_name", "email", "name",
        "given_name", GURL(), "phone", "username",
        /*potentially_approved_origin_hashes=*/std::vector<std::string>(),
        /*login_hints=*/std::vector<std::string>(),
        /*domain_hints=*/std::vector<std::string>(),
        /*labels=*/std::vector<std::string>(),
        /*idp_claimed_login_state=*/std::nullopt,
        /*browser_trusted_login_state=*/login_state)};
    accounts_[0]->identity_provider = idps_[0];
    if (requires_disclosure) {
      accounts_[0]->fields = idps_[0]->disclosure_fields;
    }
    account_selection_view_->Show(
        content::RelyingPartyData(u"rp-example.com", iframe_for_display), idps_,
        accounts_, blink::mojom::RpMode::kPassive,
        /*new_accounts=*/std::vector<IdentityRequestAccountPtr>());
  }

  void Reset() {
    account_selection_view_.reset();
    delegate_.reset();
  }

  std::unique_ptr<FakeDelegate> delegate_;
  std::vector<IdentityProviderDataPtr> idps_;
  std::vector<IdentityRequestAccountPtr> accounts_;
  std::unique_ptr<FedCmAccountSelectionView> account_selection_view_;
};

// These are normal browser tests. Add more of these.
class FedCmBrowserTest : public InProcessBrowserTest, public FedCmMixin {
 public:
  void ShowModalLoadingDialog() {
    delegate_ = std::make_unique<FakeDelegate>(
        browser()->GetActiveTabInterface()->GetContents());
    account_selection_view_ = std::make_unique<FedCmAccountSelectionView>(
        delegate_.get(), browser()->GetActiveTabInterface());
    account_selection_view_->ShowLoadingDialog(
        content::RelyingPartyData(u"rp-example.com",
                                  /*iframe_for_display=*/u""),
        "idp_etld_plus_one.com", blink::mojom::RpContext::kSignIn,
        blink::mojom::RpMode::kActive);
  }
};

class FedCmActorBrowserTest : public FedCmBrowserTest {
 public:
  void SetUpOnMainThread() override {
    FedCmBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

  void TearDownOnMainThread() override {
    Reset();
    FedCmBrowserTest::TearDownOnMainThread();
  }

  // Starts an actor task that does nothing meaningful. It just puts the tab
  // under the control of the actor framework.
  void StartTask(tabs::TabInterface* task_tab) {
    actor::ActorKeyedService* actor_keyed_service =
        actor::ActorKeyedService::Get(GetProfile());
    actor::TaskId task_id = actor_keyed_service->CreateTask(
        actor::TestTaskSourceInfo(), actor::NoEnterprisePolicyChecker());
    actor::ActorTask* task = actor_keyed_service->GetTask(task_id);

    base::test::TestFuture<actor::mojom::ActionResultPtr> add_tab_result;
    task->AddActorSurface(
        actor::ActorSurfaceHandle::From(task_tab->GetHandle()),
        /*stop_task_on_detach=*/false, add_tab_result.GetCallback());
    actor::ExpectOkResult(*add_tab_result.Get());
  }

  // Have the given tab trigger a continuation popup that we expect to not be
  // created until the task tab is activated.
  base::test::TestFuture<content::WebContents*> TriggerWithheldPopup(
      tabs::TabInterface* source_tab,
      const GURL& popup_url) {
    delegate_ = std::make_unique<FakeDelegate>(source_tab->GetContents());
    account_selection_view_ = std::make_unique<FedCmAccountSelectionView>(
        delegate_.get(), source_tab);

    base::test::TestFuture<content::WebContents*> future_popup_contents;
    content::WebContents* synchronous_contents =
        account_selection_view_->ShowModalDialog(
            popup_url, blink::mojom::RpMode::kPassive,
            future_popup_contents.GetCallback());
    EXPECT_FALSE(synchronous_contents);
    return future_popup_contents;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      features::kFedCmEmbedderInitiatedLogin};
};

IN_PROC_BROWSER_TEST_F(FedCmActorBrowserTest,
                       BackgroundActorTaskWithholdsPopup) {
  const GURL task_url =
      embedded_https_test_server().GetURL("a.com", "/title1.html");
  const GURL popup_url =
      embedded_https_test_server().GetURL("b.com", "/title2.html");
  const GURL other_url =
      embedded_https_test_server().GetURL("c.com", "/title3.html");

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), task_url));

  tabs::TabInterface* tab = browser()->GetActiveTabInterface();
  StartTask(tab);

  // Open a new unrelated tab in the foreground.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), other_url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  base::test::TestFuture<content::WebContents*> future_popup_contents =
      TriggerWithheldPopup(tab, popup_url);

  // Now reactivate the tab with the task. This should create the popup.
  content::WebContents* tab_contents = tab->GetContents();
  tab_contents->GetDelegate()->ActivateContents(tab_contents);

  content::WebContents* popup_contents = future_popup_contents.Get();
  ASSERT_TRUE(popup_contents);
  EXPECT_TRUE(content::WaitForLoadStop(popup_contents));
  EXPECT_EQ(popup_contents->GetLastCommittedURL(), popup_url);
}

IN_PROC_BROWSER_TEST_F(FedCmActorBrowserTest,
                       FullscreenActorTaskDoesNotWithholdPopup) {
  const GURL task_url =
      embedded_https_test_server().GetURL("a.com", "/title1.html");
  const GURL popup_url =
      embedded_https_test_server().GetURL("b.com", "/title2.html");
  const GURL other_url =
      embedded_https_test_server().GetURL("c.com", "/title3.html");

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), task_url));

  tabs::TabInterface* tab = browser()->GetActiveTabInterface();
  StartTask(tab);

  // Open a new unrelated tab in the foreground.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), other_url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  // Enter fullscreen mode.
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ASSERT_TRUE(browser()->GetWindow()->IsFullscreen());

  // Now call ShowModalDialog. It should not be withheld because we are in
  // fullscreen.
  delegate_ = std::make_unique<FakeDelegate>(tab->GetContents());
  account_selection_view_ =
      std::make_unique<FedCmAccountSelectionView>(delegate_.get(), tab);

  base::test::TestFuture<content::WebContents*> future_popup_contents;
  content::WebContents* synchronous_contents =
      account_selection_view_->ShowModalDialog(
          popup_url, blink::mojom::RpMode::kPassive,
          future_popup_contents.GetCallback());

  // In fullscreen, it should NOT be withheld.
  EXPECT_TRUE(synchronous_contents);

  // Clean up: exit fullscreen.
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
}

// Similar to `BackgroundActorTaskWithholdsPopup`, but we have the task tab
// create an intermediate tab/popup and then that triggers the continuation
// popup. We should still attribute the continuation popup to a backgrounded
// task.
IN_PROC_BROWSER_TEST_F(FedCmActorBrowserTest,
                       BackgroundTaskWithIntermediatePopup) {
  const GURL task_url =
      embedded_https_test_server().GetURL("a.com", "/title1.html");
  const GURL popup_url =
      embedded_https_test_server().GetURL("b.com", "/title2.html");
  const GURL other_url =
      embedded_https_test_server().GetURL("c.com", "/title3.html");

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), task_url));
  tabs::TabInterface* task_tab = browser()->GetActiveTabInterface();

  // Realistically, the window.open would occur during the task, but for ease of
  // testing, we set up the opener relationship now.
  tabs::TabInterface* source_tab = [&]() {
    content::WebContentsAddedObserver web_contents_added_observer;
    EXPECT_TRUE(content::ExecJs(task_tab->GetContents(),
                                "window.open('/simple.html');"));
    content::WebContents* source_contents =
        web_contents_added_observer.GetWebContents();
    EXPECT_TRUE(source_contents);
    return tabs::TabInterface::GetFromContents(source_contents);
  }();

  StartTask(task_tab);

  // Open a new unrelated tab in the foreground.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), other_url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  base::test::TestFuture<content::WebContents*> future_popup_contents =
      TriggerWithheldPopup(source_tab, popup_url);

  // Now reactivate the tab with the task. This should create the popup.
  content::WebContents* task_tab_contents = task_tab->GetContents();
  task_tab_contents->GetDelegate()->ActivateContents(task_tab_contents);

  content::WebContents* popup_contents = future_popup_contents.Get();
  ASSERT_TRUE(popup_contents);
  EXPECT_TRUE(content::WaitForLoadStop(popup_contents));
  EXPECT_EQ(popup_contents->GetLastCommittedURL(), popup_url);
}

IN_PROC_BROWSER_TEST_F(FedCmBrowserTest, InputDisabledForModalDialog) {
  // Check that input is enabled by default.
  EXPECT_FALSE(browser()
                   ->GetActiveTabInterface()
                   ->GetContents()
                   ->ShouldIgnoreInputEventsForTesting());

  // Show a modal dialog.
  ShowModalLoadingDialog();

  // Now input should be disabled.
  EXPECT_TRUE(browser()
                  ->GetActiveTabInterface()
                  ->GetContents()
                  ->ShouldIgnoreInputEventsForTesting());

  // If we make a new tab input should be enabled.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL("about:blank"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  EXPECT_FALSE(browser()
                   ->GetActiveTabInterface()
                   ->GetContents()
                   ->ShouldIgnoreInputEventsForTesting());

  // If we switch to original tab input should be disabled.
  browser()->GetTabStripModel()->ActivateTabAt(/*index=*/0);
  EXPECT_TRUE(browser()
                  ->GetActiveTabInterface()
                  ->GetContents()
                  ->ShouldIgnoreInputEventsForTesting());

  // If we close the dialog input should be enabled.
  account_selection_view_.reset();
  EXPECT_FALSE(browser()
                   ->GetActiveTabInterface()
                   ->GetContents()
                   ->ShouldIgnoreInputEventsForTesting());
}

IN_PROC_BROWSER_TEST_F(FedCmBrowserTest, InputEnabledForBubbleDialog) {
  // Check that input is enabled by default.
  EXPECT_FALSE(browser()
                   ->GetActiveTabInterface()
                   ->GetContents()
                   ->ShouldIgnoreInputEventsForTesting());

  // Show a bubble dialog.
  ShowAccounts(browser());

  // Check that input is still enabled.
  EXPECT_FALSE(browser()
                   ->GetActiveTabInterface()
                   ->GetContents()
                   ->ShouldIgnoreInputEventsForTesting());
}

class FedCmRedirectCookieBrowserTest : public FedCmBrowserTest {
 public:
  FedCmRedirectCookieBrowserTest() {
    feature_list_.InitAndEnableFeature(features::kFedCmOpaqueInitiatorOrigin);
  }

  void SetUpOnMainThread() override {
    FedCmBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

  void TearDownOnMainThread() override {
    Reset();
    FedCmBrowserTest::TearDownOnMainThread();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Verifies the intended side effects of setting an opaque `initiator_origin` on
// `FedCmModalDialogView` popup loads: the IdP's own `SameSite=Strict` cookie is
// excluded on the popup's initial request and `Sec-Fetch-Site` is `cross-site`.
IN_PROC_BROWSER_TEST_F(
    FedCmRedirectCookieBrowserTest,
    ShowModalDialogExcludesSameSiteStrictCookiesOnInitialRequest) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_https_test_server().GetURL(
                     "a.com",
                     "/set-cookie?strict_cookie=1;SameSite=Strict;Secure"
                     "&lax_cookie=1;SameSite=Lax;Secure")));

  tabs::TabInterface* tab = browser()->GetActiveTabInterface();
  delegate_ = std::make_unique<FakeDelegate>(tab->GetContents());
  account_selection_view_ =
      std::make_unique<FedCmAccountSelectionView>(delegate_.get(), tab);

  const GURL target_url = embedded_https_test_server().GetURL(
      "a.com", "/echoheader?Cookie&Sec-Fetch-Site");

  content::TestNavigationObserver nav_observer(target_url);
  nav_observer.StartWatchingNewWebContents();

  content::WebContents* popup_contents =
      account_selection_view_->ShowModalDialog(
          target_url, blink::mojom::RpMode::kPassive, base::DoNothing());
  ASSERT_TRUE(popup_contents);

  nav_observer.Wait();
  ASSERT_TRUE(nav_observer.last_navigation_succeeded());
  EXPECT_EQ("lax_cookie=1\ncross-site",
            content::EvalJs(popup_contents, "document.body.innerText"));
  ASSERT_TRUE(nav_observer.last_initiator_origin().has_value());
  EXPECT_TRUE(nav_observer.last_initiator_origin()->opaque());
}

// Regression test for https://crbug.com/415848455: `FedCmModalDialogView` popup
// loads must set an opaque `initiator_origin` so a 301 redirect does not attach
// `SameSite=Strict` cookies of the redirect target.
IN_PROC_BROWSER_TEST_F(FedCmRedirectCookieBrowserTest,
                       ShowModalDialogExcludesSameSiteStrictCookiesOnRedirect) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_https_test_server().GetURL(
                     "b.com",
                     "/set-cookie?strict_cookie=1;SameSite=Strict;Secure"
                     "&lax_cookie=1;SameSite=Lax;Secure")));

  tabs::TabInterface* tab = browser()->GetActiveTabInterface();
  delegate_ = std::make_unique<FakeDelegate>(tab->GetContents());
  account_selection_view_ =
      std::make_unique<FedCmAccountSelectionView>(delegate_.get(), tab);

  const GURL target_url = embedded_https_test_server().GetURL(
      "b.com", "/echoheader?Cookie&Sec-Fetch-Site");
  const GURL redirect_url = embedded_https_test_server().GetURL(
      "a.com", "/server-redirect-301?" + target_url.spec());

  content::TestNavigationObserver nav_observer(target_url);
  nav_observer.StartWatchingNewWebContents();

  content::WebContents* popup_contents =
      account_selection_view_->ShowModalDialog(
          redirect_url, blink::mojom::RpMode::kPassive, base::DoNothing());
  ASSERT_TRUE(popup_contents);

  nav_observer.Wait();
  ASSERT_TRUE(nav_observer.last_navigation_succeeded());
  EXPECT_EQ("lax_cookie=1\ncross-site",
            content::EvalJs(popup_contents, "document.body.innerText"));
  ASSERT_TRUE(nav_observer.last_initiator_origin().has_value());
  EXPECT_TRUE(nav_observer.last_initiator_origin()->opaque());
}

// Verifies that `FedCmAccountSelectionView::ShowUrl()` excludes
// `SameSite=Strict` cookies and sends `Sec-Fetch-Site: cross-site` on the
// initial link request while preserving `PAGE_TRANSITION_TYPED`.
IN_PROC_BROWSER_TEST_F(FedCmRedirectCookieBrowserTest,
                       ShowUrlExcludesSameSiteStrictCookiesOnInitialRequest) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_https_test_server().GetURL(
                     "a.com",
                     "/set-cookie?strict_cookie=1;SameSite=Strict;Secure"
                     "&lax_cookie=1;SameSite=Lax;Secure")));

  tabs::TabInterface* tab = browser()->GetActiveTabInterface();
  delegate_ = std::make_unique<FakeDelegate>(tab->GetContents());
  account_selection_view_ =
      std::make_unique<FedCmAccountSelectionView>(delegate_.get(), tab);

  const GURL target_url = embedded_https_test_server().GetURL(
      "a.com", "/echoheader?Cookie&Sec-Fetch-Site");

  content::WebContentsAddedObserver new_contents_observer;
  content::TestNavigationObserver nav_observer(target_url);
  nav_observer.StartWatchingNewWebContents();

  account_selection_view_->ShowUrl(
      content::IdentityRequestDialogController::LinkType::PRIVACY_POLICY,
      target_url);

  content::WebContents* link_contents = new_contents_observer.GetWebContents();
  ASSERT_TRUE(link_contents);
  nav_observer.Wait();
  ASSERT_TRUE(nav_observer.last_navigation_succeeded());
  EXPECT_EQ("lax_cookie=1\ncross-site",
            content::EvalJs(link_contents, "document.body.innerText"));
  ASSERT_TRUE(nav_observer.last_initiator_origin().has_value());
  EXPECT_TRUE(nav_observer.last_initiator_origin()->opaque());
  ASSERT_TRUE(link_contents->GetController().GetLastCommittedEntry());
  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(link_contents->GetController()
                                               .GetLastCommittedEntry()
                                               ->GetTransitionType(),
                                           ui::PAGE_TRANSITION_TYPED));
}

// Regression test for https://crbug.com/415848455: `FedCmAccountSelectionView`
// link tabs opened via `ShowUrl()` must set an opaque `initiator_origin` so a
// 301 redirect does not attach `SameSite=Strict` cookies of the redirect
// target.
IN_PROC_BROWSER_TEST_F(FedCmRedirectCookieBrowserTest,
                       ShowUrlExcludesSameSiteStrictCookiesOnRedirect) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_https_test_server().GetURL(
                     "b.com",
                     "/set-cookie?strict_cookie=1;SameSite=Strict;Secure"
                     "&lax_cookie=1;SameSite=Lax;Secure")));

  tabs::TabInterface* tab = browser()->GetActiveTabInterface();
  delegate_ = std::make_unique<FakeDelegate>(tab->GetContents());
  account_selection_view_ =
      std::make_unique<FedCmAccountSelectionView>(delegate_.get(), tab);

  const GURL target_url = embedded_https_test_server().GetURL(
      "b.com", "/echoheader?Cookie&Sec-Fetch-Site");
  const GURL redirect_url = embedded_https_test_server().GetURL(
      "a.com", "/server-redirect-301?" + target_url.spec());

  content::WebContentsAddedObserver new_contents_observer;
  content::TestNavigationObserver nav_observer(target_url);
  nav_observer.StartWatchingNewWebContents();

  account_selection_view_->ShowUrl(
      content::IdentityRequestDialogController::LinkType::PRIVACY_POLICY,
      redirect_url);

  content::WebContents* link_contents = new_contents_observer.GetWebContents();
  ASSERT_TRUE(link_contents);
  nav_observer.Wait();
  ASSERT_TRUE(nav_observer.last_navigation_succeeded());
  EXPECT_EQ("lax_cookie=1\ncross-site",
            content::EvalJs(link_contents, "document.body.innerText"));
  ASSERT_TRUE(nav_observer.last_initiator_origin().has_value());
  EXPECT_TRUE(nav_observer.last_initiator_origin()->opaque());
}

IN_PROC_BROWSER_TEST_F(FedCmRedirectCookieBrowserTest,
                       ShowUrlIgnoresNonHttpOrHttpsUrls) {
  tabs::TabInterface* tab = browser()->GetActiveTabInterface();
  delegate_ = std::make_unique<FakeDelegate>(tab->GetContents());
  account_selection_view_ =
      std::make_unique<FedCmAccountSelectionView>(delegate_.get(), tab);

  const int initial_tab_count = browser()->GetTabStripModel()->count();
  account_selection_view_->ShowUrl(
      content::IdentityRequestDialogController::LinkType::PRIVACY_POLICY,
      GURL("chrome://settings"));
  account_selection_view_->ShowUrl(
      content::IdentityRequestDialogController::LinkType::TERMS_OF_SERVICE,
      GURL("invalid"));
  EXPECT_EQ(initial_tab_count, browser()->GetTabStripModel()->count());
}

class FedCmRedirectCookieKillswitchBrowserTest : public FedCmBrowserTest {
 public:
  FedCmRedirectCookieKillswitchBrowserTest() {
    feature_list_.InitAndDisableFeature(features::kFedCmOpaqueInitiatorOrigin);
  }

  void SetUpOnMainThread() override {
    FedCmBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

  void TearDownOnMainThread() override {
    Reset();
    FedCmBrowserTest::TearDownOnMainThread();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Verifies that disabling `kFedCmOpaqueInitiatorOrigin` restores the legacy
// behavior (`initiator_origin` unset, `SameSite=Strict` cookies attached, and
// `Sec-Fetch-Site: none`) for both `FedCmModalDialogView` popups and
// `FedCmAccountSelectionView::ShowUrl()` link tabs.
IN_PROC_BROWSER_TEST_F(FedCmRedirectCookieKillswitchBrowserTest,
                       DisabledKillswitchLeavesInitiatorOriginUnset) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_https_test_server().GetURL(
                     "a.com",
                     "/set-cookie?strict_cookie=1;SameSite=Strict;Secure"
                     "&lax_cookie=1;SameSite=Lax;Secure")));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_https_test_server().GetURL("b.com", "/title1.html")));

  tabs::TabInterface* tab = browser()->GetActiveTabInterface();
  delegate_ = std::make_unique<FakeDelegate>(tab->GetContents());
  account_selection_view_ =
      std::make_unique<FedCmAccountSelectionView>(delegate_.get(), tab);

  const GURL target_url = embedded_https_test_server().GetURL(
      "a.com", "/echoheader?Cookie&Sec-Fetch-Site");

  {
    content::TestNavigationObserver nav_observer(target_url);
    nav_observer.StartWatchingNewWebContents();

    content::WebContents* popup_contents =
        account_selection_view_->ShowModalDialog(
            target_url, blink::mojom::RpMode::kPassive, base::DoNothing());
    ASSERT_TRUE(popup_contents);

    nav_observer.Wait();
    ASSERT_TRUE(nav_observer.last_navigation_succeeded());
    EXPECT_FALSE(nav_observer.last_initiator_origin().has_value());
    EXPECT_EQ("strict_cookie=1; lax_cookie=1\nnone",
              content::EvalJs(popup_contents, "document.body.innerText"));
  }

  {
    content::WebContentsAddedObserver new_contents_observer;
    content::TestNavigationObserver nav_observer(target_url);
    nav_observer.StartWatchingNewWebContents();

    account_selection_view_->ShowUrl(
        content::IdentityRequestDialogController::LinkType::PRIVACY_POLICY,
        target_url);

    content::WebContents* link_contents =
        new_contents_observer.GetWebContents();
    ASSERT_TRUE(link_contents);
    nav_observer.Wait();
    ASSERT_TRUE(nav_observer.last_navigation_succeeded());
    EXPECT_FALSE(nav_observer.last_initiator_origin().has_value());
    EXPECT_EQ("strict_cookie=1; lax_cookie=1\nnone",
              content::EvalJs(link_contents, "document.body.innerText"));
    ASSERT_TRUE(link_contents->GetController().GetLastCommittedEntry());
    EXPECT_TRUE(ui::PageTransitionCoreTypeIs(link_contents->GetController()
                                                 .GetLastCommittedEntry()
                                                 ->GetTransitionType(),
                                             ui::PAGE_TRANSITION_TYPED));
  }
}

class FedCmAmbientBubbleBrowserTest : public FedCmBrowserTest {
 public:
  void SetUpOnMainThread() override {
    FedCmBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

  void TearDownOnMainThread() override {
    Reset();
    FedCmBrowserTest::TearDownOnMainThread();
  }

 protected:
  // Shows a returning account, whose ambient bubble opens right away, and
  // returns the bubble's widget once it is shown. `iframe_for_display` is the
  // iframe's origin that the regular FedCM UI shows, if any.
  views::Widget* ShowAmbientBubbleForReturningAccount(
      const std::u16string& iframe_for_display) {
    views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey{},
                                         "AmbientLoginPermissionBubbleView");
    ShowAccounts(browser(), /*requires_disclosure=*/false, LoginState::kSignIn,
                 iframe_for_display);
    return waiter.WaitIfNeededAndGet();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      features::kFedCmAmbientBubble};
};

// Tests that accepting the ambient bubble for an account that requires
// disclosure text shows the disclosure text in the modal dialog.
IN_PROC_BROWSER_TEST_F(FedCmAmbientBubbleBrowserTest,
                       AcceptingBubbleForNewAccountShowsModalDialog) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_https_test_server().GetURL("rp.example", "/title1.html")));
  content::WebContents* web_contents =
      browser()->GetActiveTabInterface()->GetContents();
  // Accept the ambient bubble as soon as it is shown.
  permissions::PermissionRequestManager::FromWebContents(web_contents)
      ->set_auto_response_for_test(
          permissions::PermissionRequestManager::ACCEPT_ALL);

  ShowAccounts(browser(), /*requires_disclosure=*/true);
  EXPECT_FALSE(account_selection_view_->GetDialogWidget());

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return account_selection_view_->IsDialogWidgetVisible(); }));
  // Unlike the bubble dialog, the modal dialog disables input to the page.
  EXPECT_TRUE(web_contents->ShouldIgnoreInputEventsForTesting());

  // Run the tasks posted while the modal dialog was shown, e.g. the one that
  // announces the disclosure text to screen readers.
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_TRUE(account_selection_view_->IsDialogWidgetVisible());
}

// Tests that the ambient bubble's title shows the iframe's origin if the
// regular FedCM UI shows it, i.e. if the identity provider asks for it.
IN_PROC_BROWSER_TEST_F(FedCmAmbientBubbleBrowserTest, TitleShowsIframeOrigin) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_https_test_server().GetURL("a.com", "/title1.html")));

  views::Widget* bubble = ShowAmbientBubbleForReturningAccount(
      /*iframe_for_display=*/u"iframe.example");
  ASSERT_TRUE(bubble);
  EXPECT_EQ(
      bubble->widget_delegate()->GetWindowTitle(),
      l10n_util::GetStringFUTF16(IDS_WEBAUTHN_SIGN_IN_TO_WEBSITE_DIALOG_TITLE,
                                 u"iframe.example"));
}

// Tests that the ambient bubble's title doesn't show any origin if the regular
// FedCM UI doesn't show the iframe's origin.
IN_PROC_BROWSER_TEST_F(FedCmAmbientBubbleBrowserTest,
                       TitleDoesNotShowOriginWithoutIframeOrigin) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_https_test_server().GetURL("a.com", "/title1.html")));

  views::Widget* bubble =
      ShowAmbientBubbleForReturningAccount(/*iframe_for_display=*/u"");
  ASSERT_TRUE(bubble);
  EXPECT_EQ(bubble->widget_delegate()->GetWindowTitle(),
            l10n_util::GetStringUTF16(IDS_AMBIENT_LOGIN_TITLE));
}

class FedCmIdpLinksBrowserTest : public FedCmBrowserTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    FedCmBrowserTest::SetUpCommandLine(command_line);
    // Lets the test select an account right after a dialog is shown.
    command_line->AppendSwitch(
        views::switches::kDisableInputEventActivationProtectionForTesting);
  }

  void TearDownOnMainThread() override {
    Reset();
    FedCmBrowserTest::TearDownOnMainThread();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_{features::kFedCmIdpLinks};
};

// Tests that selecting an account that requires disclosure text in the bubble
// replaces the bubble with the modal dialog on the request permission sheet.
IN_PROC_BROWSER_TEST_F(FedCmIdpLinksBrowserTest,
                       SelectingNewAccountInBubbleShowsModalDialog) {
  content::WebContents* web_contents =
      browser()->GetActiveTabInterface()->GetContents();
  ShowAccounts(browser(), /*requires_disclosure=*/true);
  base::test::TestFuture<void> account_selected;
  delegate_->SetAccountSelectedCallback(account_selected.GetCallback());
  ASSERT_TRUE(account_selection_view_->IsDialogWidgetVisible());
  EXPECT_FALSE(web_contents->ShouldIgnoreInputEventsForTesting());

  const ui::MouseEvent event(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), base::TimeTicks::Now(),
                             ui::EF_LEFT_MOUSE_BUTTON, 0);
  EXPECT_TRUE(account_selection_view_->OnAccountSelected(accounts_[0], event));
  EXPECT_TRUE(account_selection_view_->IsDialogWidgetVisible());
  // Unlike the bubble dialog, the modal dialog disables input to the page.
  EXPECT_TRUE(web_contents->ShouldIgnoreInputEventsForTesting());
  // The flow continues in the modal dialog, so the account isn't selected yet.
  EXPECT_FALSE(account_selected.IsReady());

  // Run the tasks posted while the modal dialog was shown, e.g. the one that
  // announces the disclosure text to screen readers.
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_TRUE(account_selection_view_->IsDialogWidgetVisible());

  // The modal dialog is on the request permission sheet, so continuing there
  // selects the account.
  EXPECT_TRUE(account_selection_view_->OnAccountSelected(accounts_[0], event));
  EXPECT_TRUE(account_selected.IsReady());
}

// Tests that clicks on the RP's and the identity provider's links in the modal
// dialog that replaced the bubble each record their own histogram. The test
// calls `OnLinkClicked()`, which the links call when clicked;
// `AccountSelectionModalViewIdpLinksTest.ClickIdpLinks` clicks the links
// themselves.
IN_PROC_BROWSER_TEST_F(FedCmIdpLinksBrowserTest, LinkClicksAreRecorded) {
  ShowAccounts(browser(), /*requires_disclosure=*/true);
  content::ClientMetadata& client_metadata = idps_[0]->client_metadata;
  client_metadata.privacy_policy_url = GURL("https://rp-example.com/privacy");
  client_metadata.terms_of_service_url = GURL("https://rp-example.com/terms");
  content::IdentityProviderMetadata& metadata = idps_[0]->idp_metadata;
  metadata.account_management_url = GURL("https://idp-example.com/account");
  metadata.privacy_policy_url = GURL("https://idp-example.com/privacy");
  metadata.terms_of_service_url = GURL("https://idp-example.com/terms");
  const ui::MouseEvent event(ui::EventType::kMousePressed, gfx::PointF(),
                             gfx::PointF(), base::TimeTicks::Now(),
                             ui::EF_LEFT_MOUSE_BUTTON, 0);
  ASSERT_TRUE(account_selection_view_->OnAccountSelected(accounts_[0], event));

  using LinkType = content::IdentityRequestDialogController::LinkType;
  struct LinkExpectation {
    LinkType link_type;
    GURL url;
    const char* histogram;
  };
  const LinkExpectation expectations[] = {
      {LinkType::PRIVACY_POLICY, client_metadata.privacy_policy_url,
       "Blink.FedCm.SignUp.PrivacyPolicyClicked"},
      {LinkType::TERMS_OF_SERVICE, client_metadata.terms_of_service_url,
       "Blink.FedCm.SignUp.TermsOfServiceClicked"},
      {LinkType::IDP_ACCOUNT_MANAGEMENT, metadata.account_management_url,
       "Blink.FedCm.SignUp.IdpAccountManagementClicked"},
      {LinkType::IDP_PRIVACY_POLICY, metadata.privacy_policy_url,
       "Blink.FedCm.SignUp.IdpPrivacyPolicyClicked"},
      {LinkType::IDP_TERMS_OF_SERVICE, metadata.terms_of_service_url,
       "Blink.FedCm.SignUp.IdpTermsOfServiceClicked"},
  };
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  const int rp_tab_index = tab_strip_model->active_index();
  for (const auto& expectation : expectations) {
    base::HistogramTester histogram_tester;
    account_selection_view_->OnLinkClicked(expectation.link_type,
                                           expectation.url, event);
    histogram_tester.ExpectUniqueSample(expectation.histogram, true, 1);
    EXPECT_EQ(
        histogram_tester.GetTotalCountsForPrefix("Blink.FedCm.SignUp.").size(),
        1u);
    tab_strip_model->ActivateTabAt(rp_tab_index);
  }
}

class FedCmAccountSelectionViewPopupTest : public PopupTestBase,
                                           public FedCmMixin {};

IN_PROC_BROWSER_TEST_F(FedCmAccountSelectionViewPopupTest,
                       CanFitInWebContents) {
  // Normal size popup should work fine.
  {
    BrowserWindowInterface* popup = OpenPopup(
        browser(), "open('.', '', 'left=0,top=0,width=1000,height=1000')");
    ShowAccounts(popup);
    EXPECT_TRUE(account_selection_view_->CanFitInWebContents());

    auto* bubble = static_cast<AccountSelectionBubbleView*>(
        account_selection_view_->account_selection_view());
    EXPECT_TRUE(
        popup->GetActiveTabInterface()->GetContents()->GetViewBounds().Contains(
            bubble->GetBubbleBounds(gfx::Rect())));
    Reset();
  }

  // Too small vertically. Popups have a minimum vertical height so the actual
  // height will be larger, but that's still too small.
  {
    BrowserWindowInterface* popup = OpenPopup(
        browser(), "open('.', '', 'left=0,top=0,width=1000,height=10')");
    ShowAccounts(popup);
    EXPECT_FALSE(account_selection_view_->CanFitInWebContents());
    Reset();
  }

  // Too small horizontally.
  {
    BrowserWindowInterface* popup = OpenPopup(
        browser(), "open('.', '', 'left=0,top=0,width=10,height=1000')");
    ShowAccounts(popup);
    EXPECT_FALSE(account_selection_view_->CanFitInWebContents());
    Reset();
  }

  // Too small in both directions.
  {
    BrowserWindowInterface* popup = OpenPopup(
        browser(), "open('.', '', 'left=0,top=0,width=10,height=10')");
    ShowAccounts(popup);
    EXPECT_FALSE(account_selection_view_->CanFitInWebContents());
    Reset();
  }
}

}  // namespace webid
