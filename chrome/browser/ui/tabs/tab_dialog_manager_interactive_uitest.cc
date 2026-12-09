// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/public/tab_dialog_manager.h"

#include <memory>
#include <utility>

#include "base/location.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_timeouts.h"
#include "build/buildflag.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/contents_web_view.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "ui/base/interaction/interactive_test.h"
#include "ui/base/models/dialog_model.h"
#include "ui/views/bubble/bubble_dialog_model_host.h"
#include "ui/views/interaction/interaction_test_util_views.h"
#include "ui/views/interaction/interactive_views_test.h"
#include "ui/views/interaction/view_focus_observer.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/dialog_delegate.h"

namespace tabs {

DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kDialogViewId);

class TabDialogManagerUiTest : public InteractiveBrowserTest {
 public:
  TabDialogManagerUiTest() = default;

  TabDialogManagerUiTest(const TabDialogManagerUiTest&) = delete;
  TabDialogManagerUiTest& operator=(const TabDialogManagerUiTest&) = delete;

  void SetUpOnMainThread() override {
    InteractiveBrowserTest::SetUpOnMainThread();
#if BUILDFLAG(IS_LINUX)
    if (views::test::InteractionTestUtilSimulatorViews::IsWayland()) {
      // Activation fails on Weston but passes on Mutter, but we don't have
      // a way to detect which backend we're using.
      GTEST_SKIP()
          << "Programmatic window activation is not supported in the Weston "
             "reference implementation of Wayland used by test bots.";
    }
#endif
  }

 protected:
  std::unique_ptr<views::Widget> CreateAndShowTestDialog() {
    return CreateAndShowTestDialog(
        std::make_unique<tabs::TabDialogManager::Params>());
  }

  std::unique_ptr<views::Widget> CreateAndShowTestDialog(
      std::unique_ptr<tabs::TabDialogManager::Params> params) {
    ui::DialogModel::Builder dialog_builder;
    dialog_builder.SetInternalName("TestDialog");
    dialog_builder.AddParagraph(ui::DialogModelLabel(u"Test"), u"",
                                kDialogViewId);

    TabDialogManager* manager = GetTabDialogManager();
    CHECK(manager);

    auto model_host = views::BubbleDialogModelHost::CreateModal(
        dialog_builder.Build(), ui::mojom::ModalType::kChild);
    model_host->SetOwnershipOfNewWidget(
        views::Widget::InitParams::CLIENT_OWNS_WIDGET);

    return manager->CreateAndShowDialog(model_host.release(),
                                        std::move(params));
  }

  TabDialogManager* GetTabDialogManager() {
    TabInterface* tab_interface = browser()->GetActiveTabInterface();
    CHECK(tab_interface);
    return TabDialogManager::From(tab_interface);
  }
};

// ChromeOS does not use desktop widgets.
#if !BUILDFLAG(IS_CHROMEOS)

