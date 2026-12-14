// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/browser_tabrestore.h"

#include <map>
#include <string>
#include <vector>

#include "base/run_loop.h"
#include "base/test/bind.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/sessions/tab_restore_service_load_waiter.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_live_tab_context.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/tabs/recent_tabs_sub_menu_model.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/url_constants.h"
#include "chrome/test/base/chrome_test_path_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "components/sessions/core/live_tab.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/tab_groups/tab_group_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/web_contents_observer_test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/page_state/page_state.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"

using BrowserTabRestoreTest = InProcessBrowserTest;

void AwaitTabsReady(content::DOMMessageQueue* message_queue, int tabs) {
  for (int i = 0; i < tabs; ++i) {
    std::string message;
    EXPECT_TRUE(message_queue->WaitForMessage(&message));
    EXPECT_EQ("\"READY\"", message);
  }
}

void CheckVisbility(TabStripModel* tab_strip_model, int visible_index) {
  for (int i = 0; i < tab_strip_model->count(); ++i) {
    content::WebContents* contents = tab_strip_model->GetWebContentsAt(i);
    const char kGetStateJS[] = "window.document.visibilityState;";
    std::string document_visibility_state =
        content::EvalJs(contents, kGetStateJS).ExtractString();
    if (i == visible_index) {
      EXPECT_EQ("visible", document_visibility_state);
    } else {
      EXPECT_EQ("hidden", document_visibility_state);
    }
  }
}

