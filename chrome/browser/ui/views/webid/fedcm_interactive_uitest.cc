// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// This class runs CUJ tests for fedCM. Normally fedCM is invoked by javascript
// from webpages, and requires communication with multiple remote endpoints.
// This test suite does not do any of that at the moment.

#include <functional>

#include "base/check.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/test_timeouts.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/webid/account_selection_view_test_base.h"
#include "chrome/browser/ui/views/webid/fake_delegate.h"
#include "chrome/browser/ui/views/webid/fedcm_account_selection_view_desktop.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/webid/identity_request_dialog_controller.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/scoped_accessibility_mode_override.h"
#include "ui/accessibility/ax_mode.h"
#include "ui/accessibility/ax_role_properties.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/interaction/interactive_test.h"
#include "ui/views/interaction/widget_focus_observer.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "url/url_constants.h"

namespace webid {
namespace {

class FedCmCUJTest : public InteractiveBrowserTest {
 public:
  void SetUp() override {
    ASSERT_TRUE(embedded_test_server()->InitializeAndListen());
    InteractiveBrowserTest::SetUp();
  }

  void SetUpOnMainThread() override {
    InteractiveBrowserTest::SetUpOnMainThread();
    embedded_test_server()->StartAcceptingConnections();
  }

  auto OpenAccounts(blink::mojom::RpMode mode) {
    return Do([this, mode]() {
      delegate_ = std::make_unique<FakeDelegate>(
          browser()->GetActiveTabInterface()->GetContents());
      account_selection_view_ = std::make_unique<FedCmAccountSelectionView>(
          delegate_.get(), browser()->GetActiveTabInterface());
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
          /*labels=*/std::vector<std::string>())};
      accounts_[0]->identity_provider = idps_[0];
      ShowAccounts(*account_selection_view_, mode);
    });
  }

  // Opens the modal version of the account chooser.
  auto OpenAccountsModal() {
    return OpenAccounts(blink::mojom::RpMode::kActive);
  }

  // Opens the bubble version of the account chooser.
  auto OpenAccountsBubble() {
    return OpenAccounts(blink::mojom::RpMode::kPassive);
  }

  // Shows the accounts again after `OpenAccountsBubble()`, which updates the
  // existing bubble, e.g. after the IdP login status changes.
  auto ShowAccountsBubbleAgain() {
    return Do([this]() {
      ShowAccounts(*account_selection_view_, blink::mojom::RpMode::kPassive);
    });
  }

  // Opens another bubble in the active tab with a second view, e.g. after
  // `OpenAccountsBubble()` in another tab.
  auto OpenAccountsBubbleInSecondView() {
    return Do([this]() {
      second_delegate_ = std::make_unique<FakeDelegate>(
          browser()->GetActiveTabInterface()->GetContents());
      second_account_selection_view_ =
          std::make_unique<FedCmAccountSelectionView>(
              second_delegate_.get(), browser()->GetActiveTabInterface());
      ShowAccounts(*second_account_selection_view_,
                   blink::mojom::RpMode::kPassive);
    });
  }

  auto ShowTabModalUI() {
    return Do([this]() {
      tab_modal_ui_ = browser()->GetActiveTabInterface()->ShowModalUI();
    });
  }
  auto HideTabModalUI() {
    return Do([this]() { tab_modal_ui_.reset(); });
  }

  // Returns the accelerator for `command_id` in the browser window.
  ui::Accelerator GetBrowserAccelerator(int command_id) {
    ui::Accelerator accelerator;
    CHECK(BrowserView::GetBrowserViewForBrowser(browser())->GetAccelerator(
        command_id, &accelerator));
    return accelerator;
  }

  // Stores the bubble widget in `bubble_widget` once the bubble is shown.
  auto WaitForBubble(views::Widget*& bubble_widget) {
    return Steps(WaitForShow(kFedCmAccountChooserDialogAccountElementId),
                 WithView(kFedCmAccountChooserDialogAccountElementId,
                          [&bubble_widget](views::View* view) {
                            bubble_widget = view->GetWidget();
                          }));
  }

