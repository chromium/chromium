// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/constrained_window/constrained_window_views.h"

#include <memory>
#include <utility>

#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_focus_test_utils.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/view_ids.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/tab_modal_confirm_dialog_views.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/web_modal/web_contents_modal_dialog_host.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "components/web_modal/web_contents_modal_dialog_manager_delegate.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/base/test/ui_controls.h"
#include "ui/display/screen.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/test/widget_activation_waiter.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view_tracker.h"
#include "ui/views/widget/widget.h"

class ConstrainedWindowTestDialog : public views::DialogDelegateView {
 public:
  ConstrainedWindowTestDialog() {
    SetFocusBehavior(FocusBehavior::ALWAYS);
    SetModalType(ui::mojom::ModalType::kChild);
    // Dialogs that take focus must have a name and role to pass accessibility
    // checks.
    GetViewAccessibility().SetRole(ax::mojom::Role::kDialog);
    GetViewAccessibility().SetName("Test dialog",
                                   ax::mojom::NameFrom::kAttribute);
  }

  ConstrainedWindowTestDialog(const ConstrainedWindowTestDialog&) = delete;
  ConstrainedWindowTestDialog& operator=(const ConstrainedWindowTestDialog&) =
      delete;

  ~ConstrainedWindowTestDialog() override = default;

  views::View* GetInitiallyFocusedView() override { return this; }
};

namespace {

// A helper function to create and show a web contents modal dialog.
ConstrainedWindowTestDialog* ShowModalDialog(
    content::WebContents* web_contents) {
  auto dialog = std::make_unique<ConstrainedWindowTestDialog>();
  ConstrainedWindowTestDialog* dialog_ptr = dialog.get();
  constrained_window::ShowWebModalDialogViews(dialog.release(), web_contents);
  return dialog_ptr;
}

class ConstrainedWindowViewTest : public InProcessBrowserTest {
 public:
  ConstrainedWindowViewTest() = default;

  ConstrainedWindowViewTest(const ConstrainedWindowViewTest&) = delete;
  ConstrainedWindowViewTest& operator=(const ConstrainedWindowViewTest&) =
      delete;

  ~ConstrainedWindowViewTest() override = default;

  void CreateNewTabAndLayout(BrowserWindowInterface* browser) {
    chrome::NewTab(browser, NewTabTypes::kNewTabButton);
    // Layout can trigger changes in web content visibility which in turn
    // affects the visibility of tab modal dialogs.
    RunScheduledLayouts();
  }

