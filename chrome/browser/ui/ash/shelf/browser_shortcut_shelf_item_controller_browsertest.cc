// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/ash/shelf/browser_shortcut_shelf_item_controller.h"

#include "ash/public/cpp/shelf_model.h"
#include "ash/public/cpp/shelf_types.h"
#include "base/callback_list.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "chrome/browser/ash/login/test/guest_session_mixin.h"
#include "chrome/browser/ui/ash/shelf/chrome_shelf_controller.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/window_metadata/window_metadata_controller.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/mixin_based_in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/test/browser_test.h"
#include "ui/base/base_window.h"
#include "ui/display/types/display_constants.h"

using BrowserShortcutShelfItemControllerTest = InProcessBrowserTest;

namespace {

ash::ShelfItemDelegate::AppMenuItems GetAppMenuItems(
    BrowserShortcutShelfItemController* controller,
    int event_flags) {
  return controller->GetAppMenuItems(event_flags, base::NullCallback());
}

}  // namespace

// Test the browser application menu for some browser window and tab states.
IN_PROC_BROWSER_TEST_F(BrowserShortcutShelfItemControllerTest, AppMenu) {
  BrowserShortcutShelfItemController* controller =
      ChromeShelfController::instance()
          ->GetBrowserShortcutShelfItemControllerForTesting();
  ASSERT_TRUE(controller);

  // InProcessBrowserTest's default browser window is shown with a blank tab.
  EXPECT_EQ(1U, GlobalBrowserCollection::GetInstance()->GetSize());
  auto items = GetAppMenuItems(controller, ui::EF_NONE);
  ASSERT_EQ(1U, items.size());
  EXPECT_EQ(u"about:blank", items[0].title);

  // Browsers are not listed in the menu if their windows have not been shown.
  BrowserWindowInterface* browser1 = CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(browser()->GetProfile(),
                                /*from_user_gesture=*/true));
  EXPECT_FALSE(browser1->GetWindow()->IsVisible());
  EXPECT_EQ(2U, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(1U, GetAppMenuItems(controller, ui::EF_NONE).size());

  // Browsers shown with no active tab appear as "New Tab" without crashing.
  browser1->GetWindow()->Show();
  EXPECT_TRUE(browser1->GetWindow()->IsVisible());
  EXPECT_FALSE(browser1->GetTabStripModel()->GetActiveWebContents());
  EXPECT_EQ(2U, GlobalBrowserCollection::GetInstance()->GetSize());
  items = GetAppMenuItems(controller, ui::EF_NONE);
  ASSERT_EQ(2U, items.size());
  EXPECT_EQ(u"about:blank", items[0].title);
  EXPECT_EQ(u"New Tab", items[1].title);

  // Browsers are listed with the title of their active contents.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL("data:text/html,<title>0</title>")));
  AddBlankTabAndShow(browser1);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser1, GURL("data:text/html,<title>1</title>")));
  AddBlankTabAndShow(browser1);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser1, GURL("data:text/html,<title>2</title>")));
  EXPECT_EQ(1, browser1->GetTabStripModel()->active_index());
  items = GetAppMenuItems(controller, ui::EF_NONE);
  ASSERT_EQ(2U, items.size());
  EXPECT_EQ(u"0", items[0].title);
  EXPECT_EQ(u"2", items[1].title);

  // Setting the window title will update the app menu item.
  WindowMetadataController::From(browser1)->SetWindowUserTitle("foobar");
  items = GetAppMenuItems(controller, ui::EF_NONE);
  ASSERT_EQ(2U, items.size());
  EXPECT_EQ(u"0", items[0].title);
  EXPECT_EQ(u"foobar", items[1].title);

  // If the window title is cleared, the active content title will be set again
  // as the menu item title.
  WindowMetadataController::From(browser1)->SetWindowUserTitle("");
  items = GetAppMenuItems(controller, ui::EF_NONE);
  ASSERT_EQ(2U, items.size());
  EXPECT_EQ(u"0", items[0].title);
  EXPECT_EQ(u"2", items[1].title);

  // Shift-click will list all tabs in the applicable browsers.
  items = GetAppMenuItems(controller, ui::EF_SHIFT_DOWN);
  ASSERT_EQ(items.size(), 3U);
  EXPECT_EQ(u"0", items[0].title);
  EXPECT_EQ(u"1", items[1].title);
  EXPECT_EQ(u"2", items[2].title);

  // Close the window and wait for all asynchronous window teardown.
  CloseBrowserSynchronously(browser1);
  EXPECT_EQ(1U, GlobalBrowserCollection::GetInstance()->GetSize());
  // Selecting an app menu item for the closed browser window should not crash.
  controller->ExecuteCommand(/*from_context_menu=*/false, /*command_id=*/1,
                             ui::EF_NONE, display::kInvalidDisplayId);

  // Create and close a window, but don't allow asynchronous teardown to occur.
  browser1 = CreateBrowser(browser()->GetProfile());
  EXPECT_EQ(2U, GlobalBrowserCollection::GetInstance()->GetSize());
  ui_test_utils::BrowserDestroyedObserver browser_destroyed_observer(browser1);
  CloseBrowserAsynchronously(browser1);
  // The app menu should not list the browser window while it is closing.
  items = GetAppMenuItems(controller, ui::EF_NONE);
  EXPECT_EQ(1U, items.size());
  browser_destroyed_observer.Wait();
  EXPECT_EQ(1U, GlobalBrowserCollection::GetInstance()->GetSize());
}