  // Gives any asynchronous activation a chance to run.
  void WaitForAsyncActivation() {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, run_loop.QuitClosure(), TestTimeouts::tiny_timeout());
    run_loop.Run();
  }

 protected:
  std::unique_ptr<FakeDelegate> delegate_;
  std::unique_ptr<FakeDelegate> second_delegate_;
  std::vector<IdentityProviderDataPtr> idps_;
  std::vector<IdentityRequestAccountPtr> accounts_;
  std::unique_ptr<FedCmAccountSelectionView> account_selection_view_;
  std::unique_ptr<FedCmAccountSelectionView> second_account_selection_view_;
  std::unique_ptr<tabs::ScopedTabModalUI> tab_modal_ui_;

 private:
  void ShowAccounts(FedCmAccountSelectionView& view,
                    blink::mojom::RpMode mode) {
    view.Show(content::RelyingPartyData(u"rp-example.com",
                                        /*iframe_for_display=*/u""),
              idps_, accounts_, mode,
              /*new_accounts=*/std::vector<IdentityRequestAccountPtr>());
  }
};

// Shows the account picker. Selects an account.
IN_PROC_BROWSER_TEST_F(FedCmCUJTest, SelectAccount) {
  RunTestSequence(OpenAccountsModal(),
                  WaitForShow(kFedCmAccountChooserDialogAccountElementId),
                  PressButton(kFedCmAccountChooserDialogAccountElementId));
}

// Shows the bubble account picker. It should hide when a modal UI is shown. It
// should re-show when the modal UI goes away.
IN_PROC_BROWSER_TEST_F(FedCmCUJTest, BubbleHidesWhenModalUIShown) {
  RunTestSequence(
      OpenAccountsBubble(),
      WaitForShow(kFedCmAccountChooserDialogAccountElementId), ShowTabModalUI(),
      WaitForHide(kFedCmAccountChooserDialogAccountElementId), HideTabModalUI(),
      WaitForShow(kFedCmAccountChooserDialogAccountElementId));
}

// The bubble is shown without taking focus. Screen readers still announce it
// because it is an alert dialog.
IN_PROC_BROWSER_TEST_F(FedCmCUJTest, BubbleIsShownInactive) {
  views::Widget* bubble_widget = nullptr;
  RunTestSequence(OpenAccountsBubble(), WaitForBubble(bubble_widget));
  WaitForAsyncActivation();

  ASSERT_TRUE(bubble_widget);
  EXPECT_TRUE(bubble_widget->IsVisible());
  EXPECT_FALSE(bubble_widget->IsActive());
  EXPECT_TRUE(
      ui::IsAlert(bubble_widget->widget_delegate()->GetAccessibleWindowRole()));
}

// Moving focus into the page, e.g. by clicking or tabbing into it, keeps the
// bubble inactive.
IN_PROC_BROWSER_TEST_F(FedCmCUJTest, FocusingPageKeepsBubbleInactive) {
  views::Widget* bubble_widget = nullptr;
  RunTestSequence(
      // Move focus out of the page, so that the page takes focus again below.
      SendAccelerator(kBrowserViewElementId,
                      GetBrowserAccelerator(IDC_FOCUS_LOCATION)),
      OpenAccountsBubble(), WaitForBubble(bubble_widget), Do([this]() {
        browser()->GetActiveTabInterface()->GetContents()->Focus();
      }));
  WaitForAsyncActivation();

  ASSERT_TRUE(bubble_widget);
  EXPECT_FALSE(bubble_widget->IsActive());
}

// Showing the bubble again, e.g. after another tab-modal UI goes away, keeps it
// inactive.
IN_PROC_BROWSER_TEST_F(FedCmCUJTest, BubbleStaysInactiveWhenShownAgain) {
  views::Widget* bubble_widget = nullptr;
  RunTestSequence(
      OpenAccountsBubble(), WaitForBubble(bubble_widget), ShowTabModalUI(),
      WaitForHide(kFedCmAccountChooserDialogAccountElementId), HideTabModalUI(),
      WaitForShow(kFedCmAccountChooserDialogAccountElementId));
  WaitForAsyncActivation();

  ASSERT_TRUE(bubble_widget);
  EXPECT_TRUE(bubble_widget->IsVisible());
  EXPECT_FALSE(bubble_widget->IsActive());
}

// With a screen reader, showing and updating the bubble keep it inactive.
IN_PROC_BROWSER_TEST_F(FedCmCUJTest, BubbleStaysInactiveWithScreenReader) {
  content::ScopedAccessibilityModeOverride screen_reader_mode(
      ui::AXMode::kScreenReader);
  views::Widget* bubble_widget = nullptr;
  RunTestSequence(OpenAccountsBubble(), WaitForBubble(bubble_widget),
                  ShowAccountsBubbleAgain());
  WaitForAsyncActivation();

  ASSERT_TRUE(bubble_widget);
  EXPECT_FALSE(bubble_widget->IsActive());
}