void CreateTestTabs(BrowserWindowInterface* browser) {
  GURL test_page(chrome_test_utils::GetTestUrl(
      base::FilePath(),
      base::FilePath(FILE_PATH_LITERAL("tab-restore-visibility.html"))));
  ui_test_utils::NavigateToURLWithDisposition(
      browser, test_page, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  ui_test_utils::NavigateToURLWithDisposition(
      browser, test_page, ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
}

IN_PROC_BROWSER_TEST_F(BrowserTabRestoreTest, RecentTabsMenuTabDisposition) {
  // Create tabs.
  CreateTestTabs(browser());
  EXPECT_EQ(3, browser()->GetTabStripModel()->count());

  // Create a new browser.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(url::kAboutBlankURL),
      ui::mojom::WindowOpenDisposition::kNewWindow,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_BROWSER);
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Close the first browser.
  const int active_tab_index = browser()->GetTabStripModel()->active_index();
  CloseBrowserSynchronously(browser());
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Restore tabs using the browser's recent tabs menu.
  content::DOMMessageQueue queue;
  BrowserWindowInterface* const browser =
      GetLastActiveBrowserWindowInterfaceWithAnyProfile();
  RecentTabsSubMenuModel menu(nullptr, browser);

  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  menu.ExecuteCommand(menu.GetFirstRecentTabsCommandId(), 0);
  BrowserWindowInterface* const restored_browser =
      browser_created_observer.Wait();

  // There should be 3 restored tabs in the new browser. The active tab should
  // be loading.
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(3, restored_browser->GetTabStripModel()->count());
  EXPECT_TRUE(restored_browser->GetTabStripModel()
                  ->GetActiveWebContents()
                  ->GetController()
                  .GetPendingEntry());
  AwaitTabsReady(&queue, 2);

  // For the two test tabs we've just received "READY" DOM message.
  // But there won't be such message from the "about:blank" tab.
  // And it is possible that session restore hasn't loaded it yet.
  // Thus we should wait for "load stop" event before we will perform
  // CheckVisbility on "about:blank".
  {
    content::WebContents* about_blank_contents =
        restored_browser->GetTabStripModel()->GetWebContentsAt(0);
    EXPECT_EQ("about:blank", about_blank_contents->GetURL().spec());
    if (about_blank_contents->IsLoading() ||
        about_blank_contents->GetController().NeedsReload()) {
      content::LoadStopObserver load_stop_observer(about_blank_contents);
      load_stop_observer.Wait();
    }
  }

  // Previously active tab should have visible disposition.
  CheckVisbility(restored_browser->GetTabStripModel(), active_tab_index);
}

// Expect a selected restored tab to start loading synchronously.
//
// Previously, on Mac, a selected restored tab only started loading when a
// native message indicated that the window was visible. On other platforms,
// it started loading synchronously. https://crbug.com/40106638
IN_PROC_BROWSER_TEST_F(BrowserTabRestoreTest,
                       SelectedRestoredTabStartsLoading) {
  sessions::SerializedNavigationEntry navigation_entry;
  navigation_entry.set_index(0);
  navigation_entry.set_virtual_url(GURL(url::kAboutBlankURL));

  std::vector<sessions::SerializedNavigationEntry> navigations;
  navigations.push_back(navigation_entry);

  content::WebContents* web_contents = chrome::AddRestoredTab(
      browser(), navigations, /* tab_index=*/1, /* selected_navigation=*/0,
      /* extension_app_id=*/std::string(), /* group=*/std::nullopt,
      /* select=*/true, /* pin=*/false,
      /* last_active_time_ticks=*/base::TimeTicks::Now(),
      /* last_active_time=*/base::Time::Now(),
      /* storage_namespace=*/nullptr,
      /* user_agent_override=*/sessions::SerializedUserAgentOverride(),
      /* extra_data*/ std::map<std::string, std::string>(),
      /* from_session_restore=*/true,
      /* is_active_browser=*/true);

  EXPECT_TRUE(web_contents->GetController().GetPendingEntry());
}

// Expect a *non* selected restored tab to *not* start loading synchronously.
IN_PROC_BROWSER_TEST_F(BrowserTabRestoreTest,
                       NonSelectedRestoredTabDoesNotStartsLoading) {
  sessions::SerializedNavigationEntry navigation_entry;
  navigation_entry.set_index(0);
  navigation_entry.set_virtual_url(GURL(url::kAboutBlankURL));

  std::vector<sessions::SerializedNavigationEntry> navigations;
  navigations.push_back(navigation_entry);

  content::WebContents* web_contents = chrome::AddRestoredTab(
      browser(), navigations, /* tab_index=*/1, /* selected_navigation=*/0,
      /* extension_app_id=*/std::string(), /* group=*/std::nullopt,
      /* select=*/false, /* pin=*/false,
      /* last_active_time_ticks=*/base::TimeTicks::Now(),
      /* last_active_time=*/base::Time::Now(),
      /* storage_namespace=*/nullptr,
      /* user_agent_override=*/sessions::SerializedUserAgentOverride(),
      /* extra_data*/ std::map<std::string, std::string>(),
      /* from_session_restore=*/true,
      /* is_active_browser=*/true);

  EXPECT_FALSE(web_contents->GetController().GetPendingEntry());
}

IN_PROC_BROWSER_TEST_F(BrowserTabRestoreTest,
                       RestoredNewTabWithPageStateKeepsRewrittenUrl) {
  const GURL virtual_url(chrome::kChromeUINewTabURL);
  sessions::SerializedNavigationEntry navigation_entry;
  navigation_entry.set_index(0);
  navigation_entry.set_virtual_url(virtual_url);
  navigation_entry.set_encoded_page_state(
      blink::PageState::CreateFromURL(virtual_url).ToEncodedData());

  content::WebContents* web_contents = chrome::AddRestoredTab(
      browser(), {navigation_entry}, /*tab_index=*/1,
      /*selected_navigation=*/0, /*extension_app_id=*/std::string(),
      /*group=*/std::nullopt, /*select=*/false, /*pin=*/false,
      /*last_active_time_ticks=*/base::TimeTicks::Now(),
      /*last_active_time=*/base::Time::Now(),
      /*storage_namespace=*/nullptr,
      /*user_agent_override=*/sessions::SerializedUserAgentOverride(),
      /*extra_data=*/std::map<std::string, std::string>(),
      /*from_session_restore=*/true, /*is_active_browser=*/true);

  content::NavigationEntry* entry =
      web_contents->GetController().GetActiveEntry();
  ASSERT_TRUE(entry);
  EXPECT_NE(virtual_url, entry->GetURL());
  EXPECT_EQ(virtual_url, entry->GetVirtualURL());

  GURL started_url;
  base::RunLoop navigation_started;
  content::NavigationStartObserver observer(
      web_contents, base::BindLambdaForTesting(
                        [&](content::NavigationHandle* navigation_handle) {
                          if (!navigation_handle->IsInPrimaryMainFrame()) {
                            return;
                          }
                          started_url = navigation_handle->GetURL();
                          navigation_started.Quit();
                        }));
  web_contents->GetController().LoadIfNecessary();
  navigation_started.Run();

  entry = web_contents->GetController().GetActiveEntry();
  ASSERT_TRUE(entry);
  EXPECT_EQ(entry->GetURL(), started_url);
  EXPECT_NE(virtual_url, started_url);
}

IN_PROC_BROWSER_TEST_F(BrowserTabRestoreTest, DelegateRestoreTabDisposition) {
  // Create tabs.
  CreateTestTabs(browser());
  EXPECT_EQ(3, browser()->GetTabStripModel()->count());

  // Create a new browser.
  auto browser_created_observer =
      std::make_optional<ui_test_utils::BrowserCreatedObserver>();
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(url::kAboutBlankURL),
      ui::mojom::WindowOpenDisposition::kNewWindow,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_BROWSER);
  BrowserWindowInterface* const added_browser1 =
      browser_created_observer->Wait();
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Close the first browser.
  const int active_tab_index = browser()->GetTabStripModel()->active_index();
  CloseBrowserSynchronously(browser());
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Check the browser has a delegated restore service.
  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(added_browser1->GetProfile());
  bool has_tab_restore_service = !!service;
  ASSERT_TRUE(has_tab_restore_service);
  sessions::LiveTabContext* context =
      BrowserLiveTabContext::FindContextForWebContents(
          added_browser1->GetTabStripModel()->GetActiveWebContents());
  bool has_live_tab_context = !!context;
  ASSERT_TRUE(has_live_tab_context);

  // Restore tabs using that delegated restore service.
  content::DOMMessageQueue queue;
  browser_created_observer.emplace();
  service->RestoreMostRecentEntry(context);
  BrowserWindowInterface* const added_browser2 =
      browser_created_observer->Wait();
  AwaitTabsReady(&queue, 2);

  // There should be 3 restored tabs in the new browser.
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(3, added_browser2->GetTabStripModel()->count());
  // The same as in RecentTabsMenuTabDisposition test case.
  // See there for the explanation.
  {
    content::WebContents* about_blank_contents =
        added_browser2->GetTabStripModel()->GetWebContentsAt(0);
    EXPECT_EQ("about:blank", about_blank_contents->GetURL().spec());
    if (about_blank_contents->IsLoading() ||
        about_blank_contents->GetController().NeedsReload()) {
      content::LoadStopObserver load_stop_observer(about_blank_contents);
      load_stop_observer.Wait();
    }
  }

  // Previously active tab should have visible disposition.
  CheckVisbility(added_browser2->GetTabStripModel(), active_tab_index);
}