  void CloseTabAndLayout(BrowserWindowInterface* browser) {
    chrome::CloseTab(browser);
    // Layout can trigger changes in web content visibility which in turn
    // affects the visibility of tab modal dialogs.
    RunScheduledLayouts();
  }
};

class ConstrainedWindowViewDesktopWidgetTest
    : public ConstrainedWindowViewTest,
      public testing::WithParamInterface<bool> {
 public:
  ConstrainedWindowViewDesktopWidgetTest() {
    feature_list_.InitWithFeatureState(features::kTabModalUsesDesktopWidget,
                                       GetParam());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

}  // namespace

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// Unexpected multiple focus managers on MacViews: http://crbug.com/41378179
// Failing on Linux (specifically Wayland Weston):
#define MAYBE_FocusTest DISABLED_FocusTest
#else
#define MAYBE_FocusTest FocusTest
#endif

// Tests the initial focus of tab-modal dialogs, the restoration of focus to the
// browser when they close, and that queued dialogs don't register themselves as
// accelerator targets until they are displayed.
IN_PROC_BROWSER_TEST_P(ConstrainedWindowViewDesktopWidgetTest,
                       MAYBE_FocusTest) {
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  EXPECT_TRUE(ui_test_utils::IsViewFocused(browser(), VIEW_ID_OMNIBOX));
  ConstrainedWindowTestDialog* const dialog1 = ShowModalDialog(web_contents);

  // |dialog1| should be active and focused.
  EXPECT_TRUE(dialog1->GetWidget()->IsVisible());
  ui_test_utils::WaitForViewFocus(browser(), dialog1, true);
  EXPECT_TRUE(dialog1->HasFocus());

  // Create a second dialog. This will also be modal to |web_contents|, but will
  // remain hidden since the |dialog1| is still showing.
  ConstrainedWindowTestDialog* const dialog2 = ShowModalDialog(web_contents);
  EXPECT_FALSE(dialog2->GetWidget()->IsVisible());
  EXPECT_TRUE(dialog1->GetWidget()->IsVisible());
  EXPECT_FALSE(dialog2->HasFocus());
  EXPECT_TRUE(dialog1->HasFocus());

  // Pressing return should close |dialog1|.
  {
    views::test::WidgetDestroyedWaiter destroyed_waiter(dialog1->GetWidget());
    EXPECT_TRUE(ui_test_utils::SendKeyPressToWindowSync(
        dialog1->GetWidget()->GetNativeWindow(), ui::VKEY_RETURN, false, false,
        false, false, ui_controls::kKeyPress));
    destroyed_waiter.Wait();
  }

  // |dialog2| should be visible and focused.
  EXPECT_TRUE(dialog2->GetWidget()->IsVisible());
  ui_test_utils::WaitForViewFocus(browser(), dialog2, true);
  EXPECT_TRUE(dialog2->HasFocus());

  // Creating a new tab should take focus away from the original tab's dialog.
  const int original_tab_index = browser()->GetTabStripModel()->active_index();
  CreateNewTabAndLayout(browser());
  EXPECT_TRUE(omnibox::test::WaitForOmniboxFocus(browser(), true));
  ui_test_utils::WaitForViewFocus(browser(), dialog2, false);
  EXPECT_TRUE(ui_test_utils::IsViewFocused(browser(), VIEW_ID_OMNIBOX));
  EXPECT_FALSE(dialog2->HasFocus());

  // Activating the previous tab should bring focus to the dialog.
  browser()->GetTabStripModel()->ActivateTabAt(original_tab_index);
  ui_test_utils::WaitForViewFocus(browser(), dialog2, true);
  EXPECT_TRUE(omnibox::test::WaitForOmniboxFocus(browser(), false));
  EXPECT_FALSE(ui_test_utils::IsViewFocused(browser(), VIEW_ID_OMNIBOX));
  EXPECT_TRUE(dialog2->HasFocus());

  // Pressing return again should close |dialog2|.
  {
    views::test::WidgetDestroyedWaiter destroyed_waiter(dialog2->GetWidget());
    EXPECT_TRUE(ui_test_utils::SendKeyPressToWindowSync(
        dialog2->GetWidget()->GetNativeWindow(), ui::VKEY_RETURN, false, false,
        false, false, ui_controls::kKeyPress));
    destroyed_waiter.Wait();
  }
}

// Tests that a tab-modal dialog shown and closed while the browser window is
// inactive neither activates the dialog nor focuses the page, and that closing
// a dialog in an active window still refocuses the page.
IN_PROC_BROWSER_TEST_P(ConstrainedWindowViewDesktopWidgetTest,
                       NoFocusInInactiveWindow) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  content::WebContents* const web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  // Activate another window so `browser()` stays last-active but inactive.
  views::Widget other_widget;
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW);
  params.bounds = gfx::Rect(0, 0, 200, 200);
  other_widget.Init(std::move(params));
  other_widget.Show();
  other_widget.Activate();
  views::test::WaitForWidgetActive(&other_widget, true);
  ASSERT_TRUE(base::test::RunUntil([&]() { return !browser()->IsActive(); }));
  ASSERT_FALSE(web_contents->GetPrimaryMainFrame()->IsFocused());

  // Simulate a stale active state, e.g. when the window manager refuses an
  // activation request.
  ui_test_utils::DeprecatedFakeActivateBrowser(browser());
  ASSERT_TRUE(browser()->IsActive());
  web_modal::WebContentsModalDialogHost* const dialog_host =
      web_modal::WebContentsModalDialogManager::FromWebContents(web_contents)
          ->delegate()
          ->GetWebContentsModalDialogHost(web_contents);
  ASSERT_TRUE(dialog_host);
  EXPECT_FALSE(dialog_host->ShouldActivateDialog());
  web_modal::WebContentsModalDialogHost* const window_dialog_host =
      BrowserWindow::FromBrowser(browser())->GetWebContentsModalDialogHost();
  ASSERT_TRUE(window_dialog_host);
  EXPECT_FALSE(window_dialog_host->ShouldActivateDialog());

  ConstrainedWindowTestDialog* const inactive_dialog =
      ShowModalDialog(web_contents);
  inactive_dialog->GetWidget()->SetVisibilityChangedAnimationsEnabled(false);
  EXPECT_FALSE(inactive_dialog->GetWidget()->IsActive());
  {
    views::test::WidgetDestroyedWaiter destroyed_waiter(
        inactive_dialog->GetWidget());
    inactive_dialog->GetWidget()->Close();
    destroyed_waiter.Wait();
  }
  EXPECT_FALSE(web_contents->GetPrimaryMainFrame()->IsFocused());
  other_widget.CloseNow();

  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  EXPECT_TRUE(dialog_host->ShouldActivateDialog());
  EXPECT_TRUE(window_dialog_host->ShouldActivateDialog());
  ConstrainedWindowTestDialog* const active_dialog =
      ShowModalDialog(web_contents);
  active_dialog->GetWidget()->SetVisibilityChangedAnimationsEnabled(false);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return active_dialog->HasFocus(); }));
  {
    views::test::WidgetDestroyedWaiter destroyed_waiter(
        active_dialog->GetWidget());
    active_dialog->GetWidget()->Close();
    destroyed_waiter.Wait();
  }
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return web_contents->GetPrimaryMainFrame()->IsFocused(); }));
}