class TabDialogManagerDesktopWidgetUiTest : public TabDialogManagerUiTest {
 public:
  TabDialogManagerDesktopWidgetUiTest() {
    feature_list_.InitAndEnableFeature(features::kTabModalUsesDesktopWidget);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Tests that when TabModalUsesDesktopWidget is enabled, the created widget
// is a desktop widget.
IN_PROC_BROWSER_TEST_F(TabDialogManagerDesktopWidgetUiTest,
                       CreatesDesktopWidget) {
  auto widget = CreateAndShowTestDialog();
  EXPECT_TRUE(widget->GetIsDesktopWidget());
}

// TODO(crbug.com/430291260): macOS does not forward the focus to the dialog
// when the contents views::WebView is focused.
#if !BUILDFLAG(IS_MAC)
// Tests that the modal dialog is activated when the contents views::WebView
// is focused.
IN_PROC_BROWSER_TEST_F(TabDialogManagerDesktopWidgetUiTest,
                       FocusWebViewWhenModalIsShowing) {
  std::unique_ptr<views::Widget> widget;

  RunTestSequence(
      ObserveState(views::test::kCurrentWidgetFocus),
      ObserveState(
          views::test::kCurrentFocusedViewId,
          BrowserView::GetBrowserViewForBrowser(browser())->GetWidget()),
      // Focus the new tab button and check that it has focus (the new tab
      // button is a random choice, the focus can be on anything as long as it
      // is not the contents views::WebView). Note that `kCurrentFocusedViewId`
      // only tracks views::Views, so the focused element must be a views::View
      // in every toolbar configuration; this rules out the whole toolbar
      // (omnibox, avatar button, app menu button, ...), which is a single
      // WebUI surface when the WebUIToolbar feature is enabled.
      FocusElement(kNewTabButtonElementId),
      WaitForState(views::test::kCurrentFocusedViewId, kNewTabButtonElementId),
      // Show a dialog.
      Do([&]() { widget = CreateAndShowTestDialog(); }),
      // Wait for the dialog to be visible and focused.
      WaitForShow(kDialogViewId),
      WaitForState(views::test::kCurrentWidgetFocus,
                   [&]() { return widget.get(); }),
      Check([&]() { return widget->IsActive(); }, "Verify dialog is active"),

      // Activate the browser window.
      Do([&]() { browser()->GetWindow()->Activate(); }),

      // Check that the browser window is active.
      WaitForState(views::test::kCurrentWidgetFocus,
                   [&]() {
                     return BrowserView::GetBrowserViewForBrowser(browser())
                         ->GetWidget();
                   }),

      // Focus the contents views::WebView. The focus should be moved to the
      // dialog.
      WithView(ContentsWebView::kContentsWebViewElementId,
               [](views::View* contents_web_view) {
                 contents_web_view->RequestFocus();
               }),
      WaitForState(views::test::kCurrentWidgetFocus,
                   [&]() { return widget.get(); }));
}
#endif  // !BUILDFLAG(IS_MAC)

// Tests that the browser window can be activated when a modal dialog is active.
// Note that because the WebView forwards the focus to the dialog, the browser
// window risks not being activated in the following scenario:
// 1. The WebView in the browser window is focused.
// 2. A modal dialog is shown.
// 3. The browser window is activated, e.g. by clicking on the omnibox.
// 4. The WebView is focused due to the focus restoration.
// 5. The focus is forwarded to the dialog.
// The end result is that the browser window fails to be activated when the
// omnibox is clicked after step 3. This test ensures that this does not happen.
// Implementation-wise, this is achieved by not forwarding the focus to the
// dialog during the focus restoration.
IN_PROC_BROWSER_TEST_F(TabDialogManagerDesktopWidgetUiTest,
                       ActivateBrowserWindowWhenModalIsActive) {
  std::unique_ptr<views::Widget> widget;
  views::Widget* browser_widget = nullptr;

  RunTestSequence(
      Do([&]() {
        browser_widget =
            BrowserView::GetBrowserViewForBrowser(browser())->GetWidget();
      }),
      ObserveState(views::test::kCurrentWidgetFocus),
      ObserveState(
          views::test::kCurrentFocusedViewId,
          BrowserView::GetBrowserViewForBrowser(browser())->GetWidget()),
      // Click on the tab container and check that it has focus.
      MoveMouseTo(ContentsWebView::kContentsWebViewElementId), ClickMouse(),
      WaitForState(views::test::kCurrentFocusedViewId,
                   ContentsWebView::kContentsWebViewElementId),
      // Show a dialog.
      Do([&]() { widget = CreateAndShowTestDialog(); }),
      // Wait for the dialog to be visible and focused.
      WaitForShow(kDialogViewId),
      WaitForState(views::test::kCurrentWidgetFocus,
                   [&]() { return widget.get(); }),
      Check([&]() { return widget->IsActive(); }, "Verify dialog is active"),
      WithView(ContentsWebView::kContentsWebViewElementId,
               [&](views::View* contents_web_view) {
                 EXPECT_EQ(
                     browser_widget->GetFocusManager()->GetStoredFocusView(),
                     contents_web_view);
               }),

      // Activate the browser window.
      Do([&]() { browser()->GetWindow()->Activate(); }),

      // Check that the browser window is active and the dialog is not.
      WaitForState(views::test::kCurrentWidgetFocus, std::ref(browser_widget)));

  EXPECT_TRUE(browser()->GetWindow()->IsActive());
  EXPECT_FALSE(widget->IsActive());
  // Ensures that the tab modal is not asynchronously activated.
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(browser()->GetWindow()->IsActive());
  EXPECT_FALSE(widget->IsActive());
}

// Tests that the widget does not become active when `should_show_inactive` is
// true.
IN_PROC_BROWSER_TEST_F(TabDialogManagerDesktopWidgetUiTest,
                       Params_should_show_inactive_true) {
  std::unique_ptr<views::Widget> widget;

  RunTestSequence(Do([&, this]() {
                    auto params =
                        std::make_unique<tabs::TabDialogManager::Params>();
                    params->should_show_inactive = true;
                    widget = CreateAndShowTestDialog(std::move(params));
                  }),
                  WaitForShow(kDialogViewId),
                  CheckResult([&]() { return widget && widget->IsVisible(); },
                              true, "Verify widget is visible"));

  // Give any asynchronous activation a chance to run.
  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, run_loop.QuitClosure(), TestTimeouts::tiny_timeout());
  run_loop.Run();

  RunTestSequence(CheckResult([&]() { return widget && widget->IsActive(); },
                              false, "Verify widget is not active"));
}

// Tests that a dialog with `should_show_inactive` doesn't take focus when focus
// moves into the web contents, e.g. when the user clicks in the page.
IN_PROC_BROWSER_TEST_F(TabDialogManagerDesktopWidgetUiTest,
                       Params_should_show_inactive_true_WebContentsFocused) {
  std::unique_ptr<views::Widget> widget;
  RunTestSequence(Do([&, this]() {
                    auto params =
                        std::make_unique<tabs::TabDialogManager::Params>();
                    params->disable_input = false;
                    params->should_show_inactive = true;
                    widget = CreateAndShowTestDialog(std::move(params));
                  }),
                  WaitForShow(kDialogViewId), Do([this]() {
                    browser()->GetActiveTabInterface()->GetContents()->Focus();
                  }));

  // Give any asynchronous activation a chance to run.
  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, run_loop.QuitClosure(), TestTimeouts::tiny_timeout());
  run_loop.Run();