IN_PROC_BROWSER_TEST_F(BrowserTabRestoreTest, PickUpCujReopenClosedTab) {
  TabRestoreServiceLoadWaiter load_waiter(
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile()));
  load_waiter.Wait();

  std::vector<ui::CustomElementEventType> events;
  auto subscription =
      ui::ElementTracker::GetElementTracker()->AddCustomEventCallback(
          kPickUpEnteredViaReopenClosedTabEventId,
          BrowserElements::From(browser())->GetContext(),
          base::BindLambdaForTesting([&events](ui::TrackedElement*) {
            events.push_back(kPickUpEnteredViaReopenClosedTabEventId);
          }));

  // Calling RestoreTab with no closed entries must not emit Pick Up events.
  chrome::RestoreTab(browser());
  EXPECT_THAT(events, testing::IsEmpty());

  // Reopen a closed tab.
  const GURL test_page = chrome_test_utils::GetTestUrl(
      base::FilePath(),
      base::FilePath(FILE_PATH_LITERAL("tab-restore-visibility.html")));
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), test_page, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  TabStripModel* const tab_strip = browser()->GetTabStripModel();
  tab_strip->CloseWebContentsAt(tab_strip->active_index(),
                                TabCloseTypes::CLOSE_CREATE_HISTORICAL_TAB);
  chrome::RestoreTab(browser());
  EXPECT_THAT(events,
              testing::ElementsAre(kPickUpEnteredViaReopenClosedTabEventId));
}