// Regression test for crbug.com/597856331.
// Closing the first browser in `BrowserShortcutShelfItemController::Close()`
// can synchronously close a subsequent browser (e.g. a Document PiP window)
// and destroy its `BrowserDelegateImpl` mid-iteration.
IN_PROC_BROWSER_TEST_F(BrowserShortcutShelfItemControllerTest,
                       CloseWhenClosingFirstSynchronouslyClosesSecond) {
  BrowserShortcutShelfItemController* controller =
      ChromeShelfController::instance()
          ->GetBrowserShortcutShelfItemControllerForTesting();
  ASSERT_TRUE(controller);

  BrowserWindowInterface* browser2 = CreateBrowser(browser()->GetProfile());
  ASSERT_EQ(2U, GlobalBrowserCollection::GetInstance()->GetSize());
  ASSERT_EQ(2U, GetAppMenuItems(controller, ui::EF_NONE).size());

  // Close `browser2` when the first browser's tab is about to be detached,
  // i.e. synchronously while the first browser is being closed.
  tabs::TabInterface* tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(tab);
  bool closed_browser2 = false;
  base::CallbackListSubscription subscription =
      tab->RegisterWillDetach(base::BindLambdaForTesting(
          [&](tabs::TabInterface*, tabs::TabInterface::DetachReason) {
            EXPECT_EQ(2U, GlobalBrowserCollection::GetInstance()->GetSize());
            browser2->GetTabStripModel()->CloseAllTabs();
            // `browser2` must close synchronously before the first browser
            // finishes closing so `Close()` hits the mid-iteration delegate
            // deletion.
            EXPECT_EQ(1U, GlobalBrowserCollection::GetInstance()->GetSize());
            closed_browser2 = true;
          }));

  ui_test_utils::BrowserDestroyedObserver destroyed1(browser());
  ui_test_utils::BrowserDestroyedObserver destroyed2(browser2);
  controller->Close();
  EXPECT_TRUE(closed_browser2);

  EXPECT_EQ(0U, GlobalBrowserCollection::GetInstance()->GetSize());
  destroyed1.Wait();
  destroyed2.Wait();
}

class BrowserShortcutShelfItemControllerGuestTest
    : public MixinBasedInProcessBrowserTest {
 private:
  ash::GuestSessionMixin guest_session_{&mixin_host_};
};

// Regression test for crbug.com/469261395.
IN_PROC_BROWSER_TEST_F(BrowserShortcutShelfItemControllerGuestTest,
                       LaunchFromShelf) {
  BrowserShortcutShelfItemController* controller =
      ChromeShelfController::instance()
          ->GetBrowserShortcutShelfItemControllerForTesting();
  ASSERT_TRUE(controller);

  controller->ItemSelected(
      /*event=*/nullptr, display::kInvalidDisplayId, ash::LAUNCH_FROM_SHELF,
      base::DoNothing(), base::NullCallback());
}