// The accelerator that the bubble's description mentions focuses the bubble.
IN_PROC_BROWSER_TEST_F(FedCmCUJTest, FocusBubbleWithInactivePopupAccelerator) {
  views::Widget* bubble_widget = nullptr;
  RunTestSequence(
      ObserveState(views::test::kCurrentWidgetFocus), OpenAccountsBubble(),
      WaitForBubble(bubble_widget),
      SendAccelerator(
          kBrowserViewElementId,
          GetBrowserAccelerator(IDC_FOCUS_INACTIVE_POPUP_FOR_ACCESSIBILITY)),
      WaitForState(views::test::kCurrentWidgetFocus, std::ref(bubble_widget)));
}

// The accelerator focuses the bubble in the active tab, even if a bubble in
// another tab was anchored to the same contents view later.
IN_PROC_BROWSER_TEST_F(FedCmCUJTest,
                       FocusBubbleOfActiveTabWithInactivePopupAccelerator) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kSecondTab);
  views::Widget* bubble_widget = nullptr;
  RunTestSequence(
      ObserveState(views::test::kCurrentWidgetFocus), OpenAccountsBubble(),
      WaitForBubble(bubble_widget),
      AddInstrumentedTab(kSecondTab, GURL(url::kAboutBlankURL)),
      OpenAccountsBubbleInSecondView(),
      WaitForShow(kFedCmAccountChooserDialogAccountElementId),
      SelectTab(kTabStripElementId, 0),
      WaitForShow(kFedCmAccountChooserDialogAccountElementId),
      // Move focus to the omnibox, so that the accelerator, not the tab switch,
      // focuses the bubble.
      SendAccelerator(kBrowserViewElementId,
                      GetBrowserAccelerator(IDC_FOCUS_LOCATION)),
      WaitForState(views::test::kCurrentWidgetFocus,
                   [this]() {
                     return BrowserView::GetBrowserViewForBrowser(browser())
                         ->GetWidget();
                   }),
      Check([&]() { return !bubble_widget->IsActive(); },
            "Verify that the bubble is not active"),
      SendAccelerator(
          kBrowserViewElementId,
          GetBrowserAccelerator(IDC_FOCUS_INACTIVE_POPUP_FOR_ACCESSIBILITY)),
      WaitForState(views::test::kCurrentWidgetFocus, std::ref(bubble_widget)));
}

// Cycling pane focus from the omnibox reaches the bubble.
IN_PROC_BROWSER_TEST_F(FedCmCUJTest, FocusBubbleByCyclingPaneFocus) {
  views::Widget* bubble_widget = nullptr;
  RunTestSequence(
      ObserveState(views::test::kCurrentWidgetFocus), OpenAccountsBubble(),
      WaitForBubble(bubble_widget),
      SendAccelerator(kBrowserViewElementId,
                      GetBrowserAccelerator(IDC_FOCUS_LOCATION)),
      Check([&]() { return !bubble_widget->IsActive(); },
            "Verify that the bubble is not active"),
      SendAccelerator(kBrowserViewElementId,
                      GetBrowserAccelerator(IDC_FOCUS_NEXT_PANE)),
      WaitForState(views::test::kCurrentWidgetFocus, std::ref(bubble_widget)));
}

// TODO(https://crbug.com/387473078): Fix this on Windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_OneClickOutsideBubble DISABLED_OneClickOutsideBubble
#else
#define MAYBE_OneClickOutsideBubble OneClickOutsideBubble
#endif
// When the bubble view is showing, a single click outside the bubble should be
// received by the website.
IN_PROC_BROWSER_TEST_F(FedCmCUJTest, MAYBE_OneClickOutsideBubble) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTab);
  // chrome/test/data/button.html
  const GURL url = embedded_test_server()->GetURL("/button.html");
  const DeepQuery kPathToButton{
      "button",
  };

  RunTestSequence(
      InstrumentTab(kActiveTab), NavigateWebContents(kActiveTab, url),
      OpenAccountsBubble(),
      WaitForShow(kFedCmAccountChooserDialogAccountElementId),
      MoveMouseTo(kActiveTab, kPathToButton),
      CheckJsResult(
          kActiveTab,
          "() => document.getElementById('text').style.display == 'none'"),
      ClickMouse(),
      CheckJsResult(
          kActiveTab,
          "() => document.getElementById('text').style.display == 'block'"));
}

}  // namespace
}  // namespace webid