INSTANTIATE_TEST_SUITE_P(All,
                         ConstrainedWindowViewDesktopWidgetTest,
                         testing::Bool());

// Tests that the tab-modal window is closed properly when its tab is closed.
IN_PROC_BROWSER_TEST_F(ConstrainedWindowViewTest, TabCloseTest) {
  ConstrainedWindowTestDialog* const dialog =
      ShowModalDialog(browser()->GetTabStripModel()->GetActiveWebContents());
  views::ViewTracker tracker(dialog);
  EXPECT_EQ(dialog, tracker.view());
  EXPECT_TRUE(dialog->GetWidget()->IsVisible());
  views::test::WidgetDestroyedWaiter widget_destroyed_waiter(
      dialog->GetWidget());
  CloseTabAndLayout(browser());
  widget_destroyed_waiter.Wait();
  EXPECT_EQ(nullptr, tracker.view());
}

// Tests that the tab-modal window is hidden when an other tab is selected and
// shown when its tab is selected again.
// Flaky on ASAN builds (https://crbug.com/40096099)
// Flaky on Mac (https://crbug.com/40879459)
// Fails on Linux (https://crbug.com/41481750)
#if defined(ADDRESS_SANITIZER) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#define MAYBE_TabSwitchTest DISABLED_TabSwitchTest
#else
#define MAYBE_TabSwitchTest TabSwitchTest
#endif
IN_PROC_BROWSER_TEST_F(ConstrainedWindowViewTest, MAYBE_TabSwitchTest) {
  ConstrainedWindowTestDialog* const dialog =
      ShowModalDialog(browser()->GetTabStripModel()->GetActiveWebContents());
  views::ViewTracker tracker(dialog);
  EXPECT_EQ(dialog, tracker.view());
  EXPECT_TRUE(dialog->GetWidget()->IsVisible());

  // Open a new tab. The tab-modal window should hide itself.
  CreateNewTabAndLayout(browser());
  EXPECT_FALSE(dialog->GetWidget()->IsVisible());

  // Close the new tab. The tab-modal window should show itself again.
  CloseTabAndLayout(browser());
  EXPECT_TRUE(dialog->GetWidget()->IsVisible());

  // Close the original tab.
  views::test::WidgetDestroyedWaiter widget_destroyed_waiter(
      dialog->GetWidget());
  CloseTabAndLayout(browser());
  widget_destroyed_waiter.Wait();
  EXPECT_EQ(nullptr, tracker.view());
}

// Tests that tab-modal dialogs follow tabs dragged between browser windows.
// TODO(crbug.com/40847696): On Mac, animations cause this test to be flaky.
#if BUILDFLAG(IS_MAC)
#define MAYBE_TabMoveTest DISABLED_TabMoveTest
#else
#define MAYBE_TabMoveTest TabMoveTest
#endif
IN_PROC_BROWSER_TEST_F(ConstrainedWindowViewTest, MAYBE_TabMoveTest) {
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ConstrainedWindowTestDialog* const dialog = ShowModalDialog(web_contents);
  views::ViewTracker tracker(dialog);
  EXPECT_EQ(dialog, tracker.view());
  dialog->GetWidget()->SetVisibilityChangedAnimationsEnabled(false);
  EXPECT_TRUE(dialog->GetWidget()->IsVisible());

  // Move the tab to a second browser window; but first create another tab.
  // That prevents the first browser window from closing when its tab is moved.
  CreateNewTabAndLayout(browser());
  BrowserWindowInterface* browser2 = CreateBrowser(browser()->GetProfile());
  std::unique_ptr<tabs::TabModel> detached_tab =
      browser()->GetTabStripModel()->DetachTabAtForInsertion(
          browser()->GetTabStripModel()->GetIndexOfWebContents(web_contents));
  browser2->GetTabStripModel()->AppendTab(std::move(detached_tab), true);
  EXPECT_TRUE(dialog->GetWidget()->IsVisible());

  // Close the original hosting browser window, this should close the dialog.
  // TODO(crbug.com/353174863): Update this test to instead close the browser
  // currently hosting the dialog (browser2) once web modal dialogs are updated
  // to allow reparenting to follow their associated WebContents.
  views::test::WidgetDestroyedWaiter destroyed_waiter(dialog->GetWidget());
  chrome::CloseWindow(browser());
  destroyed_waiter.Wait();
  EXPECT_EQ(nullptr, tracker.view());
}