  EXPECT_TRUE(widget->IsVisible());
  EXPECT_FALSE(widget->IsActive());
}

// Tests that a dialog with `should_show_inactive` doesn't take focus when it is
// shown again, e.g. after another tab-modal UI goes away.
IN_PROC_BROWSER_TEST_F(TabDialogManagerDesktopWidgetUiTest,
                       Params_should_show_inactive_true_ShownAgain) {
  std::unique_ptr<views::Widget> widget;
  RunTestSequence(
      Do([&, this]() {
        auto params = std::make_unique<tabs::TabDialogManager::Params>();
        params->disable_input = false;
        params->should_show_inactive = true;
        widget = CreateAndShowTestDialog(std::move(params));
      }),
      WaitForShow(kDialogViewId),
      Do([this]() { GetTabDialogManager()->UpdateDialogVisibility(false); }),
      WaitForHide(kDialogViewId),
      Do([this]() { GetTabDialogManager()->UpdateDialogVisibility(true); }),
      WaitForShow(kDialogViewId));

  // Give any asynchronous activation a chance to run.
  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, run_loop.QuitClosure(), TestTimeouts::tiny_timeout());
  run_loop.Run();

  EXPECT_TRUE(widget->IsVisible());
  EXPECT_FALSE(widget->IsActive());
}
#endif  // BUILDFLAG(!IS_CHROMEOS)

// Regression tests for crbug.com/460178087.
// Tests that showing a dialog in an inactive browser window does not activate
// the browser window.
// The original bug describes forced space switching caused by unintended dialog
// activation. Because space switching is difficult to test, we test window
// activation instead.
IN_PROC_BROWSER_TEST_F(TabDialogManagerUiTest, DoesNotActivateInactiveWindow) {
  // 1. Create a second browser window and activate it.
  BrowserWindowInterface* browser2 = CreateBrowser(browser()->GetProfile());

  std::unique_ptr<views::Widget> widget;

  RunTestSequence(
      ObserveState(views::test::kCurrentWidgetFocus),
      Do([&]() { browser2->GetWindow()->Activate(); }),
      WaitForState(
          views::test::kCurrentWidgetFocus,
          [&]() {
            return BrowserView::GetBrowserViewForBrowser(browser2)->GetWidget();
          }),
      Check([&]() { return browser2->GetWindow()->IsActive(); },
            "browser2 active"),
      Check([&]() { return !browser()->GetWindow()->IsActive(); },
            "browser inactive"),

      // 2. Open a dialog in the first (inactive) browser window.
      Do([&]() { widget = CreateAndShowTestDialog(); }),
      // Wait for the dialog to be visible.
      WaitForShow(kDialogViewId));

  // 3. Ensure the first browser window is still inactive.
  EXPECT_FALSE(browser()->GetWindow()->IsActive());
  EXPECT_TRUE(browser2->GetWindow()->IsActive());
}

}  // namespace tabs