IN_PROC_BROWSER_TEST_F(BrowserTabRestoreTest,
                       NotifyRestoredPickUpRevisitIgnoresNullAndClosedSibling) {
  // Null LiveTab entries must safely no-op.
  using RestoreResult = sessions::TabRestoreService::RestoreResult;
  chrome::NotifyRestoredPickUpRevisit(
      PickUpCujController::EntryPoint::kReopenClosedTab,
      {.status = RestoreResult::Status::kRestored, .restored_tabs = {nullptr}});

  // Skip the sibling tab if it closes during the first revisit notification.
  const GURL test_page = chrome_test_utils::GetTestUrl(
      base::FilePath(),
      base::FilePath(FILE_PATH_LITERAL("tab-restore-visibility.html")));
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), test_page, ui::mojom::WindowOpenDisposition::kNewWindow,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  BrowserWindowInterface* const second_browser =
      GetLastActiveBrowserWindowInterfaceWithAnyProfile();
  ASSERT_NE(second_browser, browser());
  ui_test_utils::NavigateToURLWithDisposition(
      second_browser, test_page,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  second_browser->GetTabStripModel()->ActivateTabAt(0);
  ASSERT_EQ(2, second_browser->GetTabStripModel()->count());

  CloseBrowserSynchronously(second_browser);

  bool closed_sibling = false;
  auto subscription =
      ui::ElementTracker::GetElementTracker()
          ->AddCustomEventInAnyContextCallback(
              kPickUpEnteredViaReopenClosedTabEventId,
              base::BindLambdaForTesting([&](ui::TrackedElement*) {
                BrowserWindowInterface* const restored =
                    GetLastActiveBrowserWindowInterfaceWithAnyProfile();
                if (restored && restored != browser() &&
                    restored->GetTabStripModel()->count() > 1) {
                  restored->GetTabStripModel()->CloseWebContentsAt(
                      1, TabCloseTypes::CLOSE_NONE);
                  closed_sibling = true;
                }
              }));

  chrome::RestoreTab(browser());
  EXPECT_TRUE(closed_sibling);
}

IN_PROC_BROWSER_TEST_F(BrowserTabRestoreTest, PickUpCujReopenClosedSavedGroup) {
  ASSERT_TRUE(embedded_test_server()->Start());
  TabRestoreServiceLoadWaiter load_waiter(
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile()));
  load_waiter.Wait();

  tab_groups::TabGroupSyncService* const sync_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(
          browser()->GetProfile());
  ASSERT_TRUE(sync_service);

  std::vector<ui::CustomElementEventType> events;
  auto subscription =
      ui::ElementTracker::GetElementTracker()->AddCustomEventCallback(
          kPickUpEnteredViaReopenClosedTabEventId,
          BrowserElements::From(browser())->GetContext(),
          base::BindLambdaForTesting([&events](ui::TrackedElement*) {
            events.push_back(kPickUpEnteredViaReopenClosedTabEventId);
          }));

  const GURL test_page =
      embedded_test_server()->GetURL("/tab-restore-visibility.html");
  TabStripModel* const tab_strip = browser()->GetTabStripModel();

  // 2-tab closed saved group.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), test_page, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), test_page, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  const tab_groups::TabGroupId two_tab_group = tab_strip->AddToNewGroup({1, 2});
  ASSERT_TRUE(sync_service->GetGroup(two_tab_group).has_value());

  tab_strip->CloseAllTabsInGroup(two_tab_group);
  ASSERT_EQ(1, tab_strip->count());
  chrome::RestoreTab(browser());
  EXPECT_THAT(events,
              testing::ElementsAre(kPickUpEnteredViaReopenClosedTabEventId));
  events.clear();

  // 1-tab closed saved group (must activate on reopen so dwell tracking
  // starts).
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), test_page, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  const int single_tab_index = tab_strip->count() - 1;
  const tab_groups::TabGroupId one_tab_group =
      tab_strip->AddToNewGroup({single_tab_index});
  ASSERT_TRUE(sync_service->GetGroup(one_tab_group).has_value());

  tab_strip->CloseAllTabsInGroup(one_tab_group);
  chrome::RestoreTab(browser());
  EXPECT_THAT(events,
              testing::ElementsAre(kPickUpEnteredViaReopenClosedTabEventId));
}