// Tests that a dialog forced to be a top-level widget extends beyond a small
// browser window but stays within the display work area.
IN_PROC_BROWSER_TEST_F(ConstrainedWindowViewTest,
                       TopLevelDialogExtendsBeyondBrowser) {
  views::Widget* browser_widget =
      BrowserView::GetBrowserViewForBrowser(browser())->GetWidget();
  browser_widget->SetSize(gfx::Size(600, 400));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return browser_widget->GetWindowBoundsInScreen().height() == 400;
  }));
  const gfx::Rect work_area =
      display::Screen::Get()
          ->GetDisplayNearestView(browser_widget->GetNativeView())
          .work_area();

  // A dialog that can shrink below its preferred size, like ones with
  // scrolling contents.
  class ShrinkableTestDialog : public ConstrainedWindowTestDialog {
   public:
    gfx::Size GetMinimumSize() const override { return gfx::Size(100, 100); }
  };
  auto dialog = std::make_unique<ShrinkableTestDialog>();
  dialog->set_force_top_level_for_child_modal(true);
  dialog->SetPreferredSize(gfx::Size(300, work_area.height() + 100));
  views::Widget* const widget = constrained_window::ShowWebModalDialogViews(
      dialog.release(), browser()->GetTabStripModel()->GetActiveWebContents());
  ASSERT_TRUE(widget->IsVisible());
  EXPECT_TRUE(widget->is_top_level());
  const gfx::Rect bounds = widget->GetWindowBoundsInScreen();
  EXPECT_GT(bounds.height(), 400);
  // In Chromium's screen coordinates; on Wayland, they're only accurate when
  // the browser window really is at its assumed origin.
  EXPECT_LE(bounds.bottom(), work_area.bottom());
  widget->CloseNow();
}

// Tests that the dialog closes when the escape key is pressed.
IN_PROC_BROWSER_TEST_F(ConstrainedWindowViewTest, ClosesOnEscape) {
  ConstrainedWindowTestDialog* const dialog =
      ShowModalDialog(browser()->GetTabStripModel()->GetActiveWebContents());
  views::ViewTracker tracker(dialog);
  EXPECT_EQ(dialog, tracker.view());
  // On Mac, animations cause this test to be flaky.
  dialog->GetWidget()->SetVisibilityChangedAnimationsEnabled(false);
  EXPECT_TRUE(dialog->GetWidget()->IsVisible());
  EXPECT_TRUE(ui_test_utils::SendKeyPressSync(browser(), ui::VKEY_ESCAPE, false,
                                              false, false, false));
  content::RunAllPendingInMessageLoop();
  EXPECT_EQ(nullptr, tracker.view());
}

#if BUILDFLAG(IS_MAC)
// Tests that focusing the location bar (e.g. via cmd+L) while a tab-modal
// dialog is key makes the browser window key, so that typing goes to the
// location bar rather than to the dialog. On Mac, moving focus within the
// browser window doesn't change the key window by itself.
IN_PROC_BROWSER_TEST_F(ConstrainedWindowViewTest,
                       FocusLocationBarMakesBrowserWindowKey) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  views::Widget* browser_widget =
      BrowserView::GetBrowserViewForBrowser(browser())->GetWidget();

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  web_contents->Focus();

  ConstrainedWindowTestDialog* const dialog = ShowModalDialog(web_contents);
  views::ViewTracker tracker(dialog);
  dialog->GetWidget()->SetVisibilityChangedAnimationsEnabled(false);
  views::test::WaitForWidgetActive(dialog->GetWidget(), true);
  EXPECT_FALSE(browser_widget->IsActive());

  chrome::ExecuteCommand(browser(), IDC_FOCUS_LOCATION);

  views::test::WaitForWidgetActive(browser_widget, true);
  EXPECT_FALSE(dialog->GetWidget()->IsActive());
  // Check the edit model rather than a specific view, so that this works with
  // both the Views and the WebUI location bar. The latter focuses
  // asynchronously.
  OmniboxEditModel* edit_model =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->GetLocationBar()
          ->GetOmniboxController()
          ->edit_model();
  EXPECT_TRUE(base::test::RunUntil([&]() { return edit_model->has_focus(); }));
  // The dialog stays open; it just isn't key anymore.
  EXPECT_EQ(dialog, tracker.view());
  EXPECT_TRUE(dialog->GetWidget()->IsVisible());
}
#endif  // BUILDFLAG(IS_MAC)
